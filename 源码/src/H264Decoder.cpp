#include "H264Decoder.h"

#include "Trace.h"

#include <QDateTime>
#include <QDebug>
#include <QMutexLocker>

extern "C" {
#include <libavcodec/avcodec.h>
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
    QByteArray y, u, v;
    int w = 0, h = 0;
    qint64 arriveMs = 0;
    {
        QMutexLocker lock(&m_frameMutex);
        y = m_latestY;
        u = m_latestU;
        v = m_latestV;
        w = m_latestW;
        h = m_latestH;
        arriveMs = m_latestArriveMs;
        m_latestY.clear();
        m_latestU.clear();
        m_latestV.clear();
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

    if (w > 0 && h > 0 && !y.isEmpty())
        emit nv12Ready(y, u, v, w, h, QDateTime::currentMSecsSinceEpoch());
}

void H264Decoder::push(const QByteArray &accessUnit)
{
    if (accessUnit.isEmpty())
        return;
    QMutexLocker lock(&m_mutex);
    // H.264 帧间有依赖：压缩包不能随便丢，丢一个 P 帧后面全花。
    // 积压时不再「整批清空」让画面干等下一颗 IDR（i-frame-interval=1 时最长约 1 秒）：
    // 先找队列里最后一个关键帧，只丢掉它之前的旧帧，下一帧直接从这颗关键帧起解；
    // 队列里完全没有关键帧（或积压大到离谱）才清空并等待下一个 IDR。
    if (m_queue.size() > 12) {
        int keepFrom = -1;
        for (int i = m_queue.size() - 1; i >= 0; --i) {
            if (isKeyFrame(m_queue.at(i))) {
                keepFrom = i;
                break;
            }
        }
        if (keepFrom > 0 && m_queue.size() <= 24) {
            for (int i = 0; i < keepFrom; ++i) {
                m_queue.dequeue();
                if (!m_arriveQ.isEmpty())
                    m_arriveQ.dequeue();
            }
            m_dropped.fetchAndAddRelaxed(keepFrom);
            // run() 见到 needKey 会先 flush 解码器，再从队首这颗关键帧重新起解
            m_needKey.storeRelease(1);
        } else if (keepFrom != 0 || m_queue.size() > 24) {
            m_dropped.fetchAndAddRelaxed(m_queue.size());
            m_queue.clear();
            m_arriveQ.clear();
            m_needKey.storeRelease(1);
        }
    }
    m_queue.enqueue(accessUnit);
    if (m_queue.size() > m_queueMax)
        m_queueMax = m_queue.size();
    m_arriveQ.enqueue(m_clock.isValid() ? m_clock.elapsed() : 0);
    m_wait.wakeOne();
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
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    if (!ctx) {
        emit decodeError(QStringLiteral("H.264 解码器上下文创建失败"));
        return;
    }

    // 低延迟三件套：
    // 1) LOW_DELAY 让解码器不做预读/重排；
    // 2) 只开 slice 级并行（同一帧内多个切片分到多核），不会像帧级并行那样引入整帧延迟；
    // 3) 不开 FAST——它会跳过码流一致性检查，把损坏的帧当正常帧吐出来，表现为花屏。
    ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
    ctx->thread_type = FF_THREAD_SLICE;
    ctx->thread_count = qBound(2, QThread::idealThreadCount() / 2, 6);

    if (!spsPps.isEmpty()) {
        ctx->extradata = static_cast<uint8_t *>(
            av_mallocz(size_t(spsPps.size()) + AV_INPUT_BUFFER_PADDING_SIZE));
        if (ctx->extradata) {
            memcpy(ctx->extradata, spsPps.constData(), size_t(spsPps.size()));
            ctx->extradata_size = spsPps.size();
        }
    }

    if (avcodec_open2(ctx, codec, nullptr) < 0) {
        emit decodeError(QStringLiteral("H.264 解码器初始化失败（FFmpeg avcodec_open2）"));
        avcodec_free_context(&ctx);
        return;
    }

    emit logInfo(QStringLiteral("解码器就绪：FFmpeg libavcodec（%1 线程 slice 并行）")
                     .arg(ctx->thread_count));

    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    QByteArray planeY, planeU, planeV;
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

        // IDR / SPS 帧前拼上 extradata，保证随时能从任意关键帧起解
        const bool key = isKeyFrame(data);
        // 出错或积压丢过包之后，P 帧已经没有参考帧了，继续喂只会一路花屏，
        // 必须等到下一个 IDR 再重新起解。这些被跳过的帧同样是丢掉，计入丢帧统计。
        if (m_needKey.loadAcquire() && !key) {
            m_dropped.fetchAndAddRelaxed(1);
            continue;
        }
        if (m_needKey.loadAcquire() && key) {
            avcodec_flush_buffers(ctx);
            m_needKey.storeRelease(0);
        }
        QByteArray au = data;
        if (!extra.isEmpty() && key && !data.startsWith(extra))
            au = extra + data;

        if (av_new_packet(pkt, au.size()) < 0)
            continue;
        memcpy(pkt->data, au.constData(), size_t(au.size()));

        const int sendRet = avcodec_send_packet(ctx, pkt);
        av_packet_unref(pkt);
        if (sendRet < 0 && sendRet != AVERROR(EAGAIN)) {
            // 坏包：要求回到关键帧重新起解，而不是带着坏参考帧继续往下解
            m_needKey.storeRelease(1);
            continue;
        }

        while (!m_stop && avcodec_receive_frame(ctx, frame) == 0) {
            const int w = frame->width;
            const int h = frame->height;

            // 只认 8bit yuv420p（scrcpy 的 H.264 流就是它）。其它格式不转换，
            // 直接跳过——为了一个转换去链 swscale 会把整套 ffmpeg 依赖带回来。
            if (frame->format != AV_PIX_FMT_YUV420P && frame->format != AV_PIX_FMT_YUVJ420P) {
                if (!warnedFormat) {
                    warnedFormat = true;
                    emit decodeError(QStringLiteral("不支持的像素格式 %1，已跳过")
                                         .arg(int(frame->format)));
                }
                av_frame_unref(frame);
                continue;
            }
            const uint8_t *srcY = frame->data[0];
            const uint8_t *srcU = frame->data[1];
            const uint8_t *srcV = frame->data[2];
            const int strideY = frame->linesize[0];
            const int strideU = frame->linesize[1];
            const int strideV = frame->linesize[2];

            const int cw = (w + 1) / 2;
            const int ch = (h + 1) / 2;
            if (curW != w || curH != h) {
                curW = w;
                curH = h;
                planeY.resize(w * h);
                planeU.resize(cw * ch);
                planeV.resize(cw * ch);
                emit sizeChanged(w, h);
            }
            for (int r = 0; r < h; ++r)
                memcpy(planeY.data() + size_t(r) * w, srcY + size_t(r) * strideY, size_t(w));
            for (int r = 0; r < ch; ++r) {
                memcpy(planeU.data() + size_t(r) * cw, srcU + size_t(r) * strideU, size_t(cw));
                memcpy(planeV.data() + size_t(r) * cw, srcV + size_t(r) * strideV, size_t(cw));
            }
            av_frame_unref(frame);

            // 延迟诊断：这一帧从进入解码队列到被解出来花了多久
            if (m_clock.isValid()) {
                m_staySum += m_clock.elapsed() - m_curArriveMs;
                if (++m_stayCount >= 120) {
                    qDebug().noquote()
                        << QStringLiteral("[诊断] 解码停留均值 %1 ms，队列峰值 %2 帧")
                               .arg(qint64(m_staySum / m_stayCount))
                               .arg(m_queueMax);
                    m_staySum = 0;
                    m_stayCount = 0;
                    m_queueMax = 0;
                }
            }

            {
                QMutexLocker lock(&m_frameMutex);
                m_latestY = planeY;      // 只留最新帧，旧帧直接被覆盖
                m_latestU = planeU;
                m_latestV = planeV;
                m_latestW = w;
                m_latestH = h;
                m_latestArriveMs = m_curArriveMs;
            }
            if (m_framePosted.testAndSetOrdered(0, 1))
                QMetaObject::invokeMethod(this, [this]() { deliverFrame(); },
                                          Qt::QueuedConnection);
            else
                m_dropped.fetchAndAddRelaxed(1);   // 上一帧 GUI 还没取走就被这一帧覆盖
        }
        av_frame_unref(frame);
    }
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    nt::trace("[run] 解码线程退出");
}