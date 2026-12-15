#include "DetailPopup.h"

#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPointer>
#include <QScreen>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

DetailPopup::DetailPopup(QWidget *parent)
    : QFrame(parent, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint)
{
    setObjectName(QStringLiteral("DetailPopup"));
    setAttribute(Qt::WA_StyledBackground, true);
    setAttribute(Qt::WA_DeleteOnClose, true);
    setFocusPolicy(Qt::StrongFocus);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 12, 12, 14);
    root->setSpacing(8);

    auto *head = new QHBoxLayout;
    head->setSpacing(8);
    m_title = new QLabel;
    m_title->setObjectName(QStringLiteral("DtPopupTitle"));
    m_title->setTextFormat(Qt::PlainText);
    m_title->setToolTip(QStringLiteral("按住拖动可移动窗口"));
    head->addWidget(m_title, 1);
    m_close = new QToolButton;
    m_close->setObjectName(QStringLiteral("DtPopupClose"));
    m_close->setText(QStringLiteral("×"));
    m_close->setCursor(Qt::PointingHandCursor);
    m_close->setToolTip(QStringLiteral("关闭"));
    connect(m_close, &QToolButton::clicked, this, &QWidget::close);
    head->addWidget(m_close, 0, Qt::AlignTop);
    root->addLayout(head);

    auto *line = new QFrame;
    line->setObjectName(QStringLiteral("DtLine"));
    line->setFixedHeight(1);
    root->addWidget(line);

    m_body = new QLabel;
    m_body->setObjectName(QStringLiteral("DtPopupBody"));
    m_body->setTextFormat(Qt::PlainText);
    m_body->setWordWrap(true);
    m_body->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_body->setFixedWidth(336);
    m_body->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    root->addWidget(m_body);
}

void DetailPopup::showCentered(QWidget *host, const QString &title, const QString &text)
{
    m_title->setText(title);
    m_body->setText(text);
    m_body->adjustSize();
    adjustSize();

    // 固定放在主窗口正中央：不跟鼠标走
    QRect winRect;
    if (host) {
        winRect = QRect(host->mapToGlobal(QPoint(0, 0)), host->size());
    } else {
        winRect = QRect(0, 0, 1920, 1080);
    }
    QScreen *scr = QGuiApplication::screenAt(winRect.center());
    if (!scr)
        scr = QGuiApplication::primaryScreen();
    QRect avail = scr ? scr->availableGeometry() : winRect;

    int x = winRect.center().x() - width() / 2;
    int y = winRect.center().y() - height() / 2;
    // 小窗口时别把弹窗顶出屏幕
    x = qBound(avail.left() + 8, x, qMax(avail.left() + 8, avail.right() - width() - 8));
    y = qBound(avail.top() + 8, y, qMax(avail.top() + 8, avail.bottom() - height() - 8));
    move(x, y);
    show();
    raise();
    activateWindow();
    setFocus();
}

void DetailPopup::mousePressEvent(QMouseEvent *e)
{
    // 只处理落在弹窗内部的左键按下；落在弹窗外面的照旧交给 Qt::Popup 机制自动关闭
    if (e->button() == Qt::LeftButton && rect().contains(e->position().toPoint())) {
        m_dragging = true;
        m_dragOffset = e->globalPosition().toPoint() - frameGeometry().topLeft();
        setCursor(Qt::ClosedHandCursor);
        e->accept();
        return;
    }
    QFrame::mousePressEvent(e);
}

void DetailPopup::mouseMoveEvent(QMouseEvent *e)
{
    if (m_dragging && (e->buttons() & Qt::LeftButton)) {
        const QPoint target = e->globalPosition().toPoint() - m_dragOffset;
        // 拖动时别把弹窗整个丢出屏幕（至少留一点在可见区域里）
        QScreen *scr = QGuiApplication::screenAt(target + QPoint(width() / 2, height() / 2));
        if (!scr)
            scr = QGuiApplication::primaryScreen();
        if (scr) {
            const QRect avail = scr->availableGeometry();
            const int x = qBound(avail.left() - width() + 60, target.x(), avail.right() - 60);
            const int y = qBound(avail.top(), target.y(), avail.bottom() - 40);
            move(x, y);
        } else {
            move(target);
        }
        e->accept();
        return;
    }
    QFrame::mouseMoveEvent(e);
}

void DetailPopup::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton) {
        m_dragging = false;
        unsetCursor();
        e->accept();
        return;
    }
    QFrame::mouseReleaseEvent(e);
}

void DetailPopup::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape) {
        close();
        return;
    }
    QFrame::keyPressEvent(e);
}

void showDetailPopup(QWidget *context, const QString &title, const QString &text)
{
    if (!context)
        return;
    QPointer<QWidget> host = context->window();
    // 从右键菜单里直接弹 Qt::Popup 会被菜单关闭时的抓取释放顺手关掉，推到下一拍事件循环再显示
    QTimer::singleShot(0, context, [host, title, text]() {
        if (!host)
            return;
        auto *p = new DetailPopup(host);
        p->showCentered(host, title, text);
    });
}