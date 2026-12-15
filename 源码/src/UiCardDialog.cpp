#include "UiCardDialog.h"

#include <QEvent>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QScreen>
#include <QToolButton>
#include <QVBoxLayout>

UiCardDialog::UiCardDialog(QWidget *parent, const QString &title)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint)
{
    setObjectName(QStringLiteral("UiCardDialog"));
    setWindowTitle(title);
    setModal(true);
    setAttribute(Qt::WA_TranslucentBackground, true);

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_card = new QFrame;
    m_card->setObjectName(QStringLiteral("DetailPopup"));   // 直接复用属性浮层的卡片样式
    m_card->setAttribute(Qt::WA_StyledBackground, true);
    outer->addWidget(m_card);

    auto *root = new QVBoxLayout(m_card);
    root->setContentsMargins(16, 12, 12, 14);
    root->setSpacing(8);

    auto *head = new QHBoxLayout;
    head->setSpacing(8);
    m_title = new QLabel(title);
    m_title->setObjectName(QStringLiteral("DtPopupTitle"));
    m_title->setTextFormat(Qt::PlainText);
    m_title->setCursor(Qt::SizeAllCursor);
    m_title->installEventFilter(this);
    head->addWidget(m_title, 1);
    auto *close = new QToolButton;
    close->setObjectName(QStringLiteral("DtPopupClose"));
    close->setText(QStringLiteral("×"));
    close->setCursor(Qt::PointingHandCursor);
    close->setToolTip(QStringLiteral("关闭"));
    connect(close, &QToolButton::clicked, this, &QDialog::reject);
    head->addWidget(close, 0, Qt::AlignTop);
    root->addLayout(head);

    auto *line = new QFrame;
    line->setObjectName(QStringLiteral("DtLine"));
    line->setFixedHeight(1);
    root->addWidget(line);

    m_content = new QVBoxLayout;
    m_content->setContentsMargins(0, 2, 4, 2);
    m_content->setSpacing(8);
    root->addLayout(m_content);

    m_btnRow = new QHBoxLayout;
    m_btnRow->setContentsMargins(0, 2, 4, 0);
    m_btnRow->setSpacing(8);
    m_btnRow->addStretch();
    root->addLayout(m_btnRow);
}

QPushButton *UiCardDialog::addButton(const QString &text, bool primary)
{
    auto *b = new QPushButton(text);
    b->setObjectName(primary ? QStringLiteral("UiBtnOk") : QStringLiteral("UiBtnGhost"));
    b->setCursor(Qt::PointingHandCursor);
    b->setAutoDefault(false);
    m_btnRow->addWidget(b);
    return b;
}

int UiCardDialog::exec()
{
    adjustSize();
    if (QWidget *host = parentWidget() ? parentWidget()->window() : nullptr) {
        const QRect wr(host->mapToGlobal(QPoint(0, 0)), host->size());
        QScreen *scr = QGuiApplication::screenAt(wr.center());
        if (!scr)
            scr = QGuiApplication::primaryScreen();
        const QRect avail = scr ? scr->availableGeometry() : wr;
        const int x = qBound(avail.left() + 8, wr.center().x() - width() / 2,
                             qMax(avail.left() + 8, avail.right() - width() - 8));
        const int y = qBound(avail.top() + 8, wr.center().y() - height() / 2,
                             qMax(avail.top() + 8, avail.bottom() - height() - 8));
        move(x, y);
    }
    return QDialog::exec();
}

bool UiCardDialog::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_title) {
        if (e->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent *>(e);
            if (me->button() == Qt::LeftButton) {
                m_drag = true;
                m_dragOffset = me->globalPosition().toPoint() - frameGeometry().topLeft();
                return true;
            }
        } else if (e->type() == QEvent::MouseMove && m_drag) {
            auto *me = static_cast<QMouseEvent *>(e);
            if (me->buttons() & Qt::LeftButton) {
                const QPoint target = me->globalPosition().toPoint() - m_dragOffset;
                move(target);
                return true;
            }
        } else if (e->type() == QEvent::MouseButtonRelease) {
            m_drag = false;
        }
    }
    return QDialog::eventFilter(o, e);
}