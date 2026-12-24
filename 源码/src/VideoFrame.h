#pragma once

#include <QByteArray>
#include <QMetaType>
#include <memory>

// 一帧解码后的 NV12 平面数据。
// 用 shared_ptr 在解码线程、会话和渲染控件之间传递：只有解码线程往新/复用的缓冲里写一次，
// GUI 线程只读引用，不再每帧做 QByteArray 深拷贝和写时复制（detach）。
struct Nv12Frame {
    QByteArray y, u, v;
    int w = 0;
    int h = 0;
    qint64 ptsMs = 0;
};

using Nv12FramePtr = std::shared_ptr<const Nv12Frame>;

Q_DECLARE_METATYPE(Nv12FramePtr)