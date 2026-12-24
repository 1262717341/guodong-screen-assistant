#include "ScrcpySession.h"

#include "AdbManager.h"
#include "DeviceGuard.h"
#include "AudioPlayer.h"
#include "H264Decoder.h"
#include "Settings.h"
#include "Version.h"

#include <QDateTime>
#include <QFileInfo>
#include <QHostAddress>
#include <QAbstractSocket>
#include <QProcess>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

namespace {
constexpr int kFlagSession = 1;      // bit 63
constexpr int kFlagConfig = 2;       // bit 62
constexpr int kFlagKeyFrame = 3;     // bit 61
constexpr int kMaxPayload = 16 * 1024 * 1024;

quint64 be64(const uchar *p)
{
    quint64 v = 0;
    for (int i = 0; i < 8; ++i)
        v = (v << 8) | p[i];
    return v;
}

quint32 be32(const uchar *p)
{
    return (quint32(p[0]) << 24) | (quint32(p[1]) << 16) | (quint32(p[2]) << 8) | quint32(p[3]);
}

void put32(QByteArray &b, quint32 v)
{
    b.append(char((v >> 24) & 0xff));
    b.append(char((v >> 16) & 0xff));
    b.append(char((v >> 8) & 0xff));
    b.append(char(v & 0xff));
}

void put16(QByteArray &b, quint16 v)
{
    b.append(char((v >> 8) & 0xff));
    b.append(char(v & 0xff));
}

void put64(QByteArray &b, quint64 v)
{
    for (int i = 7; i >= 0; --i)
        b.append(char((v >> (i * 8)) & 0xff));
}

// float -> 16bit 定点：scrcpy 协议要求先把滚动量限制在 [-1,1] 再乘 32767
// （服务端 Binary.i16FixedPointToFloat(short) * 16 还原成 float，范围是 [-16,16]：
// 线上值 = 滚动量 / 16 * 32767。官方 scrcpy 一格滚轮对应 vScroll=1.0，即线上约 2047。
// 若直接把 v 当 [-1,1] 编码，服务端会再 ×16，一格滚轮变成 16.0，抖音等分页视频会一下
// 跳过 1.5 个视频并停在半截。）
qint16 fixedI16(float v)
{
    v = qBound(-16.0f, v, 16.0f);
    return qint16(v / 16.0f * 32767.0f);
}
} // namespace

ScrcpySession::ScrcpySession(AdbManager *adb, QObject *parent)
    : QObject(parent)
    , m_adb(adb)
{
    m_statsTimer.start();
}

ScrcpySession::~ScrcpySession()
{
    stop();
}

void ScrcpySession::start(const SessionOptions &options)
{
    if (m_state == Starting || m_state == Streaming) {
        emit log(QStringLiteral("已有投屏会话在运行，先停止再启动"), true);
        return;
    }
    m_opts = options;
    m_state = Starting;
    m_sawFirstFrame = false;
    m_dummySkipped = false;
    m_bytesIn = 0;
    m_framesIn = 0;
    m_totalBytes = 0;
    m_totalFrames = 0;
    m_videoW = m_videoH = 0;
    m_ctrlBytes = 0;
    m_ctrlLogTimer.invalidate();
    m_ctrlLogCount = 0;
    m_ctrlLogBytes = 0;
    m_uptime.invalidate();
    const quint64 gen = ++m_gen;
    // 下面每一步都是 adb 异步回调：一旦 stop()/fail() 把状态改走（或又开始了新的一场），
    // 旧回调必须就此停手，否则会在用户已经「停止投屏」之后又把 server 拉起来，
    // 变成一场侧栏停不掉的幽灵会话。
    const auto expired = [this, gen]() { return m_gen != gen || m_state != Starting; };

    // 清掉设备上残留的旧 server（否则旧进程会占着 abstract socket，新会话连不回来）
    m_adb->shell(m_opts.serial,
                 QStringLiteral("pkill -9 -f com.genymobile.scrcpy >/dev/null 2>&1; true"), nullptr);

    m_scid = QStringLiteral("%1").arg(QRandomGenerator::global()->bounded(1, 0x7ffffff), 8, 16, QChar('0'));

    if (m_decoder) {
        m_decoder->stop();
        if (!m_decoder->wait(2000)) {
            emit log(QStringLiteral("解码线程未在 2 秒内退出，强制结束"), true);
            m_decoder->terminate();
            m_decoder->wait(1000);
        }
        m_decoder->deleteLater();
        m_decoder = nullptr;
    }
    m_decoder = new H264Decoder(this);
    // 时间戳必须跟真实帧率走，否则 60fps 流被按 30fps 计时，解码器越攒越慢
    m_decoder->setFrameRate(m_opts.maxFps > 0 ? m_opts.maxFps : 60);
    connect(m_decoder, &H264Decoder::nv12Ready, this,
            [this](const Nv12FramePtr &frame) { emit nv12Frame(frame); });
    connect(m_decoder, &H264Decoder::keyFrameRequested, this, [this]() {
        if (m_state != Streaming || !m_control)
            return;
        // scrcpy 控制消息 TYPE_RESET_VIDEO = 17（无负载）：让服务端立刻重启编码并补一颗 IDR。
        // 积压丢帧后不用干等下一颗 1 秒定时关键帧，把卡顿恢复窗口从最长 1 秒压到几十毫秒。
        sendEmpty(17);
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - m_lastKeyReqLogMs > 3000) {
            m_lastKeyReqLogMs = now;
            emit log(QStringLiteral("[解码] 检测到帧积压，已向手机请求立即补关键帧"));
        }
    });
    connect(m_decoder, &H264Decoder::sizeChanged, this, [this](int w, int h) {
        m_videoW = w;
        m_videoH = h;
        emit videoSizeChanged(w, h);
    });
    connect(m_decoder, &H264Decoder::decodeError, this, [this](const QString &msg) {
        emit log(msg, true);
    });
    connect(m_decoder, &H264Decoder::logInfo, this, [this](const QString &msg) {
        emit log(msg);
    });
    m_decoder->start();

    const QString serial = m_opts.serial;
    // 在 scrcpy-server 启动前记下手机原始息屏时间：stay_awake=true 会把它改到最大值，
    // 而服务端被强杀时不会自己恢复。已有同一台设备的记录则不覆盖。
    DeviceGuard::snapshotScreenTimeoutBlocking(serial, m_opts.stayAwake);
    const QString jar = AdbManager::serverJarPath();
    if (!QFileInfo::exists(jar)) {
        fail(QStringLiteral("缺少 assets/scrcpy-server.jar"));
        return;
    }

    emit log(QStringLiteral("准备投屏：%1（scid=%2）").arg(serial, m_scid));

    // ── 声音输出三态（与老版网页版一致）─────────────────────────
    // both=手机+电脑（Android 13+ 才能复制外放）/ pc=仅电脑（手机静音）/ phone=仅手机（不转发）
    m_audioOn = false;
    m_audioDup = false;
    m_audioBuf.clear();
    m_audioFirstLogged = false;
    m_audioTotalBytes = 0;
    {
        const bool camMode = m_opts.videoSource.startsWith(QLatin1String("camera"));
        const QString mode = m_opts.audioMode.isEmpty() ? QStringLiteral("both") : m_opts.audioMode;
        const bool wantDup = (mode == QLatin1String("both"));
        const bool wantAudio = (mode != QLatin1String("phone"));
        int sdk = 0;
        {
            QProcess p;
            p.start(AdbManager::adbPath(), {"-s", serial, "shell", "getprop ro.build.version.sdk"});
            if (p.waitForFinished(1500))
                sdk = QString::fromUtf8(p.readAllStandardOutput()).trimmed().toInt();
        }
        m_audioDup = wantDup && sdk >= 33 && !camMode;
        m_audioOn = wantAudio && (camMode || m_audioDup || !wantDup);
        if (mode == QLatin1String("phone")) {
            emit log(QStringLiteral("声音输出=仅手机：不转发音频，手机保持原样出声，电脑端静音"));
        } else if (mode == QLatin1String("pc")) {
            emit log(QStringLiteral("声音输出=仅电脑：投屏期间手机会静音，电脑播放声音（断开后自动恢复）"));
        } else if (wantDup && !camMode && sdk > 0 && sdk < 33) {
            emit log(QStringLiteral("Android API %1 不支持「手机同时外放」（需 Android 13+）；"
                                    "已改为仅手机出声，电脑端静音").arg(sdk));
        } else if (m_audioOn) {
            emit log(m_audioDup ? QStringLiteral("声音输出=手机+电脑：电脑播放同时保留手机外放")
                                : QStringLiteral("声音输出=仅电脑：投屏期间手机会静音，电脑播放声音"));
        } else if (wantAudio) {
            emit log(QStringLiteral("未能读取 Android 版本，已改为仅手机出声（电脑端静音）"));
        }
    }

    // 1) 推送 server（/data/local/tmp 根目录上有清理程序会删文件，因此同时留一份在子目录）
    m_adb->run({"-s", serial, "push", jar, "/data/local/tmp/scrcpy-server.jar"},
               [this, serial, expired, gen](bool ok, const QByteArray &out, const QByteArray &err) {
                   if (expired())
                       return;
                   if (!ok) {
                       fail(QStringLiteral("推送 scrcpy-server 失败：%1").arg(QString::fromUtf8(err).trimmed()));
                       return;
                   }
                   // adb push 的进度走 stderr，stdout 多半是空的，不要打出一对空括号
                   const QString pushOut = QString::fromUtf8(out).trimmed();
                   emit log(pushOut.isEmpty() ? QStringLiteral("已推送 scrcpy-server.jar")
                                              : QStringLiteral("已推送 scrcpy-server.jar（%1）").arg(pushOut));
                   m_adb->shell(serial,
                                QStringLiteral("mkdir -p /data/local/tmp/scrcpy_native && cp -f "
                                               "/data/local/tmp/scrcpy-server.jar /data/local/tmp/scrcpy_native/server.jar"),
                                [this, expired, gen](bool, const QByteArray &, const QByteArray &) {
                                    if (expired())
                                        return;
                                    // 2) 本地监听 + adb reverse
                                    if (!m_server) {
                                        m_server = new QTcpServer(this);
                                        connect(m_server, &QTcpServer::newConnection, this, &ScrcpySession::onNewConnection);
                                    }
                                    if (!m_server->isListening()
                                        && !m_server->listen(QHostAddress::LocalHost, 0)) {
                                        fail(QStringLiteral("本地端口监听失败：%1").arg(m_server->errorString()));
                                        return;
                                    }
                                    m_port = m_server->serverPort();
                                    const QString serial2 = m_opts.serial;
                                    const QString target = QStringLiteral("localabstract:scrcpy_%1").arg(m_scid);
                                    m_adb->run({"-s", serial2, "reverse", target, QStringLiteral("tcp:%1").arg(m_port)},
                                               [this, expired, gen](bool ok2, const QByteArray &o2, const QByteArray &e2) {
                                                   if (expired())
                                                       return;
                                                   if (!ok2) {
                                                       fail(QStringLiteral("adb reverse 失败：%1")
                                                                .arg(QString::fromUtf8(e2).trimmed()));
                                                       return;
                                                   }
                                                   emit log(QStringLiteral("反向隧道就绪，本地端口 %1").arg(m_port));
                                                   startServerProcess();
                                               });
                                });
               });
}

void ScrcpySession::startServerProcess()
{
    const QString serial = m_opts.serial;
    const QString jarPath = QStringLiteral("/data/local/tmp/scrcpy-server.jar");

    QStringList parts;
    parts << "CLASSPATH=" + jarPath
          << "app_process" << "/" << "com.genymobile.scrcpy.Server" << QString::fromLatin1(AppInfo::kServerVersion)
          << "scid=" + m_scid
          << "log_level=info"
          << "video=true"
          << QStringLiteral("audio=%1").arg(m_audioOn ? "true" : "false")
          << "control=true"
          << "tunnel_forward=false"
          << "send_dummy_byte=false"
          << "send_device_meta=false"
          << "send_stream_meta=false"
          << "send_frame_meta=true"
          << "video_codec=h264"
          // 1 秒一个关键帧：一旦有包丢失/解码出错，画面最多花屏 1 秒就自愈。
          // scrcpy 默认是 10 秒一个 IDR，游戏这类高动态画面出一次错就要烂十秒。
          << "video_codec_options=i-frame-interval=1"
          << QStringLiteral("max_size=%1").arg(m_opts.maxSize)
          << QStringLiteral("video_bit_rate=%1").arg(m_opts.bitRate)
          << QStringLiteral("max_fps=%1").arg(m_opts.maxFps)
          << QStringLiteral("stay_awake=%1").arg(m_opts.stayAwake ? "true" : "false")
          << QStringLiteral("show_touches=%1").arg(m_opts.showTouches ? "true" : "false")
          << "power_off_on_close=false"
          << "clipboard_autosync=true";

    // 音频参数：raw PCM（48k 双声道 16bit），与老版网页版保持一致
    if (m_audioOn) {
        parts << "audio_codec=raw"
              << (m_opts.videoSource.startsWith(QLatin1String("camera"))
                      ? "audio_source=mic" : "audio_source=output");
        if (m_audioDup)
            parts << "audio_dup=true";
    }

    // 摄像头取流：官方 server 用 video_source=camera + camera_facing 切前后
    if (m_opts.videoSource == QLatin1String("camera_front")
        || m_opts.videoSource == QLatin1String("camera_back")) {
        parts << "video_source=camera"
              << QStringLiteral("camera_facing=%1")
                     .arg(m_opts.videoSource == QLatin1String("camera_front") ? "front" : "back")
              << "camera_high_speed=false";
    } else {
        parts << "video_source=display";
    }

    const QString command = parts.join(' ');

    if (m_proc) {
        m_proc->deleteLater();
        m_proc = nullptr;
    }
    m_proc = new QProcess(this);
    const quint64 gen = m_gen;
    m_proc->setProgram(AdbManager::adbPath());
    m_proc->setArguments({"-s", serial, "shell", command});
    connect(m_proc, &QProcess::readyReadStandardOutput, this, [this]() {
        const QString text = QString::fromUtf8(m_proc->readAllStandardOutput());
        for (QString line : text.split('\n', Qt::SkipEmptyParts)) {
            line = line.trimmed();
            if (line.startsWith(QLatin1String("[server]")))
                line = line.mid(8).trimmed();
            emit log(QStringLiteral("[server] %1").arg(line));
        }
    });
    connect(m_proc, &QProcess::readyReadStandardError, this, [this]() {
        const QString text = QString::fromUtf8(m_proc->readAllStandardError()).trimmed();
        if (!text.isEmpty())
            emit log(QStringLiteral("[server] %1").arg(text), true);
    });
    connect(m_proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, gen](int code, QProcess::ExitStatus) {
                // 只认本场的进程；cleanup() 里已经 disconnect 过，这里再核一次代次以防万一
                if (m_gen != gen || (m_state != Streaming && m_state != Starting))
                    return;
                fail(QStringLiteral("scrcpy-server 已退出（代码 %1）").arg(code));
            });

    m_proc->start();
    emit log(QStringLiteral("启动 scrcpy-server %1 …").arg(QString::fromLatin1(AppInfo::kServerVersion)));

    // 等待手机把两个 socket 连回来
    if (!m_acceptTimer) {
        m_acceptTimer = new QTimer(this);
        m_acceptTimer->setSingleShot(true);
        connect(m_acceptTimer, &QTimer::timeout, this, [this]() {
            if (m_state == Starting)
                fail(QStringLiteral("等待视频流超时：手机没有连回本地端口（可重插 USB 或重启 adb）"));
        });
    }
    m_acceptTimer->start(15000);
}

void ScrcpySession::onNewConnection()
{
    while (m_server && m_server->hasPendingConnections()) {
        QTcpSocket *sock = m_server->nextPendingConnection();
        // 低延迟两个开关：
        // 1) TCP_NODELAY，别让 Nagle 攒包（几十毫秒的额外等待）；
        // 2) 收包缓冲压到 32KB。Windows 会自动把接收窗口涨到几 MB，
        //    一旦 UI 线程偶尔忙一下，内核里就悄悄堆了几百毫秒的数据，
        //    表现就是「画面稳定地慢半秒」而不是掉帧。
        sock->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        sock->setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 32 * 1024);
        if (!m_video) {
            m_video = sock;
            connect(m_video, &QTcpSocket::readyRead, this, &ScrcpySession::onVideoReadyRead);
            connect(m_video, &QTcpSocket::disconnected, this, [this]() {
                if (m_state == Streaming)
                    fail(QStringLiteral("视频连接已断开"));
            });
        } else if (!m_audio && m_audioOn) {
            m_audio = sock;
            connect(m_audio, &QTcpSocket::readyRead, this, &ScrcpySession::onAudioReadyRead);
            connect(m_audio, &QTcpSocket::disconnected, this, [this]() {
                if (m_state == Streaming)
                    emit log(QStringLiteral("音频连接已断开"), true);
                m_audio = nullptr;
            });
            emit log(QStringLiteral("音频通道已连接"));
        } else if (!m_control) {
            m_control = sock;
            connect(m_control, &QTcpSocket::readyRead, this, &ScrcpySession::onControlReadyRead);
            connect(m_control, &QTcpSocket::disconnected, this, [this]() {
                emit log(QStringLiteral("控制通道已断开"), true);
                m_control = nullptr;
            });
            emit log(QStringLiteral("控制通道已连接"));
        } else {
            sock->disconnectFromHost();
            sock->deleteLater();
        }
    }
}

void ScrcpySession::onVideoReadyRead()
{
    if (!m_video)
        return;
    const QByteArray chunk = m_video->readAll();
    m_bytesIn += chunk.size();
    m_totalBytes += chunk.size();

    // ── 链路诊断 ─────────────────────────────────────────────
    if (!m_readClock.isValid())
        m_readClock.start();
    {
        const qint64 now = m_readClock.elapsed();
        const qint64 gap = m_lastReadMs ? (now - m_lastReadMs) : 0;
        if (gap > m_maxReadGap)
            m_maxReadGap = gap;
        m_lastReadMs = now;
        m_lastChunkBytes = chunk.size();
        m_bytesThisRound += chunk.size();
        ++m_readsThisRound;
    }

    m_videoBuf.append(chunk);

    // 兜底：包头正常但长度永远收不满时，缓冲区会一直涨。给个硬上限免得把内存吃光。
    if (m_videoBuf.size() > 48 * 1024 * 1024) {
        fail(QStringLiteral("视频数据缓存异常堆积（%1 MB），已中断连接")
                 .arg(m_videoBuf.size() / 1024.0 / 1024.0, 0, 'f', 1));
        return;
    }

    // 所有读取都在本地游标上做，循环结束后最多整体前移一次；
    // 以前每解析一个包就 remove(0, n) 一次，一次读到几十帧 / 几百 KB 时是 O(n²) 的 memmove，
    // 正好在「刚连接」和「空闲后恢复」这种突发数据时把 GUI 线程卡住几十毫秒。
    const int total = m_videoBuf.size();
    const uchar *base = reinterpret_cast<const uchar *>(m_videoBuf.constData());
    int pos = 0;
    bool aborted = false;
    while (total - pos >= 12) {
        const uchar *p = base + pos;
        const quint64 ptsFlags = be64(p);
        const quint32 size = be32(p + 8);

        if (ptsFlags >> 63) {                     // 会话包（分辨率/旋转变化）
            const quint32 w = be32(p + 4);
            const quint32 h = be32(p + 8);
            if (w > 0 && h > 0) {
                m_videoW = int(w);
                m_videoH = int(h);
                emit videoSizeChanged(m_videoW, m_videoH);
            }
            pos += 12;
            continue;
        }
        if (size > quint32(kMaxPayload)) {
            fail(QStringLiteral("视频数据包异常（%1 字节），已中断").arg(size));
            aborted = true;
            break;
        }
        if (quint32(total - pos) < 12 + size)
            break;

        const uchar *payload = p + 12;
        const int payloadSize = int(size);
        pos += 12 + payloadSize;

        if (ptsFlags & (quint64(1) << 62)) {      // config 包（SPS/PPS）
            if (m_decoder)
                m_decoder->setExtraData(QByteArray(reinterpret_cast<const char *>(payload), payloadSize));
            emit log(QStringLiteral("收到编解码配置（SPS/PPS，%1 字节）").arg(size));
            continue;
        }

        ++m_framesIn;
        ++m_totalFrames;
        ++m_framesThisRound;

        // ── 管线抖动诊断 ────────────────────────────────────────
        // 包头的 pts 是手机侧给这一帧打的呈现时间（手机单调时钟），
        // 它与「PC 收到的墙钟时刻」的差里含一个未知的固定偏移，
        // 但差值本身的跨度（max-min）就是链路抖动量：
        // 跨度小 = 管线延迟固定；跨度大 = 中间有队列在积压。
        // 注意：低 61 位才是 pts，bit61 是关键帧标记，必须掩掉，否则每颗 IDR 都会算出 2^61 的假时差。
        {
            const qint64 ptsUs = qint64(ptsFlags & ((quint64(1) << 61) - 1));
            if (ptsUs > 0) {
                const qint64 diff = QDateTime::currentMSecsSinceEpoch() - ptsUs / 1000;
                if (m_ptsDiffMin == 0 || diff < m_ptsDiffMin)
                    m_ptsDiffMin = diff;
                if (diff > m_ptsDiffMax)
                    m_ptsDiffMax = diff;
                ++m_ptsDiffCount;
            }
        }

        if (m_decoder)
            m_decoder->push(reinterpret_cast<const char *>(payload), payloadSize);

        if (!m_sawFirstFrame) {
            m_sawFirstFrame = true;
            m_state = Streaming;
            if (m_acceptTimer)
                m_acceptTimer->stop();
            emit log(QStringLiteral("已收到首个视频包，解码中…"));
            m_uptime.start();
            emit started();
            if (m_opts.turnScreenOff)
                QTimer::singleShot(400, this, [this]() { setScreenPower(false); });
        }
    }
    if (aborted)
        return;
    if (pos > 0) {
        if (pos >= m_videoBuf.size())
            m_videoBuf.clear();          // 保留已分配容量，避免下一轮反复 realloc
        else
            m_videoBuf.remove(0, pos);   // 每轮 readyRead 最多搬一次
    }

    if (m_statsTimer.elapsed() > 5000) {
        m_statsTimer.restart();
        const double fps = m_framesIn / 5.0;
        emit log(QStringLiteral("视频流：%1 fps，累计 %2 MB")
                     .arg(fps, 0, 'f', 1)
                     .arg(m_bytesIn / 1024.0 / 1024.0, 0, 'f', 1));
        // 链路诊断：一次读到几帧、平均间隔、最大间隔、每次读多少字节
        if (m_readsThisRound > 0) {
            qDebug().noquote()
                << QStringLiteral("[诊断] 读取 %1 次 / %2 帧，每次 %3 字节，间隔峰值 %4 ms")
                       .arg(m_readsThisRound)
                       .arg(m_framesThisRound)
                       .arg(qint64(m_bytesThisRound / m_readsThisRound))
                       .arg(m_maxReadGap);
        }
        if (m_ptsDiffCount > 0) {
            qDebug().noquote() << QStringLiteral("[诊断] 包时差跨度 %1 ms（%2 帧，最小 %3，最大 %4）")
                                      .arg(m_ptsDiffMax - m_ptsDiffMin)
                                      .arg(m_ptsDiffCount)
                                      .arg(m_ptsDiffMin)
                                      .arg(m_ptsDiffMax);
        }
        m_ptsDiffMin = 0;
        m_ptsDiffMax = 0;
        m_ptsDiffCount = 0;
        m_readsThisRound = 0;
        m_bytesThisRound = 0;
        m_framesThisRound = 0;
        m_maxReadGap = 0;
        m_framesIn = 0;
        m_bytesIn = 0;
    }
}

bool ScrcpySession::isAudioPlaying() const
{
    return m_audioOn && m_player && m_player->isActive();
}

void ScrcpySession::setAudioMuted(bool muted)
{
    if (m_player)
        m_player->setMuted(muted);
}

void ScrcpySession::onAudioReadyRead()
{
    if (!m_audio)
        return;
    m_audioBuf.append(m_audio->readAll());
    if (m_audioBuf.size() > 4 * 1024 * 1024) {
        m_audioBuf.clear();
        emit log(QStringLiteral("音频缓存异常堆积，已丢弃旧数据"), true);
        return;
    }
    if (!m_player) {
        m_player = new AudioPlayer;
        if (!m_player->start(48000, 2))
            emit log(QStringLiteral("电脑扬声器打开失败：%1").arg(m_player->lastError()), true);
    }
    // scrcpy 5.x：逐包 12 字节帧头（pts u64 BE + len u32 BE），后面是 s16le 双声道 PCM
    // 与视频一样用游标解析，循环结束只前移/清理一次，避免每 20 ms 一包做 remove(0,n)
    const int total = m_audioBuf.size();
    const uchar *base = reinterpret_cast<const uchar *>(m_audioBuf.constData());
    int pos = 0;
    while (total - pos >= 12) {
        const uchar *p = base + pos;
        const quint64 ptsFlags = be64(p);
        const quint32 size = be32(p + 8);
        if (size == 0 || size > 1024 * 1024 || (size & 1u)) {
            // 认不出帧头：把剩余数据按原始 PCM 直接播放，避免整段没声音
            if (m_player && total > pos)
                m_player->write(QByteArray(reinterpret_cast<const char *>(base + pos), total - pos));
            pos = total;
            break;
        }
        if (quint32(total - pos) < 12 + size)
            break;
        const QByteArray payload(reinterpret_cast<const char *>(p + 12), int(size));
        pos += 12 + int(size);
        if (ptsFlags & (quint64(1) << 62))   // config 包跳过
            continue;
        m_audioTotalBytes += payload.size();
        if (!m_audioFirstLogged) {
            m_audioFirstLogged = true;
            emit log(QStringLiteral("已收到首个音频包（%1 字节，PCM 48kHz 双声道）").arg(payload.size()));
        }
        if (m_player)
            m_player->write(payload);
        if (m_player && !m_player->isMuted())
            emit audioPcm(payload);
    }
    if (pos > 0) {
        if (pos >= m_audioBuf.size())
            m_audioBuf.clear();
        else
            m_audioBuf.remove(0, pos);
    }
}

void ScrcpySession::onControlReadyRead()
{
    if (!m_control)
        return;
    m_controlBuf.append(m_control->readAll());
    while (m_controlBuf.size() >= 1) {
        const uchar type = uchar(m_controlBuf.at(0));
        if (type == 0) {                       // 设备剪贴板
            if (m_controlBuf.size() < 5)
                return;
            const quint32 len = be32(reinterpret_cast<const uchar *>(m_controlBuf.constData()) + 1);
            if (len > 1024 * 1024) {
                m_controlBuf.clear();
                return;
            }
            if (quint32(m_controlBuf.size()) < 5 + len)
                return;
            const QString text = QString::fromUtf8(m_controlBuf.mid(5, int(len)));
            m_controlBuf.remove(0, 5 + int(len));
            emit deviceClipboard(text);
        } else if (type == 1) {                // 剪贴板 ACK
            if (m_controlBuf.size() < 9)
                return;
            m_controlBuf.remove(0, 9);
        } else {
            m_controlBuf.clear();
        }
    }
}

void ScrcpySession::writeControl(const QByteArray &payload)
{
    if (!m_control || m_control->state() != QAbstractSocket::ConnectedState) {
        static qint64 lastWarn = 0;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - lastWarn > 2000) {
            lastWarn = now;
            emit log(QStringLiteral("控制通道未连接，指令未发送（类型 %1）")
                         .arg(int(payload.isEmpty() ? -1 : payload.at(0))), true);
        }
        return;
    }
    m_control->write(payload);
    m_control->flush();
    m_ctrlBytes += payload.size();
    // 每条控制指令都 appendHtml 会拖慢画面：首条立即记，之后按 1 秒聚合一次并带上条数
    if (!m_ctrlLogTimer.isValid())
        m_ctrlLogTimer.start();
    ++m_ctrlLogCount;
    m_ctrlLogBytes += payload.size();
    if (m_ctrlLogCount == 1 || m_ctrlLogTimer.elapsed() >= 1000) {
        emit log(QStringLiteral("[控制] 发送 %1 条，%2 字节（累计 %3，待发 %4，控制口=%5）")
                     .arg(m_ctrlLogCount)
                     .arg(m_ctrlLogBytes)
                     .arg(m_ctrlBytes)
                     .arg(m_control->bytesToWrite())
                     .arg(m_control->localPort()));
        m_ctrlLogTimer.restart();
        m_ctrlLogCount = 0;
        m_ctrlLogBytes = 0;
    }
}

void ScrcpySession::sendTouchInternal(int action, quint64 id, int x, int y, float pressure, int buttons)
{
    QByteArray b;
    b.reserve(32);
    b.append(char(2));                       // TYPE_INJECT_TOUCH_EVENT
    b.append(char(action));
    put64(b, id);
    put32(b, quint32(qMax(0, x)));
    put32(b, quint32(qMax(0, y)));
    put16(b, quint16(qMax(0, m_videoW)));
    put16(b, quint16(qMax(0, m_videoH)));
    put16(b, quint16(qBound(0.0f, pressure, 1.0f) * 65535.0f));
    put32(b, quint32(buttons));
    put32(b, quint32(buttons));
    writeControl(b);
}

void ScrcpySession::sendTouch(int action, quint64 pointerId, int x, int y, float pressure, int buttons)
{
    sendTouchInternal(action, pointerId, x, y, pressure, buttons);
}

void ScrcpySession::sendScroll(int x, int y, float hScroll, float vScroll)
{
    QByteArray b;
    b.reserve(21);
    b.append(char(3));                       // TYPE_INJECT_SCROLL_EVENT
    put32(b, quint32(qMax(0, x)));
    put32(b, quint32(qMax(0, y)));
    put16(b, quint16(qMax(0, m_videoW)));
    put16(b, quint16(qMax(0, m_videoH)));
    put16(b, quint16(fixedI16(hScroll)));
    put16(b, quint16(fixedI16(vScroll)));
    put32(b, 0);
    writeControl(b);
}

void ScrcpySession::sendKey(int action, int keyCode, int metaState, int repeat)
{
    QByteArray b;
    b.append(char(0));                       // TYPE_INJECT_KEYCODE
    b.append(char(action));
    put32(b, quint32(keyCode));
    put32(b, quint32(repeat));
    put32(b, quint32(metaState));
    writeControl(b);
}

void ScrcpySession::sendText(const QString &text)
{
    if (text.isEmpty())
        return;
    const QByteArray utf8 = text.toUtf8();
    QByteArray b;
    b.append(char(1));                       // TYPE_INJECT_TEXT
    put32(b, quint32(utf8.size()));
    b.append(utf8);
    writeControl(b);
}

void ScrcpySession::sendClipboard(const QString &text, bool paste)
{
    const QByteArray utf8 = text.toUtf8().left(256 * 1024);
    QByteArray b;
    b.append(char(9));                       // TYPE_SET_CLIPBOARD
    put64(b, quint64(QDateTime::currentMSecsSinceEpoch()));
    b.append(char(paste ? 1 : 0));
    put32(b, quint32(utf8.size()));
    b.append(utf8);
    writeControl(b);
}

void ScrcpySession::sendEmpty(int type)
{
    QByteArray b;
    b.append(char(type));
    writeControl(b);
}

void ScrcpySession::getClipboard()
{
    QByteArray b;
    b.append(char(8));   // TYPE_GET_CLIPBOARD
    b.append(char(0));   // copy key = NONE：只读取，不改手机剪贴板
    writeControl(b);
}

void ScrcpySession::sendBackOrScreenOn(int action)
{
    QByteArray b;
    b.append(char(4));
    b.append(char(action));
    writeControl(b);
}

void ScrcpySession::setScreenPower(bool on)
{
    QByteArray b;
    b.append(char(10));
    b.append(char(on ? 1 : 0));
    writeControl(b);
}

void ScrcpySession::rotateDevice()
{
    sendEmpty(11);
}

qint64 ScrcpySession::uptimeMs() const
{
    return (m_state == Streaming && m_uptime.isValid()) ? m_uptime.elapsed() : 0;
}

qint64 ScrcpySession::droppedFrames() const
{
    return m_decoder ? m_decoder->droppedFrames() : 0;
}

void ScrcpySession::stop()
{
    if (m_state == Idle)
        return;
    const QString serial = m_opts.serial;
    const bool sleepOnClose = Settings::screenOffOnClose();
    m_state = Stopping;
    cleanup(true);

    // 「关闭投屏时熄屏」：停止后顺手把手机锁屏
    if (sleepOnClose && m_adb && !serial.isEmpty())
        m_adb->shell(serial, QStringLiteral("input keyevent 223"),
                     [](bool, const QByteArray &, const QByteArray &) {});
}

void ScrcpySession::fail(const QString &reason)
{
    if (m_state == Idle || m_state == Stopping)
        return;
    emit log(reason, true);
    m_state = Stopping;
    cleanup(false);
    emit failed(reason);
}

void ScrcpySession::cleanup(bool emitStopped)
{
    Q_UNUSED(emitStopped);
    ++m_gen;   // 让还在路上的启动回调全部过期
    if (m_acceptTimer)
        m_acceptTimer->stop();

    if (m_video) {
        m_video->disconnect(this);
        m_video->abort();
        m_video->deleteLater();
        m_video = nullptr;
    }
    if (m_audio) {
        m_audio->disconnect(this);
        m_audio->abort();
        m_audio->deleteLater();
        m_audio = nullptr;
    }
    if (m_player) {
        m_player->stop();
        delete m_player;
        m_player = nullptr;
    }
    m_audioBuf.clear();
    m_audioOn = false;
    m_audioDup = false;
    m_audioFirstLogged = false;
    if (m_control) {
        m_control->disconnect(this);
        m_control->abort();
        m_control->deleteLater();
        m_control = nullptr;
    }
    if (m_server) {
        m_server->close();
        m_server->deleteLater();
        m_server = nullptr;
    }
    if (m_decoder) {
        m_decoder->stop();
        if (!m_decoder->wait(2000)) {
            emit log(QStringLiteral("解码线程未在 2 秒内退出，强制结束"), true);
            m_decoder->terminate();
            m_decoder->wait(1000);
        }
        m_decoder->deleteLater();
        m_decoder = nullptr;
    }
    if (m_proc) {
        m_proc->disconnect(this);
        if (m_proc->state() != QProcess::NotRunning) {
            m_proc->kill();
            m_proc->waitForFinished(1000);
        }
        m_proc->deleteLater();
        m_proc = nullptr;
    }

    const QString serial = m_opts.serial;
    if (!serial.isEmpty() && !m_scid.isEmpty()) {
        m_adb->shell(serial, QStringLiteral("pkill -9 -f '[c]om.genymobile.scrcpy'"), nullptr);
        // adb reverse --remove 认的是「手机侧的 socket 名」（建立隧道时传的那个），
        // 不是本地 tcp 端口。早先写成 tcp:端口，adb 报 listener not found，
        // 隧道条目就一直挂在 adb server 里，投一次多一条。
        if (m_port)
            m_adb->run({"-s", serial, "reverse", "--remove",
                        QStringLiteral("localabstract:scrcpy_%1").arg(m_scid)},
                       nullptr, 8000);
    }

    m_videoBuf.clear();
    m_controlBuf.clear();
    m_videoW = m_videoH = 0;
    m_state = Idle;
    emit stopped();
}

