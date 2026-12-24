#include "H264Decoder.h"

#include "Trace.h"

#include <QDateTime>
#include <QDebug>
#include <QMutexLocker>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
}

#include <cstring>

// 解码后端：FFmpeg libavcodec（与官方 scrcpy 同一条路线）。
//
// 为什么不用 Windows 自带的 Media Foundation / DXVA MFT：
// 实测那套硬解 MFT 会把输出帧攒在内部（稳定落后 32 帧 ≈ 533 ms）才交货，
// 导致端到端延迟固定在半秒以上；把 CODECAPI_AVLowLatencyMode 前移到设类型之前、
// 每帧强制 drainOutput 都无法消除。官方 scrcpy 用的是 FFmpeg，实测同一台手机
// 端到端 72 ms，所以这里换成 FFmpeg：单线程解码 + LOW_DELAY，逐帧直出。

namespace {

bool hasStartCode(const QByteArray &d, int pos)
{
    if (pos + 3 <= d.size()) {
        const quint8 *p = reinterpret_cast<const quint8 *>(d.constData()) + pos;
        if (p[0] == 0 && p[1] == 0 && p[2] == 1)
            return true;
        if (pos + 4 <= d.size() && p[0] == 0 && p[1] == 0 && p[2] == 0 && p[3] == 1)
            return true;
    }
    return false;
}

// 访问单元里是否有 IDR（NAL type 5）或 SPS（7）
bool isKeyFrame(const QByteArray &d)
{
    for (int i = 0; i + 4 < d.size(); ++i) {
        if (!hasStartCode(d, i))
            continue;
        int off = i;
        while (off < d.size() && quint8(d.at(off)) == 0)
            ++off;
        if (off >= d.size() || quint8(d.at(off)) != 1)
            continue;
        ++off;
        if (off >= d.size())
            break;
        const int type = quint8(d.at(off)) & 0x1F;
        if (type == 5 || type == 7)
            return true;
    }
    return false;
}

// 队列最多容忍的积压帧数：约 24 帧，足够吸收每秒一颗大 IDR 关键帧造成的解码尖峰
// （不会把尖峰误判成积压而丢帧重请 IDR，反而制造二次卡顿）；真出现持续积压时再丢到下一颗关键帧。
constexpr int kMaxQueue = 24;

// 优先让 FFmpeg 使用 D3D11VA 硬解（原始分辨率 1200×2608 下软解单颗 IDR 约 30–35 ms，
// 正好每秒制造一次掉帧）；硬解不可用时自动回退到软解。
enum AVPixelFormat preferD3D11Format(AVCodecContext *, const enum AVPixelFormat *formats)
{
    for (const enum AVPixelFormat *p = formats; *p != AV_PIX_FMT_NONE; ++p) {
        if (*p == AV_PIX_FMT_D3D11)
            return *p;
    }
    return formats[0];
}

} // namespace

H264Decoder::H264Decoder(QObject *parent)
    : QThread(parent)
{
}

H264Decoder::~H264Decoder()
{
    stop();
    // QThread 在仍运行时被销毁会让 Qt 直接 qFatal 并 abort（0xc0000409），
    // 所以宁可真把它掐断，也不能把运行中的线程丢给析构函数。
    if (!wait(3000)) {
        qWarning("[解码] 线程未在 3 秒内退出，强制终止");
        terminate();
        wait(1000);
    }
}

void H264Decoder::deliverFrame()
{
    Nv12FramePtr frame;
    qint64 arriveMs = 0;
    {
        QMutexLocker lock(&m_frameMutex);
        frame.swap(m_latestFrame);
        arriveMs = m_latestArriveMs;
    }
    m_framePosted.storeRelease(0);

    if (arriveMs > 0 && m_clock.isValid()) {
        const qint64 wait = m_clock.elapsed() - arriveMs;
        m_guiWaitSum += wait;
        if (wait > m_guiWaitMax)
            m_guiWaitMax = wait;
        if (++m_guiWaitCount >= 60) {
            qDebug().noquote() << QStringLiteral("[诊断] 界面线程取帧等待 均值 %1 ms，峰值 %2 ms")
                                      .arg(qint64(m_guiWaitSum / m_guiWaitCount))
                                      .arg(m_guiWaitMax);
            m_guiWaitSum = 0;
            m_guiWaitCount = 0;
            m_guiWaitMax = 0;
        }
    }

    if (frame && frame->w > 0 && frame->h > 0 && !frame->y.isEmpty())
        emit nv12Ready(frame);
}

void H264Decoder::requestKeyFrame()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 last = m_lastKeyReqMs.loadAcquire();
    if (last != 0 && now - last < 400)
        return;
    if (!m_lastKeyReqMs.testAndSetOrdered(last, now))
        return;
    qDebug().noquote() << QStringLiteral("[诊断] 帧队列积压，请求手机立即补关键帧（累计丢帧 %1）")
                              .arg(m_dropped.loadAcquire());
    emit keyFrameRequested();
}

void H264Decoder::push(const char *data, int size)
{
    if (!data || size <= 0)
        return;
    bool askKey = false;
    {
        QMutexLocker lock(&m_mutex);
        // H.264 帧间有依赖：压缩包不能随便丢，丢一个 P 帧后面全花。
        // 积压时先找队列里最后一个关键帧，只丢掉它之前的旧帧，从这颗关键帧起解；
        // 队列里只有开头的关键帧、后面全是 P 帧且已经超过上限时，清空队列并立刻
        // 请求服务端补一颗 IDR（scrcpy RESET_VIDEO），不必干等下一颗定时关键帧。
        if (m_queue.size() >= kMaxQueue) {
            int keepFrom = -1;
            for (int i = m_queue.size() - 1; i >= 0; --i) {
                if (isKeyFrame(m_queue.at(i))) {
                    keepFrom = i;
                    break;
                }
            }
            if (keepFrom > 0) {
                for (int i = 0; i < keepFrom; ++i) {
                    m_queue.dequeue();
                    if (!m_arriveQ.isEmpty())
                        m_arriveQ.dequeue();
                }
                m_dropped.fetchAndAddRelaxed(keepFrom);
                // run() 见到 needKey 会先 flush 解码器，再从队首这颗关键帧重新起解
                m_needKey.storeRelease(1);
            } else {
                m_dropped.fetchAndAddRelaxed(m_queue.size());
                m_queue.clear();
                m_arriveQ.clear();
                m_needKey.storeRelease(1);
                askKey = true;
            }
        }
        QByteArray au(size, Qt::Uninitialized);
        memcpy(au.data(), data, size_t(size));
        m_queue.enqueue(au);
        if (m_queue.size() > m_queueMax)
            m_queueMax = m_queue.size();
        m_arriveQ.enqueue(m_clock.isValid() ? m_clock.elapsed() : 0);
        m_wait.wakeOne();
    }
    if (askKey)
        requestKeyFrame();
}

void H264Decoder::push(const QByteArray &accessUnit)
{
    if (accessUnit.isEmpty())
        return;
    push(accessUnit.constData(), accessUnit.size());
}

void H264Decoder::setExtraData(const QByteArray &annexB)
{
    QMutexLocker lock(&m_mutex);
    if (!annexB.isEmpty())
        m_extradata = annexB;
}

void H264Decoder::setFrameRate(int fps)
{
    m_frameRate.storeRelease(qBound(1, fps, 240));
}

void H264Decoder::flushQueue()
{
    QMutexLocker lock(&m_mutex);
    m_queue.clear();
    m_arriveQ.clear();
}

void H264Decoder::stop()
{
    {
        QMutexLocker lock(&m_mutex);
        m_stop = true;
        m_queue.clear();
        m_arriveQ.clear();
    }
    m_wait.wakeAll();
}

void H264Decoder::run()
{
    nt::trace("[run] 进入解码线程（ffmpeg）");
    m_clock.start();

    // 先等 SPS/PPS（config 包）到达，交给解码器当 extradata
    QByteArray spsPps;
    for (int waited = 0; waited < 400; ++waited) {
        {
            QMutexLocker lock(&m_mutex);
            if (m_stop)
                break;
            if (!m_extradata.isEmpty()) {
                spsPps = m_extradata;
                break;
            }
        }
        QThread::msleep(25);
    }
    if (m_stop)
        return;

    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    if (!codec) {
        emit decodeError(QStringLiteral("找不到 H.264 解码器（FFmpeg）"));
        return;
    }

    // 先试 D3D11VA 硬解；avcodec_open2 失败则回退软解。SCRCPY_SW_DECODE=1 可强制软解排查。
    const bool forceSw = qEnvironmentVariableIsSet("SCRCPY_SW_DECODE");
    AVCodecContext *ctx = nullptr;
    AVBufferRef *hwDevice = nullptr;
    for (int attempt = 0; attempt < 2 && !ctx; ++attempt) {
        AVCodecContext *c = avcodec_alloc_context3(codec);
        if (!c)
            break;
        // 低延迟三件套：
        // 1) LOW_DELAY 让解码器不做预读/重排；
        // 2) 软解只开 slice 级并行（同一帧内多个切片分到多核），不引入整帧延迟；
        // 3) 不开 FAST——它会跳过码流一致性检查，把损坏的帧当正常帧吐出来，表现为花屏。
        c->flags |= AV_CODEC_FLAG_LOW_DELAY;
        bool useHw = false;
        if (attempt == 0 && !forceSw) {
            if (!hwDevice
                && av_hwdevice_ctx_create(&hwDevice, AV_HWDEVICE_TYPE_D3D11VA, nullptr, nullptr, 0) < 0)
                hwDevice = nullptr;
            if (hwDevice) {
                c->hw_device_ctx = av_buffer_ref(hwDevice);
                c->get_format = preferD3D11Format;
                c->thread_count = 1;   // 硬解由 GPU 完成，不需要多线程
                useHw = true;
            }
        }
        if (!useHw) {
            c->thread_type = FF_THREAD_SLICE;
            c->thread_count = qBound(2, QThread::idealThreadCount() / 2, 6);
        }

        if (!spsPps.isEmpty()) {
            c->extradata = static_cast<uint8_t *>(
                av_mallocz(size_t(spsPps.size()) + AV_INPUT_BUFFER_PADDING_SIZE));
            if (c->extradata) {
                memcpy(c->extradata, spsPps.constData(), size_t(spsPps.size()));
                c->extradata_size = spsPps.size();
            }
        }

        if (avcodec_open2(c, codec, nullptr) >= 0) {
            ctx = c;
        } else {
            if (useHw)
                emit logInfo(QStringLiteral("D3D11VA 硬解初始化失败，回退软解"));
            else
                emit decodeError(QStringLiteral("H.264 解码器初始化失败（FFmpeg avcodec_open2）"));
            avcodec_free_context(&c);
            if (attempt == 0 && forceSw)
                break;   // 强制软解时不再重试
        }
    }
    if (hwDevice)
        av_buffer_unref(&hwDevice);
    if (!ctx) {
        emit decodeError(QStringLiteral("H.264 解码器初始化失败（FFmpeg）"));
        return;
    }

    bool hwReported = false;

    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    AVFrame *swFrame = av_frame_alloc();
    int curW = 0, curH = 0;
    bool warnedFormat = false;

    for (;;) {
        QByteArray data, extra;
        {
            QMutexLocker lock(&m_mutex);
            while (m_queue.isEmpty() && !m_stop)
                m_wait.wait(&m_mutex);
            if (m_stop)
                break;
            data = m_queue.dequeue();
            if (!m_arriveQ.isEmpty())
                m_curArriveMs = m_arriveQ.dequeue();
            extra = m_extradata;
        }
        m_curDequeueMs = m_clock.isValid() ? m_clock.elapsed() : 0;

        // IDR / SPS 帧前拼上 extradata，保证随时能从任意关键帧起解
        const bool key = isKeyFrame(data);
        // 出错或积压丢过包之后，P 帧已经没有参考帧了，继续喂只会一路花屏，
        // 必须等到下一个 IDR 再重新起解。这些被跳过的帧同样是丢掉，计入丢帧统计。
        if (m_needKey.loadAcquire() && !key) {
            m_dropped.fetchAndAddRelaxed(1);
            requestKeyFrame();   // 节流后重复请求，缩短恢复窗口
            continue;
        }
        if (m_needKey.loadAcquire() && key) {
            avcodec_flush_buffers(ctx);
            m_needKey.storeRelease(0);
        }
        QByteArray au;
        if (!extra.isEmpty() && key && !data.startsWith(extra)) {
            au.reserve(extra.size() + data.size());
            au.append(extra);
            au.append(data);
        } else {
            au = data;   // 隐式共享，不复制
        }

        if (av_new_packet(pkt, au.size()) < 0)
            continue;
        memcpy(pkt->data, au.constData(), size_t(au.size()));

        const int sendRet = avcodec_send_packet(ctx, pkt);
        av_packet_unref(pkt);
        if (sendRet < 0 && sendRet != AVERROR(EAGAIN)) {
            // 坏包：要求回到关键帧重新起解，而不是带着坏参考帧继续往下解
            m_needKey.storeRelease(1);
            requestKeyFrame();
            continue;
        }

        while (!m_stop && avcodec_receive_frame(ctx, frame) == 0) {
            // D3D11VA 硬解输出在 GPU 纹理里：先下载到系统内存的 NV12 帧，再拆成 Y/U/V 三平面
            const bool isHw = (frame->format == AV_PIX_FMT_D3D11);
            AVFrame *src = frame;
            if (isHw) {
                av_frame_unref(swFrame);
                const int tr = av_hwframe_transfer_data(swFrame, frame, 0);
                if (tr < 0) {
                    if (!warnedFormat) {
                        warnedFormat = true;
                        emit decodeError(QStringLiteral("硬解帧下载失败（%1），已跳过").arg(tr));
                    }
                    av_frame_unref(frame);
                    continue;
                }
                swFrame->width = frame->width;
                swFrame->height = frame->height;
                src = swFrame;
            }
            if (!hwReported) {
                hwReported = true;
                if (isHw) {
                    emit logInfo(QStringLiteral("解码器就绪：FFmpeg libavcodec（D3D11VA 硬件解码）"));
                    qDebug().noquote() << QStringLiteral("[诊断] 解码路径：D3D11VA 硬件解码");
                } else {
                    emit logInfo(QStringLiteral("解码器就绪：FFmpeg libavcodec（%1 线程 slice 软解）")
                                     .arg(ctx->thread_count));
                    qDebug().noquote() << QStringLiteral("[诊断] 解码路径：软件解码（%1 线程）")
                                              .arg(ctx->thread_count);
                }
            }
            const int w = src->width;
            const int h = src->height;
            const AVPixelFormat fmt = static_cast<AVPixelFormat>(src->format);
            const bool isNv12 = (fmt == AV_PIX_FMT_NV12);

            // 只认 8bit yuv420p / nv12（scrcpy 的 H.264 流就是它）。其它格式不转换，
            // 直接跳过——为了一个转换去链 swscale 会把整套 ffmpeg 依赖带回来。
            if (fmt != AV_PIX_FMT_YUV420P && fmt != AV_PIX_FMT_YUVJ420P && !isNv12) {
                if (!warnedFormat) {
                    warnedFormat = true;
                    emit decodeError(QStringLiteral("不支持的像素格式 %1，已跳过").arg(int(fmt)));
                }
                av_frame_unref(src);
                if (src != frame)
                    av_frame_unref(frame);
                continue;
            }
            const uint8_t *srcY = src->data[0];
            const uint8_t *srcU = src->data[2];
            const uint8_t *srcV = src->data[2];
            const uint8_t *srcUV = src->data[1];
            const int strideY = src->linesize[0];
            const int strideU = src->linesize[2];
            const int strideV = src->linesize[2];
            const int strideUV = src->linesize[1];

            const int cw = (w + 1) / 2;
            const int ch = (h + 1) / 2;
            if (curW != w || curH != h) {
                curW = w;
                curH = h;
                emit sizeChanged(w, h);
            }

            // 从对象池取一块当前没人持有的缓冲（GUI 正在显示的那块 use_count>1，不会复用）
            std::shared_ptr<Nv12Frame> f;
            for (const auto &cand : m_pool) {
                if (cand.use_count() == 1 && cand->w == w && cand->h == h) {
                    f = cand;
                    break;
                }
            }
            if (!f) {
                f = std::make_shared<Nv12Frame>();
                f->w = w;
                f->h = h;
                f->y.resize(w * h);
                f->u.resize(cw * ch);
                f->v.resize(cw * ch);
                m_pool.push_back(f);
                if (m_pool.size() > 6)
                    m_pool.removeFirst();
            }

            uint8_t *dstY = reinterpret_cast<uint8_t *>(f->y.data());
            uint8_t *dstU = reinterpret_cast<uint8_t *>(f->u.data());
            uint8_t *dstV = reinterpret_cast<uint8_t *>(f->v.data());
            for (int r = 0; r < h; ++r)
                memcpy(dstY + size_t(r) * w, srcY + size_t(r) * strideY, size_t(w));
            if (isNv12) {
                // D3D11VA 下载出来的 NV12：UV 交错存放，拆成独立 U/V 平面供现有三纹理着色器使用
                for (int r = 0; r < ch; ++r) {
                    const uint8_t *row = srcUV + size_t(r) * strideUV;
                    uint8_t *du = dstU + size_t(r) * cw;
                    uint8_t *dv = dstV + size_t(r) * cw;
                    for (int c = 0; c < cw; ++c) {
                        du[c] = row[2 * c];
                        dv[c] = row[2 * c + 1];
                    }
                }
            } else {
                for (int r = 0; r < ch; ++r) {
                    memcpy(dstU + size_t(r) * cw, srcU + size_t(r) * strideU, size_t(cw));
                    memcpy(dstV + size_t(r) * cw, srcV + size_t(r) * strideV, size_t(cw));
                }
            }
            av_frame_unref(src);
            if (src != frame)
                av_frame_unref(frame);
            f->ptsMs = QDateTime::currentMSecsSinceEpoch();

            {
                QMutexLocker lock(&m_frameMutex);
                m_latestFrame = f;   // 只留最新帧，旧帧引用释放后回到池里复用
                m_latestArriveMs = m_curArriveMs;
            }
            f.reset();

            // 延迟诊断：停留 = 排队 + 解码；另记纯解码耗时（含峰值 / 关键帧峰值），
            // 用来区分是排队积压、普通帧算力不足，还是每秒一颗大关键帧造成的周期性尖峰
            if (m_clock.isValid()) {
                const qint64 now = m_clock.elapsed();
                const qint64 dec = now - m_curDequeueMs;
                m_staySum += now - m_curArriveMs;
                m_decodeSum += dec;
                if (dec > m_decodeMax)
                    m_decodeMax = dec;
                if (key && dec > m_keyDecMax)
                    m_keyDecMax = dec;
                if (++m_stayCount >= 120) {
                    qDebug().noquote()
                        << QStringLiteral("[诊断] 解码停留均值 %1 ms（纯解码 均值 %2 / 峰值 %3 / 关键帧峰值 %4 ms），队列峰值 %5 帧，累计丢帧 %6")
                               .arg(qint64(m_staySum / m_stayCount))
                               .arg(qint64(m_decodeSum / m_stayCount))
                               .arg(m_decodeMax)
                               .arg(m_keyDecMax)
                               .arg(m_queueMax)
                               .arg(m_dropped.loadAcquire());
                    m_staySum = 0;
                    m_decodeSum = 0;
                    m_decodeMax = 0;
                    m_keyDecMax = 0;
                    m_stayCount = 0;
                    m_queueMax = 0;
                }
            }

            if (m_framePosted.testAndSetOrdered(0, 1))
                QMetaObject::invokeMethod(this, [this]() { deliverFrame(); },
                                          Qt::QueuedConnection);
            else
                m_dropped.fetchAndAddRelaxed(1);   // 上一帧 GUI 还没取走就被这一帧覆盖
        }
        av_frame_unref(frame);
    }
    av_frame_free(&swFrame);
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    nt::trace("[run] 解码线程退出");
}