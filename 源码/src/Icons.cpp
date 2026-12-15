#include "Icons.h"

#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

#include <cmath>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace {

QPixmap draw(int size, const QColor &color, int index)
{
    const qreal s = size;
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(s / 24.0, s / 24.0);   // 统一按 24x24 画布设计
    QPen pen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    switch (index) {
    case 0: { // 投屏：屏幕 + 播放三角
        p.drawRoundedRect(QRectF(3, 4.5, 18, 13), 2.6, 2.6);
        p.drawLine(QPointF(8, 20.5), QPointF(16, 20.5));
        QPainterPath tri;
        tri.moveTo(10, 8.6);
        tri.lineTo(15, 11);
        tri.lineTo(10, 13.4);
        tri.closeSubpath();
        p.setBrush(color);
        p.drawPath(tri);
        break;
    }
    case 1: { // 应用：四宫格
        const qreal w = 7.2;
        p.drawRoundedRect(QRectF(4, 4, w, w), 1.8, 1.8);
        p.drawRoundedRect(QRectF(12.8, 4, w, w), 1.8, 1.8);
        p.drawRoundedRect(QRectF(4, 12.8, w, w), 1.8, 1.8);
        p.drawRoundedRect(QRectF(12.8, 12.8, w, w), 1.8, 1.8);
        break;
    }
    case 2: { // 文件：文件夹
        QPainterPath f;
        f.moveTo(3.5, 7.5);
        f.lineTo(9.5, 7.5);
        f.lineTo(11.2, 9.6);
        f.lineTo(20.5, 9.6);
        f.lineTo(20.5, 18.2);
        f.lineTo(3.5, 18.2);
        f.closeSubpath();
        p.drawPath(f);
        p.drawLine(QPointF(3.5, 7.5), QPointF(3.5, 18.2));
        break;
    }
    case 3: { // 截图：相机
        p.drawRoundedRect(QRectF(3, 7, 18, 12.5), 2.6, 2.6);
        QPainterPath bump;
        bump.moveTo(9, 7);
        bump.lineTo(10.4, 4.6);
        bump.lineTo(13.6, 4.6);
        bump.lineTo(15, 7);
        p.drawPath(bump);
        p.drawEllipse(QPointF(12, 13.2), 3.6, 3.6);
        break;
    }
    case 4: { // 无线：三段弧 + 点
        p.drawArc(QRectF(6.5, 10.5, 11, 11), 40 * 16, 100 * 16);
        p.drawArc(QRectF(3.6, 7.6, 16.8, 16.8), 40 * 16, 100 * 16);
        p.setBrush(color);
        p.drawEllipse(QPointF(12, 17.6), 1.5, 1.5);
        break;
    }
    case 5: { // 设置：齿轮（内外圆 + 齿）
        p.drawEllipse(QPointF(12, 12), 3.2, 3.2);
        for (int i = 0; i < 8; ++i) {
            const qreal a = i * M_PI / 4.0;
            const QPointF a1(12 + std::cos(a) * 6.0, 12 + std::sin(a) * 6.0);
            const QPointF a2(12 + std::cos(a) * 8.6, 12 + std::sin(a) * 8.6);
            p.drawLine(a1, a2);
        }
        p.drawEllipse(QPointF(12, 12), 6.0, 6.0);
        break;
    }
    case 7: { // 连接：箭头入槽
        p.drawLine(QPointF(12, 3.2), QPointF(12, 13.4));
        p.drawLine(QPointF(8.6, 10.0), QPointF(12, 13.4));
        p.drawLine(QPointF(15.4, 10.0), QPointF(12, 13.4));
        p.drawRoundedRect(QRectF(5, 16.6, 14, 4), 1.6, 1.6);
        break;
    }
    case 8: { // 控制：手机 + 触点
        p.drawRoundedRect(QRectF(7, 3.2, 10, 17.6), 2.4, 2.4);
        p.drawLine(QPointF(12, 7.4), QPointF(12, 11.2));
        p.setBrush(color);
        p.drawEllipse(QPointF(12, 14.6), 1.25, 1.25);
        break;
    }
    case 9: { // 日志：折线
        p.drawLine(QPointF(4.2, 17.2), QPointF(8.4, 10.8));
        p.drawLine(QPointF(8.4, 10.8), QPointF(12.2, 14.0));
        p.drawLine(QPointF(12.2, 14.0), QPointF(16.0, 6.6));
        p.drawLine(QPointF(16.0, 6.6), QPointF(19.8, 11.2));
        p.drawLine(QPointF(4.2, 20.2), QPointF(19.8, 20.2));
        break;
    }
    case 10: { // 沉浸：四角 + 中心方块
        p.drawLine(QPointF(4, 9), QPointF(4, 4)); p.drawLine(QPointF(4, 4), QPointF(9, 4));
        p.drawLine(QPointF(20, 9), QPointF(20, 4)); p.drawLine(QPointF(20, 4), QPointF(15, 4));
        p.drawLine(QPointF(4, 15), QPointF(4, 20)); p.drawLine(QPointF(4, 20), QPointF(9, 20));
        p.drawLine(QPointF(20, 15), QPointF(20, 20)); p.drawLine(QPointF(20, 20), QPointF(15, 20));
        p.drawRoundedRect(QRectF(9.6, 9.6, 4.8, 4.8), 1.2, 1.2);
        break;
    }
    case 11: { // 折叠：左箭头 + 竖线
        p.drawLine(QPointF(14.6, 5.2), QPointF(8.2, 12));
        p.drawLine(QPointF(8.2, 12), QPointF(14.6, 18.8));
        p.drawLine(QPointF(19.4, 5.2), QPointF(19.4, 18.8));
        break;
    }
    case 12: { // 全屏：四角
        p.drawLine(QPointF(4, 9), QPointF(4, 4)); p.drawLine(QPointF(4, 4), QPointF(9, 4));
        p.drawLine(QPointF(20, 9), QPointF(20, 4)); p.drawLine(QPointF(20, 4), QPointF(15, 4));
        p.drawLine(QPointF(4, 15), QPointF(4, 20)); p.drawLine(QPointF(4, 20), QPointF(9, 20));
        p.drawLine(QPointF(20, 15), QPointF(20, 20)); p.drawLine(QPointF(20, 20), QPointF(15, 20));
        break;
    }
    case 13: { // 声音：喇叭 + 声波
        QPainterPath sp;
        sp.moveTo(11, 5.4);
        sp.lineTo(6.2, 9.2);
        sp.lineTo(3.4, 9.2);
        sp.lineTo(3.4, 14.8);
        sp.lineTo(6.2, 14.8);
        sp.lineTo(11, 18.6);
        sp.closeSubpath();
        p.drawPath(sp);
        p.drawArc(QRectF(10.6, 8.2, 5.6, 7.6), -60 * 16, 120 * 16);
        p.drawArc(QRectF(10.6, 5.6, 9.2, 12.8), -58 * 16, 116 * 16);
        break;
    }
    case 14: { // 停止投屏：方块
        p.setBrush(color);
        p.drawRoundedRect(QRectF(5.5, 5.5, 13, 13), 2.4, 2.4);
        break;
    }
    case 15: { // 停止服务：电源
        p.drawArc(QRectF(5, 4.2, 14, 14), -60 * 16, 300 * 16);
        p.drawLine(QPointF(12, 2.8), QPointF(12, 10.6));
        break;
    }
    case 41: { // 录屏（摄像机）
        p.drawRoundedRect(QRectF(3.2, 6.6, 12.2, 10.8), 2.0, 2.0);
        QPainterPath cam;
        cam.moveTo(15.4, 10.2);
        cam.lineTo(20.8, 7.2);
        cam.lineTo(20.8, 16.8);
        cam.lineTo(15.4, 13.8);
        cam.closeSubpath();
        p.setBrush(color);
        p.drawPath(cam);
        break;
    }
    default: { // 指南：问号
        p.drawEllipse(QPointF(12, 12), 8.6, 8.6);
        QPainterPath q;
        q.moveTo(9.4, 9.8);
        q.cubicTo(9.8, 7.4, 14.6, 7.2, 14.6, 10.0);
        q.cubicTo(14.6, 12.0, 12.0, 12.0, 12.0, 14.0);
        p.drawPath(q);
        p.setBrush(color);
        p.drawEllipse(QPointF(12, 16.8), 1.05, 1.05);
        break;
    }
    }
    p.end();
    return pm;
}
} // namespace

QIcon Icons::nav(int index, const QColor &normal, const QColor &active)
{
    QIcon icon;
    icon.addPixmap(draw(18, normal, index), QIcon::Normal, QIcon::Off);
    icon.addPixmap(draw(18, active, index), QIcon::Normal, QIcon::On);
    icon.addPixmap(draw(36, normal, index), QIcon::Normal, QIcon::Off);
    icon.addPixmap(draw(36, active, index), QIcon::Normal, QIcon::On);
    return icon;
}

namespace {

QPixmap glyphPix(int size, const QColor &color, int index)
{
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(size / 24.0, size / 24.0);
    QPen pen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    switch (index) {
    case 16: { // 返回
        p.drawLine(QPointF(19.5, 12), QPointF(5.5, 12));
        p.drawLine(QPointF(5.5, 12), QPointF(11, 6.6));
        p.drawLine(QPointF(5.5, 12), QPointF(11, 17.4));
        break;
    }
    case 17: { // 主页
        p.drawLine(QPointF(3.8, 11.6), QPointF(12, 4.4));
        p.drawLine(QPointF(12, 4.4), QPointF(20.2, 11.6));
        p.drawRoundedRect(QRectF(6.4, 11.6, 11.2, 8.4), 1.6, 1.6);
        break;
    }
    case 18: { // 多任务
        p.drawRoundedRect(QRectF(8, 4.2, 12, 7.6), 1.5, 1.5);
        p.drawRoundedRect(QRectF(4, 11.6, 12, 8.2), 1.5, 1.5);
        break;
    }
    case 19: { // 菜单
        p.drawLine(QPointF(4.5, 7), QPointF(19.5, 7));
        p.drawLine(QPointF(4.5, 12), QPointF(19.5, 12));
        p.drawLine(QPointF(4.5, 17), QPointF(19.5, 17));
        break;
    }
    case 20: { // 电源
        p.drawArc(QRectF(4.4, 4.4, 15.2, 15.2), -60 * 16, 300 * 16);
        p.drawLine(QPointF(12, 3.2), QPointF(12, 10.4));
        break;
    }
    case 21: { // 音量 +
        p.drawLine(QPointF(8.6, 6.2), QPointF(8.6, 17.8));
        p.drawLine(QPointF(8.6, 6.2), QPointF(4.6, 10));
        p.drawLine(QPointF(8.6, 17.8), QPointF(4.6, 14));
        p.drawLine(QPointF(4.6, 10), QPointF(4.6, 14));
        p.drawLine(QPointF(14, 9), QPointF(19.5, 9));
        p.drawLine(QPointF(16.75, 6.2), QPointF(16.75, 11.8));
        break;
    }
    case 22: { // 音量 -
        p.drawLine(QPointF(8.6, 6.2), QPointF(8.6, 17.8));
        p.drawLine(QPointF(8.6, 6.2), QPointF(4.6, 10));
        p.drawLine(QPointF(8.6, 17.8), QPointF(4.6, 14));
        p.drawLine(QPointF(4.6, 10), QPointF(4.6, 14));
        p.drawLine(QPointF(14, 9), QPointF(19.5, 9));
        break;
    }
    case 23: { // 亮屏（太阳）
        p.drawEllipse(QPointF(12, 12), 4.2, 4.2);
        for (int i = 0; i < 8; ++i) {
            const qreal a = i * M_PI / 4.0;
            p.drawLine(QPointF(12 + std::cos(a) * 6.6, 12 + std::sin(a) * 6.6),
                       QPointF(12 + std::cos(a) * 9.0, 12 + std::sin(a) * 9.0));
        }
        break;
    }
    case 24: { // 熄屏（月亮）
        QPainterPath m;
        m.moveTo(15.6, 4.6);
        m.cubicTo(8.2, 5.6, 7.6, 18.4, 15.6, 19.4);
        m.cubicTo(10.4, 16.8, 10.4, 7.2, 15.6, 4.6);
        p.drawPath(m);
        break;
    }
    case 25: { // 旋转
        p.drawArc(QRectF(4.6, 4.6, 14.8, 14.8), 20 * 16, 280 * 16);
        p.drawLine(QPointF(17.6, 3.6), QPointF(19.6, 6.6));
        p.drawLine(QPointF(19.6, 6.6), QPointF(16.0, 7.2));
        break;
    }
    case 26: { // 通知栏
        p.drawRoundedRect(QRectF(3.6, 6.4, 16.8, 11.2), 2.2, 2.2);
        p.setBrush(color);
        p.drawRoundedRect(QRectF(6.4, 9.0, 2.6, 2.6), 0.6, 0.6);
        p.drawRoundedRect(QRectF(10.8, 9.0, 2.6, 2.6), 0.6, 0.6);
        p.drawRoundedRect(QRectF(15.2, 9.0, 2.6, 2.6), 0.6, 0.6);
        p.drawLine(QPointF(6.4, 14.4), QPointF(17.6, 14.4));
        break;
    }
    case 27: { // 收起（向下双箭头）
        p.drawLine(QPointF(6.4, 8.4), QPointF(12, 13.6));
        p.drawLine(QPointF(12, 13.6), QPointF(17.6, 8.4));
        p.drawLine(QPointF(6.4, 13.6), QPointF(12, 18.6));
        p.drawLine(QPointF(12, 18.6), QPointF(17.6, 13.6));
        break;
    }
    case 28: { // 控制栏
        p.drawLine(QPointF(4.4, 9), QPointF(19.6, 9));
        p.setBrush(color);
        p.drawEllipse(QPointF(7.4, 15), 1.6, 1.6);
        p.drawEllipse(QPointF(12, 15), 1.6, 1.6);
        p.drawEllipse(QPointF(16.6, 15), 1.6, 1.6);
        break;
    }
    case 29: { // 手机截屏
        p.drawRoundedRect(QRectF(7.4, 3.2, 9.2, 16.2), 2.2, 2.2);
        p.drawLine(QPointF(9.6, 19.4), QPointF(14.4, 19.4));
        p.setBrush(color);
        p.drawEllipse(QPointF(12, 6.4), 1.1, 1.1);
        break;
    }
    case 30: { // 电脑截屏
        p.drawRoundedRect(QRectF(3.2, 5, 17.6, 11.4), 2.0, 2.0);
        p.drawLine(QPointF(9.4, 19.6), QPointF(14.6, 19.6));
        p.drawLine(QPointF(12, 16.4), QPointF(12, 19.6));
        break;
    }
    case 41: { // 录屏（摄像机）
        p.drawRoundedRect(QRectF(3.2, 6.6, 12.2, 10.8), 2.0, 2.0);
        QPainterPath cam;
        cam.moveTo(15.4, 10.2);
        cam.lineTo(20.8, 7.2);
        cam.lineTo(20.8, 16.8);
        cam.lineTo(15.4, 13.8);
        cam.closeSubpath();
        p.setBrush(color);
        p.drawPath(cam);
        break;
    }
    case 31: { // 左旋
        p.drawArc(QRectF(4.6, 4.6, 14.8, 14.8), 60 * 16, 260 * 16);
        p.drawLine(QPointF(4.2, 3.6), QPointF(2.4, 6.8));
        p.drawLine(QPointF(2.4, 6.8), QPointF(6.0, 7.4));
        break;
    }
    case 32: { // 回正
        p.drawRoundedRect(QRectF(7, 4.6, 10, 14.8), 2.0, 2.0);
        p.drawLine(QPointF(12, 9.4), QPointF(12, 14.6));
        p.drawLine(QPointF(9.6, 12.2), QPointF(12, 14.6));
        p.drawLine(QPointF(14.4, 12.2), QPointF(12, 14.6));
        break;
    }
    case 33: { // 右旋
        p.drawArc(QRectF(4.6, 4.6, 14.8, 14.8), 180 * 16, 260 * 16);
        p.drawLine(QPointF(20.4, 3.6), QPointF(18.6, 6.8));
        p.drawLine(QPointF(18.6, 6.8), QPointF(15.0, 7.4));
        break;
    }
    case 34: { // 镜像
        p.drawLine(QPointF(12, 3.6), QPointF(12, 20.4));
        QPainterPath l;
        l.moveTo(9.4, 6.6); l.lineTo(9.4, 17.4); l.lineTo(3.6, 17.4); l.closeSubpath();
        p.drawPath(l);
        QPainterPath r;
        r.moveTo(14.6, 6.6); r.lineTo(14.6, 17.4); r.lineTo(20.4, 17.4); r.closeSubpath();
        p.drawPath(r);
        break;
    }
    case 35: { // 发送（纸飞机）
        QPainterPath pl;
        pl.moveTo(3.6, 11.4);
        pl.lineTo(20.4, 4.4);
        pl.lineTo(16.4, 19.8);
        pl.lineTo(11.6, 14.4);
        pl.closeSubpath();
        p.drawPath(pl);
        p.drawLine(QPointF(11.6, 14.4), QPointF(20.4, 4.4));
        break;
    }
    case 36: { // 复制
        p.drawRoundedRect(QRectF(4.4, 4.4, 11, 13), 1.6, 1.6);
        QPainterPath c;
        c.moveTo(9.4, 7.4); c.lineTo(19.6, 7.4); c.lineTo(19.6, 19.6); c.lineTo(9.4, 19.6);
        p.drawPath(c);
        break;
    }
    case 37: { // 粘贴（剪贴板）
        p.drawRoundedRect(QRectF(5.2, 5.6, 13.6, 15), 2.0, 2.0);
        p.drawRoundedRect(QRectF(8.6, 3.2, 6.8, 4.4), 1.4, 1.4);
        p.drawLine(QPointF(8.4, 11.4), QPointF(15.6, 11.4));
        p.drawLine(QPointF(8.4, 15.2), QPointF(13.6, 15.2));
        break;
    }
    case 38: { // 电脑 → 手机
        p.drawRoundedRect(QRectF(2.8, 4.6, 9.2, 6.4), 1.4, 1.4);
        p.drawRoundedRect(QRectF(14.6, 6.6, 6.6, 13), 1.8, 1.8);
        p.drawLine(QPointF(11.6, 9.4), QPointF(17.4, 9.4));
        p.drawLine(QPointF(17.4, 9.4), QPointF(15.2, 7.4));
        p.drawLine(QPointF(17.4, 9.4), QPointF(15.2, 11.4));
        break;
    }
    case 39: { // 手机 → 电脑
        p.drawRoundedRect(QRectF(2.8, 6.2, 6.6, 12.4), 1.8, 1.8);
        p.drawRoundedRect(QRectF(12, 9.2, 9.2, 6.4), 1.4, 1.4);
        p.drawLine(QPointF(9.6, 12.6), QPointF(14.8, 12.6));
        p.drawLine(QPointF(9.6, 12.6), QPointF(11.6, 10.6));
        p.drawLine(QPointF(9.6, 12.6), QPointF(11.6, 14.6));
        break;
    }
    case 40: { // 安装包（安卓机器人头）
        QPainterPath h;
        h.moveTo(6.0, 15.6);
        h.cubicTo(6.0, 8.8, 18.0, 8.8, 18.0, 15.6);
        h.closeSubpath();
        p.drawPath(h);
        p.drawLine(QPointF(8.6, 6.4), QPointF(7.0, 3.8));
        p.drawLine(QPointF(15.4, 6.4), QPointF(17.0, 3.8));
        p.setBrush(color);
        p.drawEllipse(QPointF(9.8, 12.0), 1.0, 1.0);
        p.drawEllipse(QPointF(14.2, 12.0), 1.0, 1.0);
        break;
    }
    default:
        p.drawEllipse(QPointF(12, 12), 8, 8);
        break;
    }
    p.end();
    return pm;
}

QPixmap filePix(int kind, const QColor &color, int size)
{
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(size / 24.0, size / 24.0);
    QPen pen(color, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    switch (kind) {
    case 0: { // 文件夹
        QPainterPath f;
        f.moveTo(3.4, 7.4); f.lineTo(9.4, 7.4); f.lineTo(11.0, 9.6);
        f.lineTo(20.6, 9.6); f.lineTo(20.6, 18.4); f.lineTo(3.4, 18.4);
        f.closeSubpath();
        p.drawPath(f);
        break;
    }
    case 1: { // 图片
        p.drawRoundedRect(QRectF(3.4, 4.6, 17.2, 14.8), 2.0, 2.0);
        p.drawLine(QPointF(3.4, 16.4), QPointF(9.0, 11.0));
        p.drawLine(QPointF(9.0, 11.0), QPointF(13.0, 15.0));
        p.drawLine(QPointF(13.0, 15.0), QPointF(15.6, 12.4));
        p.drawLine(QPointF(15.6, 12.4), QPointF(20.6, 17.0));
        p.setBrush(color);
        p.drawEllipse(QPointF(8.4, 8.6), 1.5, 1.5);
        break;
    }
    case 2: { // 视频
        p.drawRoundedRect(QRectF(3.4, 4.6, 17.2, 14.8), 2.0, 2.0);
        QPainterPath t;
        t.moveTo(10.0, 8.6); t.lineTo(16.4, 12.0); t.lineTo(10.0, 15.4);
        p.setBrush(color);
        p.drawPath(t);
        break;
    }
    case 3: { // 音频
        p.drawLine(QPointF(9.4, 17.0), QPointF(9.4, 6.4));
        p.drawLine(QPointF(9.4, 6.4), QPointF(16.0, 5.0));
        p.drawLine(QPointF(16.0, 5.0), QPointF(16.0, 15.4));
        p.setBrush(color);
        p.drawEllipse(QPointF(7.6, 17.2), 1.9, 1.9);
        p.drawEllipse(QPointF(14.2, 15.6), 1.9, 1.9);
        break;
    }
    case 4: { // 文档
        QPainterPath d;
        d.moveTo(6.0, 3.4); d.lineTo(14.2, 3.4); d.lineTo(18.4, 7.6);
        d.lineTo(18.4, 20.6); d.lineTo(6.0, 20.6); d.closeSubpath();
        p.drawPath(d);
        p.drawLine(QPointF(14.2, 3.4), QPointF(14.2, 7.6));
        p.drawLine(QPointF(14.2, 7.6), QPointF(18.4, 7.6));
        p.drawLine(QPointF(8.8, 12.0), QPointF(15.6, 12.0));
        p.drawLine(QPointF(8.8, 15.6), QPointF(15.6, 15.6));
        break;
    }
    case 5: { // 压缩包
        p.drawRoundedRect(QRectF(4.8, 4.6, 14.4, 15.2), 2.0, 2.0);
        p.drawLine(QPointF(12, 4.6), QPointF(12, 13.4));
        p.drawLine(QPointF(10.2, 7.0), QPointF(13.8, 7.0));
        p.drawLine(QPointF(10.2, 9.4), QPointF(13.8, 9.4));
        p.drawLine(QPointF(10.2, 11.8), QPointF(13.8, 11.8));
        p.drawRect(QRectF(10.4, 13.4, 3.2, 2.6));
        break;
    }
    case 6: { // 安装包
        QPainterPath h;
        h.moveTo(6.0, 15.6);
        h.cubicTo(6.0, 8.8, 18.0, 8.8, 18.0, 15.6);
        h.closeSubpath();
        p.drawPath(h);
        p.drawLine(QPointF(8.6, 6.4), QPointF(7.0, 3.8));
        p.drawLine(QPointF(15.4, 6.4), QPointF(17.0, 3.8));
        p.setBrush(color);
        p.drawEllipse(QPointF(9.8, 12.0), 1.0, 1.0);
        p.drawEllipse(QPointF(14.2, 12.0), 1.0, 1.0);
        break;
    }
    default: { // 其它：普通文件
        QPainterPath d;
        d.moveTo(6.0, 3.4); d.lineTo(14.2, 3.4); d.lineTo(18.4, 7.6);
        d.lineTo(18.4, 20.6); d.lineTo(6.0, 20.6); d.closeSubpath();
        p.drawPath(d);
        p.drawLine(QPointF(14.2, 3.4), QPointF(14.2, 7.6));
        p.drawLine(QPointF(14.2, 7.6), QPointF(18.4, 7.6));
        break;
    }
    }
    p.end();
    return pm;
}

} // namespace

QPixmap Icons::glyph(int index, const QColor &color, int size)
{
    return glyphPix(size, color, index);
}

QPixmap Icons::fileIcon(int kind, const QColor &color, int size)
{
    return filePix(kind, color, size);
}

QPixmap Icons::appTile(const QString &label, const QColor &bg, const QColor &fg, int size)
{
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawRoundedRect(QRectF(0.5, 0.5, size - 1, size - 1), size / 5.0, size / 5.0);
    QFont f = p.font();
    f.setPixelSize(int(size * 0.52));
    f.setBold(true);
    p.setFont(f);
    p.setPen(fg);
    const QString ch = label.isEmpty() ? QStringLiteral("?")
                                       : label.left(1).toUpper();
    p.drawText(QRectF(0, 0, size, size), Qt::AlignCenter, ch);
    p.end();
    return pm;
}

