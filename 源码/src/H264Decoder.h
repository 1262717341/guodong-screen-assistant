#pragma once

#include "VideoFrame.h"

#include <QAtomicInt>
#include <QByteArray>
#include <QElapsedTimer>
#include <QMutex>
#include <QQueue>
#include <QThread>
#include <QWaitCondition>
#include <QVector>
#include <memory>

// H.264 解码线程（FFmpeg libavcodec）。
// 输入：Annex-B 访问单元（一个完整帧，带起始码）；
// 输出：NV12 三个平面（Y / U / V 各一块），交给 GPU 做 YUV→RGB 和缩放。
// 这里刻意不做任何逐像素转换：1200×2608 全量转 RGB32 每帧要写 12MB。
// 帧缓冲使用小对象池复用，经 shared_ptr 直接交给渲染层，避免每帧重复分配/拷贝。
class H264Decoder : public QThread
{
    Q_OBJECT
public:
    explicit H264Decoder(QObject *parent = nullptr);
    ~H264Decoder() override;

    // 零拷贝接口：调用方给出访问单元指针与长度，解码器队列自己拷一份
    void push(const char *data, int size);
    void push(const QByteArray &accessUnit);
    // SPS/PPS（scrcpy 的 config 包），解码时拼到下一个 IDR 帧前面
    void setExtraData(const QByteArray &annexB);
    void setFrameRate(int fps);
    void stop();
    void flushQueue();
    // 队列满时丢掉的帧数（整场累计，线程安全）
    int droppedFrames() const { return m_dropped.loadAcquire(); }
    // 连续积压/解码出错时由解码器主动要求服务端立刻补一颗 IDR（节流）
    void requestKeyFrame();

signals:
    // y: w×h，u/v: (w/2)×(h/2)
    void nv12Ready(const Nv12FramePtr &frame);
    void sizeChanged(int width, int height);
    void decodeError(const QString &message);
    void logInfo(const QString &message);
    void keyFrameRequested();

protected:
    void run() override;

private:
    // 帧邮箱：解码线程只保留“最新一帧”，并由 GUI 线程按需取走。
    void deliverFrame();

    QMutex m_frameMutex;
    Nv12FramePtr m_latestFrame;
    QAtomicInt m_framePosted{0};
    // 仅解码线程访问的对象池：最多保留几帧，已被 GUI 持有的不会复用
    QVector<std::shared_ptr<Nv12Frame>> m_pool;

    QMutex m_mutex;
    QWaitCondition m_wait;
    QQueue<QByteArray> m_queue;
    QQueue<qint64> m_arriveQ;   // 与 m_queue 平行：每个包到达时刻
    QByteArray m_extradata;
    bool m_stop = false;
    QAtomicInt m_dropped{0};
    QAtomicInt m_needKey{0};   // 需要从下一个 IDR 重新起解（丢包/坏包后）
    QAtomicInt m_frameRate{30};
    QAtomicInteger<qint64> m_lastKeyReqMs{0};

    // 延迟诊断：包从到达解码器到被解出来的停留时长（毫秒）。
    QElapsedTimer m_clock;
    qint64 m_curArriveMs = 0;
    qint64 m_curDequeueMs = 0;
    qint64 m_staySum = 0;
    qint64 m_decodeSum = 0;
    qint64 m_decodeMax = 0;
    qint64 m_keyDecMax = 0;
    int m_stayCount = 0;
    int m_queueMax = 0;
    qint64 m_latestArriveMs = 0;
    qint64 m_guiWaitSum = 0;
    qint64 m_guiWaitMax = 0;
    int m_guiWaitCount = 0;
};