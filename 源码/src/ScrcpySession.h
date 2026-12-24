#pragma once

#include "VideoFrame.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QString>

class AdbManager;
class H264Decoder;
class QProcess;
class QTcpServer;
class QTcpSocket;
class AudioPlayer;
class QTimer;

struct SessionOptions {
    int maxSize = 1280;        // 0 = 原始分辨率
    int bitRate = 8000000;
    int maxFps = 60;
    bool stayAwake = true;
    bool showTouches = false;
    bool turnScreenOff = false;
    bool audio = false;
    // both=手机+电脑 / pc=仅电脑（手机静音） / phone=仅手机（电脑不转发）
    QString audioMode = QStringLiteral("both");
    QString serial;
    // display / camera_front / camera_back —— 对应 server 的 video_source / camera_facing
    QString videoSource = QStringLiteral("display");
};

// 纯 adb + scrcpy-server(5.0.1) 的投屏会话：
//   adb reverse 反向隧道 → server 主动连回来（video / control 两个 socket）。
class ScrcpySession : public QObject
{
    Q_OBJECT
public:
    enum State { Idle, Starting, Streaming, Stopping };

    explicit ScrcpySession(AdbManager *adb, QObject *parent = nullptr);
    ~ScrcpySession() override;

    void start(const SessionOptions &options);
    void stop();
    State state() const { return m_state; }
    bool isStreaming() const { return m_state == Streaming; }

    int videoWidth() const { return m_videoW; }
    int maxFps() const { return m_opts.maxFps; }
    int videoHeight() const { return m_videoH; }
    // 以下两个是整场投屏的累计值（停止前只增不减），状态页的「帧数 / 累计流量」用它们
    qint64 receivedBytes() const { return m_totalBytes; }
    qint64 frameCount() const { return m_totalFrames; }
    // 本次投屏已运行毫秒数（收到首帧起算），没在投屏返回 0
    qint64 uptimeMs() const;
    // 解码跟不上时被丢弃的帧数（整场累计）
    qint64 droppedFrames() const;

    // 音频转发（PCM 播放）状态，供状态页显示
    bool isAudioPlaying() const;
    void setAudioMuted(bool muted);
    int audioBytes() const { return int(m_audioTotalBytes); }

    // ---- 控制通道 ----
    void sendTouch(int action, quint64 pointerId, int x, int y, float pressure, int buttons);
    void sendScroll(int x, int y, float hScroll, float vScroll);
    void sendKey(int action, int keyCode, int metaState = 0, int repeat = 0);
    void sendText(const QString &text);
    void sendClipboard(const QString &text, bool paste);
    void getClipboard();               // 主动向手机索取剪贴板（结果走 deviceClipboard）
    void sendEmpty(int type);          // 5/6/7 面板类命令
    void sendBackOrScreenOn(int action);
    void setScreenPower(bool on);
    void rotateDevice();

signals:
    void log(const QString &line, bool error = false);
    void started();
    void stopped();
    void failed(const QString &reason);
    // 解码输出直接是 NV12 三个平面（共享引用传递，不再整帧拷贝），渲染层上传成纹理
    void nv12Frame(const Nv12FramePtr &frame);
    void videoSizeChanged(int width, int height);
    void deviceClipboard(const QString &text);
    void audioPcm(const QByteArray &pcm);

private:
    void fail(const QString &reason);
    void cleanup(bool emitStopped);
    void onNewConnection();
    void onVideoReadyRead();
    void onAudioReadyRead();
    void onControlReadyRead();
    void startServerProcess();
    void writeControl(const QByteArray &payload);
    void sendTouchInternal(int action, quint64 id, int x, int y, float pressure, int buttons);

    AdbManager *m_adb = nullptr;
    SessionOptions m_opts;
    State m_state = Idle;

    QTcpServer *m_server = nullptr;
    QTcpSocket *m_video = nullptr;
    QTcpSocket *m_audio = nullptr;
    QTcpSocket *m_control = nullptr;
    AudioPlayer *m_player = nullptr;
    bool m_audioOn = false;
    bool m_audioDup = false;
    QByteArray m_audioBuf;
    bool m_audioFirstLogged = false;
    qint64 m_audioTotalBytes = 0;
    QProcess *m_proc = nullptr;
    QTimer *m_acceptTimer = nullptr;
    H264Decoder *m_decoder = nullptr;

    QByteArray m_videoBuf;
    QByteArray m_controlBuf;
    QString m_scid;
    quint16 m_port = 0;
    int m_videoW = 0;
    int m_videoH = 0;
    bool m_sawFirstFrame = false;
    bool m_dummySkipped = false;
    // m_bytesIn / m_framesIn 只服务每 5 秒一次的「包/秒」日志，打完就清零；
    // 对外的累计值另用 m_totalBytes / m_totalFrames，避免状态页读数跟着归零。
    qint64 m_bytesIn = 0;
    qint64 m_ctrlBytes = 0;
    // 控制事件日志节流：触摸拖动每秒几十条，逐条写进状态页会把 GUI 线程拖慢
    QElapsedTimer m_ctrlLogTimer;
    int m_ctrlLogCount = 0;
    qint64 m_ctrlLogBytes = 0;
    qint64 m_framesIn = 0;
    qint64 m_totalBytes = 0;
    qint64 m_totalFrames = 0;
    QElapsedTimer m_statsTimer;
    QElapsedTimer m_uptime;
    // 启动流程是异步的（推 jar → 建隧道 → 起 server），每次 start() 加一；
    // 中途 stop()/fail() 之后，残留的回调凭它判断自己是否已过期，不再继续往下走。
    quint64 m_gen = 0;

    // 链路诊断：看「一次 readyRead 拿到多少帧、两次之间隔多久」，
    // 用来区分「数据实时到达」还是「socket 缓冲里已经积压了几百毫秒」。
    QElapsedTimer m_readClock;
    qint64 m_lastReadMs = 0;
    qint64 m_maxReadGap = 0;
    qint64 m_readsThisRound = 0;
    qint64 m_lastChunkBytes = 0;
    qint64 m_bytesThisRound = 0;
    qint64 m_framesThisRound = 0;

    // 管线抖动：pts 与到达墙钟之差的最小/最大值
    qint64 m_ptsDiffMin = 0;
    qint64 m_ptsDiffMax = 0;
    qint64 m_ptsDiffCount = 0;
    // 「请求关键帧」日志节流，避免卡顿期间刷屏
    qint64 m_lastKeyReqLogMs = 0;
};
