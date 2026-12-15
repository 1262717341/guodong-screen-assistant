#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QImage>
#include <QOpenGLBuffer>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QOpenGLWidget>
#include <QPoint>

class ScrcpySession;

// 视频渲染控件：整条渲染链交给 GPU ——
// NV12 三个平面直接上传成三张纹理，YUV→RGB、等比缩放、旋转镜像全在着色器里完成。
// CPU 只负责按行拷平面，不做任何逐像素运算（旧版是 CPU 转 RGB32 再用 QPainter 平滑缩放，
// 1200×2608 一帧光搬运就 12MB，这正是原生版比网页版迟滞的原因）。
// 同时负责把鼠标/键盘事件翻译成 Android 触摸与按键。
class MirrorView : public QOpenGLWidget, protected QOpenGLFunctions
{
    Q_OBJECT
public:
    explicit MirrorView(QWidget *parent = nullptr);
    ~MirrorView() override;

    void setSession(ScrcpySession *session);
    // y: w×h，u/v: (w/2)×(h/2)，都是紧凑排列的一字节灰度平面
    void setNv12(const QByteArray &y, const QByteArray &u, const QByteArray &v, int w, int h);
    // 设备侧真实视频尺寸。触摸坐标必须按真实分辨率反算，否则点击位置会整体偏移。
    void setVideoSize(const QSize &size);
    void clearFrame();
    void setPlaceholder(const QString &text);

    // 只改电脑上的显示，不动手机本身（和旧版「画面旋转与镜像」一致）
    void setViewRotation(int degrees);       // 0 / 90 / 180 / 270
    void setViewMirrored(bool mirrored);
    int viewRotation() const { return m_rotation; }
    bool viewMirrored() const { return m_mirrored; }

    QSize frameSize() const { return m_srcSize; }

signals:
    void firstFrameArrived();
    void debugTouch(const QString &text);
    // 画面上的键盘输入：普通字符与输入法提交的中文都走这里，由主窗口按旧版 5.0 的规则上屏
    void textInputRequested(const QString &text);

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;

    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void leaveEvent(QEvent *event) override;

private:
    QRect targetRect() const;
    QSize displaySize() const;
    QSize sourceSize() const;   // 反算触摸坐标用的设备尺寸
    QPoint toDevice(const QPointF &pos) const;
    void sendKey(QKeyEvent *event, int action);

    void uploadTextures();
    void drawQuad();
    void paintPlaceholder();
    void releaseGlResources();

    ScrcpySession *m_session = nullptr;
    QByteArray m_y, m_u, m_v;
    QSize m_srcSize;
    QSize m_videoSize;
    QString m_placeholder = QStringLiteral("尚未开始投屏");
    bool m_pressed = false;
    QPoint m_lastDevicePos;
    // 黑边拖窗口：自己搬窗口，不用 startSystemMove ——
    // 后者会进 Windows 的系统拖拽循环，在画面上点一下就再也点不动手机了
    bool m_dragPending = false;
    QPoint m_dragStartGlobal;
    QPoint m_dragStartWin;
    int m_rotation = 0;        // 只影响电脑显示，0/90/180/270
    bool m_mirrored = false;   // 左右镜像显示

    QOpenGLShaderProgram *m_prog = nullptr;
    QOpenGLBuffer m_vbo;
    QOpenGLVertexArrayObject m_vao;
    GLuint m_texY = 0;
    GLuint m_texU = 0;
    GLuint m_texV = 0;
    QSize m_texSize;
    bool m_modernGl = true;
    bool m_glReady = false;
    bool m_texDirty = true;

    // 延迟诊断：帧交给控件 → 真正画到屏幕，中间等了多久
    QElapsedTimer m_tick;
    qint64 m_pendingSince = 0;
    qint64 m_paintLatSum = 0;
    int m_paintLatCount = 0;
    qint64 m_paintLatMax = 0;
};