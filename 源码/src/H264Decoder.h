#pragma once

#include <QAtomicInt>
#include <QByteArray>
#include <QElapsedTimer>
#include <QMutex>
#include <QQueue>
#include <QThread>
#include <QWaitCondition>

// H.264 解码线程（Windows Media Foundation 硬解，零第三方依赖）。
// 输入：Annex-B 访问单元（一个完整帧，带起始码）；
// 输出：NV12 三个平面（Y / U / V 各一块），交给 GPU 做 YUV→RGB 和缩放。
// 这里刻意不做任何逐像素转换：1200×2608 全量转 RGB32 每帧要写 12MB，
// 那是纯 CPU 白烧，也正是原生版比网页版（GPU 解码 + WebGL）慢一截的原因。
// 队列刻意保持很短（丢旧帧），保证投屏延迟最低。
class H264Decoder : public QThread
{
    Q_OBJECT
public:
    explicit H264Decoder(QObject *parent = nullptr);
    ~H264Decoder() override;

    void push(const QByteArray &accessUnit);
    // SPS/PPS（scrcpy 的 config 包），解码时拼到下一个 IDR 帧前面
    void setExtraData(const QByteArray &annexB);
    // 输入帧率只影响喂给解码器的时间戳：以前固定按 30fps 递增，
    // 60fps 流会把时间轴拖成两倍长，解码器内部攒帧，表现为越看越延迟。
    void setFrameRate(int fps);
    void stop();
    void flushQueue();
    // 队列满时丢掉的帧数（整场累计，线程安全）
    int droppedFrames() const { return m_dropped.loadAcquire(); }

signals:
    // y: w×h，u/v: (w/2)×(h/2)
    void nv12Ready(const QByteArray &y, const QByteArray &u, const QByteArray &v,
                   int w, int h, qint64 ptsMs);
    void sizeChanged(int width, int height);
    void decodeError(const QString &message);
    void logInfo(const QString &message);

protected:
    void run() override;

private:
    // 帧邮箱：解码线程只保留“最新一帧”，并由 GUI 线程按需取走。
    // 若 GUI 忙着（切页、拖窗口），不会堆积成百上千张帧缓冲，
    // 内存占用恒定在 1~2 帧，也避免了事件队列膨胀导致的 bad_alloc / 未响应。
    void deliverFrame();

    QMutex m_frameMutex;
    QByteArray m_latestY, m_latestU, m_latestV;
    int m_latestW = 0;
    int m_latestH = 0;
    QAtomicInt m_framePosted{0};

    QMutex m_mutex;
    QWaitCondition m_wait;
    QQueue<QByteArray> m_queue;
    QQueue<qint64> m_arriveQ;   // 与 m_queue 平行：每个包到达时刻
    QByteArray m_extradata;
    bool m_stop = false;
    QAtomicInt m_dropped{0};
    QAtomicInt m_needKey{0};   // 需要从下一个 IDR 重新起解（丢包/坏包后）
    QAtomicInt m_frameRate{30};

    // 延迟诊断：包从到达解码器到被解出来的停留时长（毫秒）。
    // 若这个值很小而端到端延迟依然很大，说明延迟在手机端编码/发送，不在客户端。
    QElapsedTimer m_clock;
    qint64 m_curArriveMs = 0;
    qint64 m_staySum = 0;
    int m_stayCount = 0;
    int m_queueMax = 0;
    qint64 m_latestArriveMs = 0;
    qint64 m_guiWaitSum = 0;
    qint64 m_guiWaitMax = 0;
    int m_guiWaitCount = 0;
    qint64 m_sinkLagSum = 0;
    qint64 m_sinkLagMax = 0;
    int m_sinkLagCount = 0;
};