#include "MirrorView.h"

#include <QDebug>

#include "ScrcpySession.h"

#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QPainter>
#include <QWheelEvent>
#include <QWindow>

namespace {

// scrcpy 约定的鼠标指针 id：server 端只有这个值（及其它几个常量）才会被当作
// 有效指针处理，普通小整数（如 0）会被静默丢弃，表现为点了没反应。
const quint64 kPointerMouse = quint64(-1);

// 顶点：位置直接用裁剪空间坐标（CPU 侧按目标矩形算好），纹理坐标 0..1
const char *kVertexShader =
    "attribute highp vec2 aPos;\n"
    "attribute highp vec2 aUV;\n"
    "varying highp vec2 vUV;\n"
    "void main() {\n"
    "    vUV = aUV;\n"
    "    gl_Position = vec4(aPos, 0.0, 1.0);\n"
    "}\n";

// 片段：三张单通道纹理采样 + BT.709 有限范围转 RGB。
// 系数与旧版 CPU 定点实现一一对应（298/256、459/256、55/256、136/256、541/256），
// 只是搬到 GPU 上算，顺带由采样器完成缩放插值。
const char *kFragmentShader =
    "varying highp vec2 vUV;\n"
    "uniform sampler2D uY;\n"
    "uniform sampler2D uU;\n"
    "uniform sampler2D uV;\n"
    "void main() {\n"
    "    float y = texture2D(uY, vUV).r;\n"
    "    float u = texture2D(uU, vUV).r;\n"
    "    float v = texture2D(uV, vUV).r;\n"
    "    float c  = (y - 0.0627451) * 1.1640625;\n"
    "    float du = u - 0.5019608;\n"
    "    float dv = v - 0.5019608;\n"
    "    float r = c + 1.7929688 * dv;\n"
    "    float g = c - 0.2148438 * du - 0.53125 * dv;\n"
    "    float b = c + 2.1132813 * du;\n"
    "    gl_FragColor = vec4(clamp(vec3(r, g, b), 0.0, 1.0), 1.0);\n"
    "}\n";

// Qt 按键 -> Android KeyEvent 键码
int androidKeyCode(int key)
{
    if (key >= Qt::Key_A && key <= Qt::Key_Z)
        return 29 + (key - Qt::Key_A);
    if (key >= Qt::Key_0 && key <= Qt::Key_9)
        return 7 + (key - Qt::Key_0);
    switch (key) {
    case Qt::Key_Space: return 62;
    case Qt::Key_Return:
    case Qt::Key_Enter: return 66;
    case Qt::Key_Backspace: return 67;
    case Qt::Key_Tab: return 61;
    case Qt::Key_Escape: return 4;      // BACK
    case Qt::Key_Delete: return 112;
    case Qt::Key_Insert: return 124;
    case Qt::Key_Home: return 3;
    case Qt::Key_End: return 123;
    case Qt::Key_PageUp: return 92;
    case Qt::Key_PageDown: return 93;
    case Qt::Key_Up: return 19;
    case Qt::Key_Down: return 20;
    case Qt::Key_Left: return 21;
    case Qt::Key_Right: return 22;
    case Qt::Key_Minus: return 69;
    case Qt::Key_Equal: return 70;
    case Qt::Key_Comma: return 55;
    case Qt::Key_Period: return 56;
    case Qt::Key_Slash: return 76;
    case Qt::Key_Semicolon: return 74;
    case Qt::Key_Apostrophe: return 75;
    case Qt::Key_BracketLeft: return 71;
    case Qt::Key_BracketRight: return 72;
    case Qt::Key_Backslash: return 73;
    case Qt::Key_QuoteLeft: return 68;
    case Qt::Key_F1: return 131;
    case Qt::Key_F2: return 132;
    case Qt::Key_F3: return 133;
    case Qt::Key_F4: return 134;
    case Qt::Key_F5: return 135;
    case Qt::Key_F6: return 136;
    case Qt::Key_F7: return 137;
    case Qt::Key_F8: return 138;
    case Qt::Key_F9: return 139;
    case Qt::Key_F10: return 140;
    case Qt::Key_F11: return 141;
    case Qt::Key_F12: return 142;
    default: return 0;
    }
}

int androidMeta(Qt::KeyboardModifiers mods)
{
    int meta = 0;
    if (mods & Qt::ShiftModifier) meta |= 1;         // META_SHIFT_ON
    if (mods & Qt::AltModifier) meta |= 2;           // META_ALT_ON
    if (mods & Qt::ControlModifier) meta |= 0x1000;  // META_CTRL_ON
    return meta;
}

} // namespace

MirrorView::MirrorView(QWidget *parent)
    : QOpenGLWidget(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    // 让画面控件接收电脑输入法的组合/提交事件（旧版 5.0 在画布上放了个隐藏输入槽做同一件事）
    setAttribute(Qt::WA_InputMethodEnabled, true);
    setMouseTracking(true);
    setMinimumSize(40, 40);   // 窗口可以缩得很窄，别拿这个尺寸当地板
    // 缓冲区/VAO 一律在 initializeGL 里（有上下文时）创建：
    // 之前在构造函数里 create()，真正建对象时上下文对不上，绘制阶段会直接崩。
}

MirrorView::~MirrorView()
{
    // 纹理/程序/缓冲一律由 aboutToBeDestroyed 那次回调释放：
    // 析构时上下文可能已经没了，在这里 makeCurrent 再删是典型的退出崩。
    if (m_prog) {
        makeCurrent();
        releaseGlResources();
        doneCurrent();
    }
}

void MirrorView::releaseGlResources()
{
    if (m_texY) {
        glDeleteTextures(1, &m_texY);
        m_texY = 0;
    }
    if (m_texU) {
        glDeleteTextures(1, &m_texU);
        m_texU = 0;
    }
    if (m_texV) {
        glDeleteTextures(1, &m_texV);
        m_texV = 0;
    }
    delete m_prog;
    m_prog = nullptr;
    m_vbo.destroy();
    m_vao.destroy();
    m_glReady = false;
}

void MirrorView::setSession(ScrcpySession *session)
{
    m_session = session;
}

void MirrorView::setNv12(const Nv12FramePtr &frame)
{
    if (!frame || frame->w <= 0 || frame->h <= 0 || frame->y.isEmpty())
        return;
    const bool first = m_srcSize.isEmpty();
    m_frame = frame;
    m_srcSize = QSize(frame->w, frame->h);
    m_texDirty = true;
    if (!m_tick.isValid())
        m_tick.start();
    m_pendingSince = m_tick.elapsed();   // 诊断：记下这一帧到达控件的时刻
    update();
    if (first)
        emit firstFrameArrived();
}

void MirrorView::setVideoSize(const QSize &size)
{
    if (!size.isValid() || size.isEmpty() || size == m_videoSize)
        return;
    m_videoSize = size;
    update();
}

void MirrorView::clearFrame()
{
    m_frame.reset();
    m_srcSize = QSize();
    m_texDirty = true;
    update();
}

void MirrorView::setPlaceholder(const QString &text)
{
    m_placeholder = text;
    update();
}

void MirrorView::setViewRotation(int degrees)
{
    m_rotation = ((degrees % 360) + 360) % 360;
    update();
}

void MirrorView::setViewMirrored(bool mirrored)
{
    m_mirrored = mirrored;
    update();
}

QSize MirrorView::sourceSize() const
{
    if (m_videoSize.isValid() && !m_videoSize.isEmpty())
        return m_videoSize;
    return m_srcSize;
}

QSize MirrorView::displaySize() const
{
    const QSize src = sourceSize();
    if (src.isEmpty())
        return QSize();
    return (m_rotation % 180 == 90) ? src.transposed() : src;
}

QRect MirrorView::targetRect() const
{
    if (m_srcSize.isEmpty())
        return rect();
    const QSize fs = displaySize();
    const QSize ws = size();
    const double scale = qMin(double(ws.width()) / fs.width(), double(ws.height()) / fs.height());
    const int w = qMax(1, int(fs.width() * scale));
    const int h = qMax(1, int(fs.height() * scale));
    return QRect((ws.width() - w) / 2, (ws.height() - h) / 2, w, h);
}

QPoint MirrorView::toDevice(const QPointF &pos) const
{
    const QSize src = sourceSize();
    if (src.isEmpty())
        return QPoint(0, 0);
    const QRect r = targetRect();

    // 先归一化到显示区的 [-0.5, 0.5]
    double nx = qBound(-0.5, (pos.x() - r.left()) / double(r.width()) - 0.5, 0.5);
    const double ny = qBound(-0.5, (pos.y() - r.top()) / double(r.height()) - 0.5, 0.5);
    if (m_mirrored)
        nx = -nx;                     // 镜像只是显示层左右翻，反解时取反

    // 再按旋转角倒推回视频坐标
    double u = nx;
    double v = ny;
    switch (m_rotation) {
    case 90:  u = ny;  v = -nx; break;
    case 180: u = -nx; v = -ny; break;
    case 270: u = -ny; v = nx;  break;
    default: break;
    }
    const int px = int((u + 0.5) * src.width());
    const int py = int((v + 0.5) * src.height());
    return QPoint(qBound(0, px, src.width() - 1), qBound(0, py, src.height() - 1));
}

// ---------------- OpenGL ----------------

void MirrorView::initializeGL()
{
    initializeOpenGLFunctions();

    // 命脉：VBO 与 VAO 必须在这里创建。QPainter 也会用 GL 绘制，
    // 自己不带 VAO 就会写进 QPainter 留下的 VAO 里，属性状态对不上，
    // 表现是画到一半在驱动内部访问冲突。
    m_vao.create();
    m_vbo.create();

    m_prog = new QOpenGLShaderProgram;
    const bool okV = m_prog->addShaderFromSourceCode(QOpenGLShader::Vertex, kVertexShader);
    const bool okF = okV && m_prog->addShaderFromSourceCode(QOpenGLShader::Fragment, kFragmentShader);
    // 属性位置必须在链接前绑定
    m_prog->bindAttributeLocation("aPos", 0);
    m_prog->bindAttributeLocation("aUV", 1);
    const bool okL = okF && m_prog->link();
    if (!okL) {
        qWarning("[渲染] 着色器不可用，回退到软件绘制：%s", qPrintable(m_prog->log()));
        delete m_prog;
        m_prog = nullptr;
        m_glReady = false;
        return;
    }

    glGenTextures(1, &m_texY);
    glGenTextures(1, &m_texU);
    glGenTextures(1, &m_texV);
    for (GLuint t : {m_texY, m_texU, m_texV}) {
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    m_texSize = QSize();

    // 单通道纹理：3.0 及以上用 GL_R8/GL_RED，老上下文退回 GL_LUMINANCE。
    // 两种情况下着色器取 .r 都拿得到亮度，代码只有这一处差异。
    const QSurfaceFormat fmt = context() ? context()->format() : QSurfaceFormat::defaultFormat();
    m_modernGl = fmt.majorVersion() >= 3;

    m_glReady = true;

    // 上下文销毁前释放自己持有的 GL 对象（Qt 官方推荐做法）
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, [this]() {
        makeCurrent();
        releaseGlResources();
        doneCurrent();
    }, Qt::DirectConnection);
}

void MirrorView::resizeGL(int w, int h)
{
    Q_UNUSED(w);
    Q_UNUSED(h);
}

void MirrorView::uploadTextures()
{
    if (!m_texDirty || m_srcSize.isEmpty() || !m_frame)
        return;
    const int w = m_srcSize.width();
    const int h = m_srcSize.height();
    const int cw = w / 2, ch = h / 2;
    if (cw <= 0 || ch <= 0)
        return;
    const QByteArray &y = m_frame->y;
    const QByteArray &u = m_frame->u;
    const QByteArray &v = m_frame->v;
    if (size_t(y.size()) < size_t(w) * size_t(h)
        || size_t(u.size()) < size_t(cw) * size_t(ch)
        || size_t(v.size()) < size_t(cw) * size_t(ch))
        return;

    const GLint ifmt = m_modernGl ? GL_R8 : GL_LUMINANCE;
    const GLenum efmt = m_modernGl ? GL_RED : GL_LUMINANCE;

    // 单字节行宽：必须按 1 对齐，否则会读到行尾填充（花屏/错位）
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);

    if (m_texSize != QSize(w, h)) {
        glBindTexture(GL_TEXTURE_2D, m_texY);
        glTexImage2D(GL_TEXTURE_2D, 0, ifmt, w, h, 0, efmt, GL_UNSIGNED_BYTE, nullptr);
        glBindTexture(GL_TEXTURE_2D, m_texU);
        glTexImage2D(GL_TEXTURE_2D, 0, ifmt, cw, ch, 0, efmt, GL_UNSIGNED_BYTE, nullptr);
        glBindTexture(GL_TEXTURE_2D, m_texV);
        glTexImage2D(GL_TEXTURE_2D, 0, ifmt, cw, ch, 0, efmt, GL_UNSIGNED_BYTE, nullptr);
        m_texSize = QSize(w, h);
    }

    glBindTexture(GL_TEXTURE_2D, m_texY);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, efmt, GL_UNSIGNED_BYTE, y.constData());
    glBindTexture(GL_TEXTURE_2D, m_texU);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, cw, ch, efmt, GL_UNSIGNED_BYTE, u.constData());
    glBindTexture(GL_TEXTURE_2D, m_texV);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, cw, ch, efmt, GL_UNSIGNED_BYTE, v.constData());

    m_texDirty = false;
}

void MirrorView::drawQuad()
{
    const QRect r = targetRect();
    if (r.isEmpty() || r.width() <= 0 || r.height() <= 0)
        return;

    const float W = float(qMax(1, width()));
    const float H = float(qMax(1, height()));

    // 屏幕归一化角点（镜像先做水平翻转）
    float s0 = 0.0f, s1 = 1.0f;
    if (m_mirrored) {
        s0 = 1.0f;
        s1 = 0.0f;
    }

    auto uvOf = [this](float s, float t) -> QPointF {
        switch (m_rotation) {
        case 90:  return QPointF(t, 1.0f - s);
        case 180: return QPointF(1.0f - s, 1.0f - t);
        case 270: return QPointF(1.0f - t, s);
        default:  return QPointF(s, t);
        }
    };
    auto clipX = [&](float s) { return 2.0f * (float(r.left()) + s * float(r.width())) / W - 1.0f; };
    auto clipY = [&](float t) { return 1.0f - 2.0f * (float(r.top()) + t * float(r.height())) / H; };

    const QPointF uv00 = uvOf(s0, 0.0f), uv10 = uvOf(s1, 0.0f);
    const QPointF uv11 = uvOf(s1, 1.0f), uv01 = uvOf(s0, 1.0f);

    // 几何位置固定按 0/1 映射，只有纹理坐标按 s0/s1 翻转——之前两边一起翻等于没翻
    const float x0 = clipX(0.0f), x1 = clipX(1.0f);
    const float y0 = clipY(0.0f), y1 = clipY(1.0f);

    const float v[6][4] = {
        {x0, y0, float(uv00.x()), float(uv00.y())},
        {x1, y0, float(uv10.x()), float(uv10.y())},
        {x1, y1, float(uv11.x()), float(uv11.y())},
        {x0, y0, float(uv00.x()), float(uv00.y())},
        {x1, y1, float(uv11.x()), float(uv11.y())},
        {x0, y1, float(uv01.x()), float(uv01.y())},
    };

    QOpenGLVertexArrayObject::Binder vaoBinder(&m_vao);
    m_prog->bind();
    m_vbo.bind();
    m_vbo.allocate(v, sizeof(v));
    m_prog->enableAttributeArray(0);
    m_prog->enableAttributeArray(1);
    m_prog->setAttributeBuffer(0, GL_FLOAT, 0, 2, 4 * sizeof(float));
    m_prog->setAttributeBuffer(1, GL_FLOAT, 2 * sizeof(float), 2, 4 * sizeof(float));

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_texY);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_texU);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, m_texV);
    m_prog->setUniformValue("uY", 0);
    m_prog->setUniformValue("uU", 1);
    m_prog->setUniformValue("uV", 2);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glActiveTexture(GL_TEXTURE0);

    m_vbo.release();
    m_prog->release();
}

void MirrorView::paintPlaceholder()
{
    QPainter p(this);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.setPen(QColor(120, 128, 140));
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() + 1.5);
    p.setFont(f);
    p.drawText(rect(), Qt::AlignCenter, m_placeholder);
}

void MirrorView::paintGL()
{
    glClearColor(0.039f, 0.047f, 0.063f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (m_srcSize.isEmpty() || !m_frame) {
        paintPlaceholder();
        return;
    }
    if (!m_glReady) {
        // 驱动连着色器都不给：至少把占位文字画出来，别给一块纯黑
        paintPlaceholder();
        return;
    }
    uploadTextures();
    drawQuad();

    // 诊断：从「帧交给控件」到「真正画完」的等待时间
    if (m_pendingSince > 0 && m_tick.isValid()) {
        const qint64 lat = m_tick.elapsed() - m_pendingSince;
        m_pendingSince = 0;
        m_paintLatSum += lat;
        if (lat > m_paintLatMax)
            m_paintLatMax = lat;
        if (++m_paintLatCount >= 60) {
            qDebug().noquote() << QStringLiteral("[诊断] 帧到屏等待 均值 %1 ms，峰值 %2 ms")
                                      .arg(qint64(m_paintLatSum / m_paintLatCount))
                                      .arg(m_paintLatMax);
            m_paintLatSum = 0;
            m_paintLatCount = 0;
            m_paintLatMax = 0;
        }
    }
}

// ---------------- 输入 ----------------

void MirrorView::mousePressEvent(QMouseEvent *event)
{
    setFocus();
    m_dragPending = false;
    // 画面两侧/上下的黑边本来就点不到手机，干脆当窗口拖拽区：按住就能搬整个窗口。
    // 还没出画面时整块都算空白，一样可以拖。
    const bool noFrame = (!m_session || m_srcSize.isEmpty());
    if (event->button() == Qt::LeftButton
        && (noFrame || !targetRect().adjusted(-1, -1, 1, 1).contains(event->position().toPoint()))) {
        // 记下起点，真的拖动起来再搬窗口；只点一下不算拖，也不会把鼠标卡进系统拖拽循环
        m_dragPending = true;
        m_dragStartGlobal = event->globalPosition().toPoint();
        m_dragStartWin = window()->pos();
        return;
    }
    if (!m_session || m_srcSize.isEmpty()) {
        emit debugTouch(QStringLiteral("画面点击被忽略：%1")
                            .arg(!m_session ? QStringLiteral("会话未就绪")
                                            : QStringLiteral("还没有画面")));
        return;
    }
    if (event->button() == Qt::LeftButton) {
        const QPoint d = toDevice(event->position());
        m_pressed = true;
        m_lastDevicePos = d;
        emit debugTouch(QStringLiteral("画面点击 (窗口 %1,%2) → 设备 %3,%4，视频 %5×%6")
                            .arg(int(event->position().x())).arg(int(event->position().y()))
                            .arg(d.x()).arg(d.y())
                            .arg(sourceSize().width()).arg(sourceSize().height()));
        m_session->sendTouch(0 /*DOWN*/, kPointerMouse, d.x(), d.y(), 1.0f, 1);
    } else if (event->button() == Qt::RightButton) {
        m_session->sendKey(0, 4);   // BACK down
        m_session->sendKey(1, 4);   // BACK up
    }
}

void MirrorView::mouseMoveEvent(QMouseEvent *event)
{
    // 拖窗口模式：按住左键在黑边上移动，超过 3px 才真正搬窗口
    if (m_dragPending) {
        if (!(event->buttons() & Qt::LeftButton)) {
            m_dragPending = false;
            return;
        }
        const QPoint delta = event->globalPosition().toPoint() - m_dragStartGlobal;
        if (delta.manhattanLength() > 3 && window())
            window()->move(m_dragStartWin + delta);
        return;
    }
    if (!m_session || !m_pressed || m_srcSize.isEmpty())
        return;
    const QPoint d = toDevice(event->position());
    if (d != m_lastDevicePos) {
        m_lastDevicePos = d;
        m_session->sendTouch(2 /*MOVE*/, kPointerMouse, d.x(), d.y(), 1.0f, 1);
    }
}

void MirrorView::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_dragPending) {
        m_dragPending = false;
        return;
    }
    if (!m_session || !m_pressed)
        return;
    if (event->button() == Qt::LeftButton) {
        const QPoint d = toDevice(event->position());
        m_pressed = false;
        m_session->sendTouch(1 /*UP*/, kPointerMouse, d.x(), d.y(), 0.0f, 0);
    }
}

void MirrorView::leaveEvent(QEvent *)
{
    m_dragPending = false;
    if (m_session && m_pressed) {
        m_pressed = false;
        m_session->sendTouch(3 /*CANCEL*/, kPointerMouse, m_lastDevicePos.x(), m_lastDevicePos.y(), 0.0f, 0);
    }
}

void MirrorView::wheelEvent(QWheelEvent *event)
{
    if (!m_session || m_srcSize.isEmpty())
        return;
    const QPoint d = toDevice(event->position());
    // 标准鼠标一格 angleDelta=120 → 1.0；高精度滚轮/触摸板按比例给小数，服务端会还原成
    // [-1,1] 的滚动量。水平滚轮同样转发。滚轮向下 steps<0，与手指向上滑动方向相反，
    // 保持原符号约定：滚轮上滚 steps>0 发正 vScroll。
    double dx = 0.0, dy = 0.0;
    if (!event->angleDelta().isNull()) {
        dx = event->angleDelta().x() / 120.0;
        dy = event->angleDelta().y() / 120.0;
    } else if (!event->pixelDelta().isNull()) {
        dx = event->pixelDelta().x() / 120.0;
        dy = event->pixelDelta().y() / 120.0;
    }
    if (qAbs(dy) < 0.001 && qAbs(dx) < 0.001)
        return;
    m_session->sendScroll(d.x(), d.y(), float(dx), float(dy));
    event->accept();
}

void MirrorView::sendKey(QKeyEvent *event, int action)
{
    if (!m_session)
        return;
    const int code = androidKeyCode(event->key());
    if (!code)
        return;
    m_session->sendKey(action, code, androidMeta(event->modifiers()), event->isAutoRepeat() ? 1 : 0);
}

void MirrorView::keyPressEvent(QKeyEvent *event)
{
    if (!m_session || m_srcSize.isEmpty()) {
        QWidget::keyPressEvent(event);
        return;
    }

    const bool ctrl = event->modifiers() & Qt::ControlModifier;
    const bool alt = event->modifiers() & Qt::AltModifier;
    if (ctrl || alt) {                 // 组合键按硬件键码注入
        sendKey(event, 0);
        return;
    }

    const QString text = event->text();
    if (!text.isEmpty() && text.at(0).isPrint()) {
        // 普通字符（含中文）交给主窗口：ASCII 走 scrcpy 文本注入，含中文/emoji 走输入法插件广播。
        // 直接 TYPE_INJECT_TEXT 送中文，scrcpy server 的 KeyCharacterMap 映射不出来，手机上没有反应。
        emit textInputRequested(text);
        return;
    }

    const int code = androidKeyCode(event->key());
    if (code)
        sendKey(event, 0);
}

// 电脑输入法组合结束提交的文字（中文、emoji 等）也从这里上屏
void MirrorView::inputMethodEvent(QInputMethodEvent *event)
{
    if (!m_session || m_srcSize.isEmpty()) {
        QOpenGLWidget::inputMethodEvent(event);
        return;
    }
    const QString commit = event->commitString();
    if (!commit.isEmpty())
        emit textInputRequested(commit);
    event->accept();
}

QVariant MirrorView::inputMethodQuery(Qt::InputMethodQuery query) const
{
    if (query == Qt::ImEnabled)
        return true;
    return QOpenGLWidget::inputMethodQuery(query);
}

void MirrorView::keyReleaseEvent(QKeyEvent *event)
{
    if (!m_session || m_srcSize.isEmpty()) {
        QWidget::keyReleaseEvent(event);
        return;
    }
    const bool ctrl = event->modifiers() & Qt::ControlModifier;
    const bool alt = event->modifiers() & Qt::AltModifier;
    if (ctrl || alt) {
        sendKey(event, 1);
        return;
    }
    const QString text = event->text();
    if (!text.isEmpty() && text.at(0).isPrint())
        return;                        // 文本注入没有按下/抬起，不重复发送
    const int code = androidKeyCode(event->key());
    if (code)
        sendKey(event, 1);
}