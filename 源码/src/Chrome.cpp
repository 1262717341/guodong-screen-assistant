#include "Chrome.h"
#include <QIcon>

#include "Icons.h"
#include "MirrorView.h"
#include "Theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QGridLayout>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadialGradient>
#include <QResizeEvent>
#include <QScrollArea>
#include <QStyle>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

// 旧版 .switch：胶囊底 + 圆钮。Qt 里用自绘 + 隐藏的 QCheckBox 承载状态。
class SwitchRow : public QWidget
{
public:
    SwitchRow(const QString &text, bool checked, QWidget *parent)
        : QWidget(parent)
    {
        m_box = new QCheckBox(this);
        m_box->setChecked(checked);
        m_box->hide();
        connect(m_box, &QCheckBox::toggled, this, [this]() { update(); });
        m_text = text;
        setCursor(Qt::PointingHandCursor);
        setMinimumHeight(24);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    }

    QCheckBox *box() const { return m_box; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const int pillW = 30, pillH = 17;
        const QRectF pill(1, (height() - pillH) / 2.0, pillW, pillH);
        const QColor accent = Theme::accent();
        p.setPen(Qt::NoPen);
        p.setBrush(m_box->isChecked() ? accent : QColor(255, 255, 255, 33));
        p.drawRoundedRect(pill, pillH / 2.0, pillH / 2.0);

        QColor knob = m_box->isChecked() ? QColor(255, 255, 255) : QColor(255, 255, 255, 235);
        p.setBrush(knob);
        const qreal d = 13;
        const qreal x = m_box->isChecked() ? pill.right() - d - 2 : pill.left() + 2;
        p.drawEllipse(QRectF(x, pill.top() + (pillH - d) / 2.0, d, d));

        p.setPen(QColor(Theme::muted().red(), Theme::muted().green(), Theme::muted().blue(), 230));
        QFont f = font();
        f.setPixelSize(12);
        p.setFont(f);
        const QRect textRect(pillW + 10, 0, width() - pillW - 12, height());
        p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, m_text);
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        m_box->setChecked(!m_box->isChecked());
        QWidget::mousePressEvent(e);
    }

private:
    QCheckBox *m_box = nullptr;
    QString m_text;
};

} // namespace

// =====================================================================
// 通用小控件
// =====================================================================
namespace Ui {

QWidget *kicker(const QString &text, const QString &note, bool first)
{
    auto *row = new QWidget;
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(2, first ? 0 : 6, 0, 2);
    h->setSpacing(6);
    auto *l = new QLabel(text);
    l->setObjectName("Kicker");
    h->addWidget(l);
    h->addStretch();
    if (!note.isEmpty()) {
        auto *n = new QLabel(note);
        n->setObjectName("KickerNote");
        h->addWidget(n);
    }
    return row;
}

QFrame *card()
{
    auto *c = new QFrame;
    c->setObjectName("Panel2");
    return c;
}

QWidget *stepRow(int number, const QString &text)
{
    auto *row = new QWidget;
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(8);
    auto *n = new QLabel(QString::number(number));
    n->setObjectName("StepNo");
    n->setFixedSize(18, 18);
    n->setAlignment(Qt::AlignCenter);
    h->addWidget(n);
    auto *l = new QLabel(text);
    l->setObjectName("StepText");
    l->setWordWrap(true);
    h->addWidget(l, 1);
    return row;
}

QWidget *switchRow(const QString &text, const QString &tip, bool checked, QCheckBox **out)
{
    auto *row = new SwitchRow(text, checked, nullptr);
    if (!tip.isEmpty())
        row->setToolTip(tip);
    if (out)
        *out = static_cast<SwitchRow *>(row)->box();
    return row;
}

QToolButton *miniButton(const QString &text, const QString &tip)
{
    auto *b = new QToolButton;
    b->setObjectName("Mini");
    b->setText(text);
    b->setCursor(Qt::PointingHandCursor);
    b->setAutoRaise(true);
    if (!tip.isEmpty())
        b->setToolTip(tip);
    return b;
}

QToolButton *segButton(const QString &text)
{
    auto *b = new QToolButton;
    b->setObjectName("Seg");
    b->setText(text);
    b->setCheckable(true);
    b->setCursor(Qt::PointingHandCursor);
    b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return b;
}

QLabel *fieldLabel(const QString &text)
{
    auto *l = new QLabel(text);
    l->setObjectName("FieldLabel");
    return l;
}

} // namespace Ui

// =====================================================================
// RailButton
// =====================================================================
RailButton::RailButton(int iconIndex, const QString &text, QWidget *parent)
    : QWidget(parent)
    , m_icon(iconIndex)
    , m_text(text)
{
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMinimumHeight(43);
}

void RailButton::setChecked(bool on)
{
    if (m_checked == on)
        return;
    m_checked = on;
    update();
}

void RailButton::setLabel(const QString &text)
{
    m_text = text;
    update();
}

void RailButton::setSubLabel(const QString &text)
{
    if (m_sub == text)
        return;
    m_sub = text;
    update();
}

void RailButton::setAccentLook(bool on)
{
    m_accent = on;
    update();
}

void RailButton::setDangerLook(bool on)
{
    m_danger = on;
    update();
}

void RailButton::setDim(bool dim)
{
    m_dim = dim;
    setCursor(dim ? Qt::ArrowCursor : Qt::PointingHandCursor);
    update();
}

void RailButton::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QColor accent = Theme::accent();
    QColor fg = m_dim ? QColor(Theme::muted().red(), Theme::muted().green(), Theme::muted().blue(), 110)
                      : Theme::muted();
    QColor bg = Qt::transparent;
    QColor border = Qt::transparent;

    if (m_danger) {
        if (m_hover && !m_dim) {
            bg = QColor(238, 107, 110, 22);
            fg = QColor("#ee6b6e");
        }
    }
    if (m_accent || m_checked) {
        fg = accent;
        bg = QColor(accent.red(), accent.green(), accent.blue(), 20);
        border = QColor(accent.red(), accent.green(), accent.blue(), 56);
    }
    if (m_hover && !m_dim) {
        if (bg.alpha() == 0)
            bg = QColor(255, 255, 255, 16);
        if (!m_accent && !m_checked && !m_danger)
            fg = Theme::ink();
    }
    if (m_pressed)
        bg = QColor(255, 255, 255, 26);

    QRectF r = rect().adjusted(0, 0, -1, -1);
    p.setPen(border.alpha() ? QPen(border, 1) : QPen(Qt::NoPen));
    p.setBrush(bg);
    p.drawRoundedRect(r, 8, 8);

    // 图标
    const bool hasSub = !m_iconOnly && !m_sub.isEmpty();
    const int iconSize = m_iconOnly ? qBound(16, qMin(width() - 12, height() - 8), 22)
                                    : (hasSub ? 18 : (m_compact ? 18 : 22));
    const int iconTop = m_iconOnly ? (height() - iconSize) / 2 : (hasSub ? 3 : (m_compact ? 4 : 6));
    const QPixmap pm = Icons::nav(m_icon, fg, accent).pixmap(iconSize, iconSize);
    p.drawPixmap((width() - iconSize) / 2, iconTop, pm);

    if (m_iconOnly)
        return;

    // 小字
    QFont f = font();
    f.setPixelSize(hasSub ? 10 : (m_compact ? 10 : 11));
    p.setFont(f);
    p.setPen(fg);
    const int textTop = iconTop + iconSize + (hasSub ? 2 : (m_compact ? 1 : 3));
    QRect textRect(0, textTop, width(), hasSub ? 12 : height() - textTop);
    p.drawText(textRect, Qt::AlignHCenter | Qt::AlignTop | Qt::TextSingleLine, m_text);

    if (hasSub) {
        QFont sf = font();
        sf.setPixelSize(9);
        sf.setBold(true);
        p.setFont(sf);
        p.setPen(accent);
        QRect subRect(0, textTop + 11, width(), height() - textTop - 11);
        p.drawText(subRect, Qt::AlignHCenter | Qt::AlignTop | Qt::TextSingleLine, m_sub);
    }
}

void RailButton::setCompact(bool on)
{
    if (m_compact == on)
        return;
    m_compact = on;
    updateGeometry();
    update();
}

void RailButton::setIconOnly(bool on)
{
    if (m_iconOnly == on)
        return;
    m_iconOnly = on;
    setToolTip(on ? m_text : QString());
    update();
}

void RailButton::setRowHeight(int h)
{
    if (m_rowH == h)
        return;
    m_rowH = h;
    if (h > 0) {
        setMinimumHeight(h);
        setMaximumHeight(h);
    } else {
        // 0 = 交还给布局按正常尺寸排
        setMinimumHeight(43);
        setMaximumHeight(QWIDGETSIZE_MAX);
    }
    updateGeometry();
    update();
}

void RailButton::enterEvent(QEnterEvent *e)
{
    m_hover = true;
    update();
    QWidget::enterEvent(e);
}

void RailButton::leaveEvent(QEvent *e)
{
    m_hover = false;
    update();
    QWidget::leaveEvent(e);
}

void RailButton::mousePressEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton && !m_dim) {
        m_pressed = true;
        update();
    }
    QWidget::mousePressEvent(e);
}

void RailButton::mouseReleaseEvent(QMouseEvent *e)
{
    const bool was = m_pressed;
    m_pressed = false;
    update();
    if (was && e->button() == Qt::LeftButton && rect().contains(e->pos()) && !m_dim)
        emit clicked();
    QWidget::mouseReleaseEvent(e);
}

// =====================================================================
// RailBar
// =====================================================================
RailBar::RailBar(const QString &version, QWidget *parent)
    : QFrame(parent)
{
    setObjectName("Rail");
    setFixedWidth(64);

    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(6, 10, 6, 10);
    v->setSpacing(3);

    // 品牌
    auto *brand = new QWidget;
    auto *bl = new QVBoxLayout(brand);
    bl->setContentsMargins(0, 0, 0, 4);
    bl->setSpacing(2);
    auto *logo = new QLabel;
    logo->setAlignment(Qt::AlignCenter);
    logo->setPixmap(QIcon(QStringLiteral(":/icons/app.ico")).pixmap(30, 30));
    bl->addWidget(logo);
    auto *ver = new QLabel(QStringLiteral("v%1").arg(version));
    ver->setObjectName("RailVer");
    ver->setAlignment(Qt::AlignCenter);
    bl->addWidget(ver);
    m_verLabel = ver;
    v->addWidget(brand);

    // 状态
    auto *stateRow = new QWidget;
    m_stateRow = stateRow;
    auto *sh = new QHBoxLayout(stateRow);
    sh->setContentsMargins(0, 2, 0, 3);
    sh->setSpacing(4);
    m_stateDot = new QLabel;
    m_stateDot->setFixedSize(5, 5);
    m_stateDot->setObjectName("RailDot");
    sh->addStretch();
    sh->addWidget(m_stateDot);
    m_stateText = new QLabel(QStringLiteral("未连接"));
    m_stateText->setObjectName("RailStateText");
    sh->addWidget(m_stateText);
    sh->addStretch();
    v->addWidget(stateRow);

    auto addRule = [v]() {
        auto *rule = new QFrame;
        rule->setObjectName("RailRule");
        rule->setFixedSize(28, 1);
        auto *wrap = new QWidget;
        auto *wl = new QHBoxLayout(wrap);
        wl->setContentsMargins(0, 2, 0, 2);
        wl->addStretch();
        wl->addWidget(rule);
        wl->addStretch();
        v->addWidget(wrap);
    };
    addRule();

    auto addButton = [this, v](int icon, const QString &text) {
        auto *b = new RailButton(icon, text);
        v->addWidget(b);
        m_allButtons << b;
        return b;
    };

    // 五个抽屉
    struct Entry { const char *id; const char *label; int icon; };
    const Entry drawers[] = {
        {"connect", "连接", 7},
        {"control", "控制", 8},
        {"apps", "应用", 1},
        {"files", "文件", 2},
        {"status", "日志", 9},
    };
    for (const Entry &e : drawers) {
        auto *b = addButton(e.icon, QString::fromUtf8(e.label));
        m_drawerButtons << b;
        const QString id = QString::fromLatin1(e.id);
        connect(b, &RailButton::clicked, this, [this, id]() { emit drawerRequested(id); });
    }

    addRule();

    auto *mute = addButton(13, QStringLiteral("声音"));
    auto *shot = addButton(3, QStringLiteral("截屏"));
    auto *record = addButton(41, QStringLiteral("录屏"));
    auto *focus = addButton(10, QStringLiteral("沉浸"));
    auto *collapse = addButton(11, QStringLiteral("收起"));
    auto *full = addButton(12, QStringLiteral("全屏"));

    m_actionButtons.insert(QStringLiteral("mute"), mute);
    m_actionButtons.insert(QStringLiteral("shot"), shot);
    m_actionButtons.insert(QStringLiteral("record"), record);
    m_actionButtons.insert(QStringLiteral("focus"), focus);
    m_actionButtons.insert(QStringLiteral("collapse"), collapse);
    m_actionButtons.insert(QStringLiteral("fullscreen"), full);
    const QStringList acts = {"mute", "shot", "record", "focus", "collapse", "fullscreen"};
    for (const QString &id : acts) {
        auto *b = m_actionButtons.value(id);
        connect(b, &RailButton::clicked, this, [this, id]() { emit action(id); });
    }

    v->addStretch();
    addRule();

    auto *guide = addButton(6, QStringLiteral("指南"));
    connect(guide, &RailButton::clicked, this, [this]() { emit action("guide"); });

    auto *settings = addButton(5, QStringLiteral("页面设置"));
    connect(settings, &RailButton::clicked, this, [this]() { emit action("settings"); });
    m_drawerButtons << settings;

    m_stopBtn = addButton(14, QStringLiteral("停止投屏"));
    m_stopBtn->setDangerLook(true);
    m_stopBtn->setDim(true);
    connect(m_stopBtn, &RailButton::clicked, this, [this]() { emit action("stop"); });

    auto *stopServer = addButton(15, QStringLiteral("退出程序"));
    stopServer->setDangerLook(true);
    connect(stopServer, &RailButton::clicked, this, [this]() { emit action("stopserver"); });

    setState(QStringLiteral("未连接"), 0);
}

void RailBar::setState(const QString &text, int kind)
{
    m_stateText->setText(text);
    const char *textName = (kind == 1) ? "RailStateUsb" : (kind == 2 ? "RailStateWifi" : "RailStateText");
    const char *dotName = (kind == 1) ? "RailDotUsb" : (kind == 2 ? "RailDotWifi" : "RailDot");
    m_stateText->setObjectName(textName);
    m_stateText->style()->unpolish(m_stateText);
    m_stateText->style()->polish(m_stateText);
    m_stateDot->setObjectName(dotName);
    m_stateDot->style()->unpolish(m_stateDot);
    m_stateDot->style()->polish(m_stateDot);
}

void RailBar::setStopEnabled(bool on)
{
    if (m_stopBtn)
        m_stopBtn->setDim(!on);
}

void RailBar::setActiveDrawer(const QString &id)
{
    for (auto *b : m_drawerButtons)
        b->setChecked(false);
    if (id.isEmpty())
        return;
    int idx = -1;
    const QStringList ids = {"connect", "control", "apps", "files", "status", "appearance"};
    idx = ids.indexOf(id);
    if (idx >= 0 && idx < m_drawerButtons.size())
        m_drawerButtons.at(idx)->setChecked(true);
}

void RailBar::setImmersiveChecked(bool on)
{
    if (auto *b = m_actionButtons.value("focus"))
        b->setChecked(on);
}

void RailBar::setCollapseChecked(bool on)
{
    if (auto *b = m_actionButtons.value("collapse"))
        b->setChecked(on);
}

void RailBar::setFullscreenChecked(bool on)
{
    if (auto *b = m_actionButtons.value("fullscreen"))
        b->setChecked(on);
}

void RailBar::setActionLabel(const QString &id, const QString &label, bool accent)
{
    if (auto *b = m_actionButtons.value(id)) {
        b->setLabel(label);
        b->setAccentLook(accent);
    }
}

void RailBar::setActionSubLabel(const QString &id, const QString &text)
{
    if (auto *b = m_actionButtons.value(id))
        b->setSubLabel(text);
}

void RailBar::resizeEvent(QResizeEvent *event)
{
    QFrame::resizeEvent(event);
    // 窗口被压矮时（最小 900×560）按钮排不下会互相压字：先压扁，再退到纯图标
    const int n = qMax(1, int(m_allButtons.size()));
    // 版本号 26 + 状态行 18 + 两条分割线 10 + 上下留白 20
    int chrome = 74;
    if (m_narrow)
        chrome -= 44;   // 纯图标档不显示版本号与状态行
    int rowH = (height() - chrome) / n - 2;
    rowH = qBound(22, rowH, 50);

    applyNarrow(rowH < 34);
    if (m_narrow) {
        // 纯图标：把省下来的品牌高度让给按钮
        rowH = qBound(22, (height() - 30) / n - 1, 34);
        for (auto *b : m_allButtons)
            b->setRowHeight(rowH);
        applyCompact(false);
        if (auto *lay = qobject_cast<QVBoxLayout *>(layout()))
            lay->setSpacing(0);
        return;
    }
    for (auto *b : m_allButtons)
        b->setRowHeight(0);   // 回到正常自重
    applyCompact(rowH < 44);
    if (auto *lay = qobject_cast<QVBoxLayout *>(layout()))
        lay->setSpacing(m_compact ? 1 : 3);
}

void RailBar::applyNarrow(bool on)
{
    if (m_narrow == on)
        return;
    m_narrow = on;
    if (m_verLabel)
        m_verLabel->setVisible(!on);
    if (m_stateRow)
        m_stateRow->setVisible(!on);
    for (auto *b : m_allButtons)
        b->setIconOnly(on);
    updateGeometry();
}

void RailBar::applyCompact(bool on)
{
    if (m_compact == on)
        return;
    m_compact = on;
    for (auto *b : m_allButtons)
        b->setCompact(on);
    if (auto *lay = qobject_cast<QVBoxLayout *>(layout()))
        lay->setSpacing(on ? 1 : 3);
}

void RailBar::refreshIcons()
{
    update();
    for (auto *b : m_allButtons)
        b->update();
}

void RailBar::setCollapseMirror(bool)
{
    update();
}

// =====================================================================
// DrawerCard
// =====================================================================
DrawerCard::DrawerCard(const QString &index, const QString &title, QWidget *parent)
    : QFrame(parent)
{
    setObjectName("Drawer");
    m_root = new QVBoxLayout(this);
    m_root->setContentsMargins(0, 0, 0, 0);
    m_root->setSpacing(0);

    auto *head = new QWidget;
    head->setObjectName("DrawerHead");
    head->setFixedHeight(52);
    auto *hh = new QHBoxLayout(head);
    hh->setContentsMargins(14, 0, 14, 0);
    hh->setSpacing(10);
    m_headLay = hh;

    auto *badge = new QLabel(index);
    badge->setObjectName("DrawerIndex");
    badge->setFixedSize(25, 25);
    badge->setAlignment(Qt::AlignCenter);
    hh->addWidget(badge);

    auto *t = new QLabel(title);
    t->setObjectName("DrawerTitle");
    hh->addWidget(t);
    hh->addStretch();

    m_tools = new QHBoxLayout;
    m_tools->setSpacing(6);
    hh->addLayout(m_tools);

    m_root->addWidget(head);
    m_topSlot = new QWidget;
    m_topSlot->setVisible(false);
    m_root->addWidget(m_topSlot);

    m_body = new QWidget;
    m_bodyLay = new QVBoxLayout(m_body);
    m_bodyLay->setContentsMargins(14, 6, 14, 2);
    m_bodyLay->setSpacing(8);
    m_root->addWidget(m_body, 1);
}

QHBoxLayout *DrawerCard::tools() { return m_tools; }

QVBoxLayout *DrawerCard::body() { return m_bodyLay; }

QScrollArea *DrawerCard::scrollBody()
{
    auto *sc = new QScrollArea;
    sc->setObjectName("DrawerScroll");
    sc->setWidgetResizable(true);
    sc->setFrameShape(QFrame::NoFrame);
    sc->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_bodyLay->addWidget(sc, 1);
    return sc;
}

void DrawerCard::setTopBar(QWidget *bar)
{
    auto *lay = new QVBoxLayout(m_topSlot);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    lay->addWidget(bar);
    m_topSlot->setVisible(true);
}

void DrawerCard::setBottomBar(QWidget *bar)
{
    bar->setParent(this);
    m_root->addWidget(bar);
}

void DrawerCard::setHeadRightInset(int px)
{
    if (!m_headLay || px == m_headInset)
        return;
    m_headInset = px;
    m_headLay->setContentsMargins(14, 0, 14 + qMax(0, px), 0);
}

// =====================================================================
// HudDock
// =====================================================================
HudDock::HudDock(QWidget *parent)
    : QFrame(parent)
{
    setObjectName("HudDock");
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(12, 7, 12, 7);
    v->setSpacing(2);

    auto *row = new QWidget;
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(6);
    m_live = new QLabel(QStringLiteral("待机"));
    m_live->setObjectName("HudLive");
    h->addWidget(m_live);
    m_info = new QLabel;
    m_info->setObjectName("HudInfo");
    h->addWidget(m_info, 1);
    v->addWidget(row);

    // 没有底板了，给文字压一层阴影：压在浅色手机画面上也能看清
    for (QLabel *l : {m_live, m_info}) {
        auto *sh = new QGraphicsDropShadowEffect(l);
        sh->setBlurRadius(7);
        sh->setOffset(0, 1);
        sh->setColor(QColor(0, 0, 0, 210));
        l->setGraphicsEffect(sh);
    }
}

void HudDock::setInfo(const QString &live, const QString &fps, const QString &res,
                      const QString &serial, const QString &sound, const QString &view)
{
    setLive(live, live == QStringLiteral("投屏中"));
    const QStringList parts = {fps, res, serial, sound, view};
    QStringList shown;
    for (const QString &p : parts) {
        if (!p.isEmpty())
            shown << p;
    }
    const QString info = shown.join(QStringLiteral(" · "));
    if (m_info->text() != info)
        m_info->setText(info);
}

void HudDock::setLive(const QString &text, bool on)
{
    const QString wantName = on ? QStringLiteral("HudLiveOn") : QStringLiteral("HudLive");
    if (m_live->text() != text)
        m_live->setText(text);
    // 样式没变就不 unpolish/polish：之前每 900 ms 无条件重算一次整棵样式表，白耗 GUI 线程
    if (m_live->objectName() != wantName) {
        m_live->setObjectName(wantName);
        m_live->style()->unpolish(m_live);
        m_live->style()->polish(m_live);
    }
}

// =====================================================================
// StageArea
// =====================================================================
StageArea::StageArea(QWidget *parent)
    : QWidget(parent)
{
    setObjectName("Stage");

    m_view = new MirrorView(this);
    m_view->hide();

    // 待机占位
    m_placeholder = new QWidget(this);
    auto *pl = new QVBoxLayout(m_placeholder);
    pl->setAlignment(Qt::AlignCenter);
    pl->setContentsMargins(24, 24, 24, 24);
    pl->setSpacing(0);

    auto *frame = new QFrame;
    frame->setObjectName("PhFrame");
    frame->setFixedSize(62, 108);
    auto *phRow = new QHBoxLayout;
    phRow->addStretch();
    phRow->addWidget(frame);
    phRow->addStretch();
    pl->addLayout(phRow);
    pl->addSpacing(22);

    m_phKicker = new QLabel(QStringLiteral("待机"));
    m_phKicker->setObjectName("PhKicker");
    m_phKicker->setAlignment(Qt::AlignCenter);
    pl->addWidget(m_phKicker);
    pl->addSpacing(8);

    m_phTitle = new QLabel(QStringLiteral("等待画面"));
    m_phTitle->setObjectName("PhTitle");
    m_phTitle->setAlignment(Qt::AlignCenter);
    pl->addWidget(m_phTitle);
    pl->addSpacing(8);

    m_phSub = new QLabel(QStringLiteral("手机画面将按整块屏幕自动适配"));
    m_phSub->setObjectName("PhSub");
    m_phSub->setAlignment(Qt::AlignCenter);
    m_phSub->setWordWrap(true);
    m_phSub->setFixedWidth(430);
    // wordWrap + maximumWidth 的标签在纵向布局里量不出正确高度，会飘到画面左侧去，
    // 所以给它一个固定宽度再套一层水平居中
    auto *subRow = new QHBoxLayout;
    subRow->addStretch();
    subRow->addWidget(m_phSub);
    subRow->addStretch();
    pl->addLayout(subRow);
    pl->addSpacing(20);

    auto *start = new QPushButton(QStringLiteral("▶   开始 USB 投屏"));
    start->setObjectName("PrimaryLg");
    start->setCursor(Qt::PointingHandCursor);
    start->setMinimumHeight(39);
    start->setMinimumWidth(196);
    connect(start, &QPushButton::clicked, this, [this]() {
        // 断线态下这颗按钮是「重新连接」，不再重复发起新的投屏
        if (m_offlineMode)
            emit reconnectRequested();
        else
            emit startRequested();
    });
    m_phStart = start;
    auto *srow = new QHBoxLayout;
    srow->addStretch();
    srow->addWidget(start);
    srow->addStretch();
    pl->addLayout(srow);
    pl->addSpacing(12);

    auto *hint = new QLabel(QStringLiteral("USB 数据线 · 或在「连接」面板切换无线投屏"));
    hint->setObjectName("PhHint");
    hint->setAlignment(Qt::AlignCenter);
    m_phHint = hint;
    pl->addWidget(hint);
}

void StageArea::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QColor bg = Theme::bg();
    p.fillRect(rect(), bg);

    // 细网格 + 中心辉光（旧版 .ambient-grid / .ambient-glow）
    p.setPen(QPen(QColor(255, 255, 255, 5), 1));
    for (int x = 0; x < width(); x += 44)
        p.drawLine(x, 0, x, height());
    for (int y = 0; y < height(); y += 44)
        p.drawLine(0, y, width(), y);

    const QColor accent = Theme::accent();
    QRadialGradient g(QPointF(width() / 2.0, height() * 0.45), qMax(width(), height()) * 0.5);
    QColor glow = accent;
    glow.setAlpha(9);
    g.setColorAt(0, glow);
    g.setColorAt(1, Qt::transparent);
    p.fillRect(rect(), g);
}

void StageArea::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    if (m_view)
        m_view->setGeometry(rect());
    if (m_placeholder) {
        m_placeholder->setGeometry(rect());
        // 占位页是手动 setGeometry 的：窗口尺寸变了以后里头的纵向布局不会自己重排，
        // 副标题这类 wordWrap 标签会卡在旧位置（之前就飘到画面左侧孤零零一行）
        if (auto *l = m_placeholder->layout())
            l->activate();
    }
}

void StageArea::setIdle(bool idle)
{
    m_view->setVisible(!idle);
    m_placeholder->setVisible(idle);
    if (idle) {
        m_placeholder->raise();
        if (auto *l = m_placeholder->layout())
            l->activate();
    } else
        m_view->lower();
}

void StageArea::setConnecting(bool on)
{
    m_connecting = on;
    refreshPlaceholder();
}

void StageArea::setOffline(bool on)
{
    // 断线不再单独浮一个遮罩卡片压在「等待画面」上，而是把待机页本身换成断线态
    m_offlineMode = on;
    if (on) {
        m_view->setVisible(false);
        m_placeholder->setVisible(true);
        m_placeholder->raise();
        if (auto *l = m_placeholder->layout())
            l->activate();
    }
    refreshPlaceholder();
}

void StageArea::setOfflineText(const QString &text)
{
    m_offlineText = text;
    if (m_offlineMode)
        refreshPlaceholder();
}

void StageArea::setStartMode(bool wireless)
{
    // 左侧面板已经选了无线，占位上的按钮还写「开始 USB 投屏」就自相矛盾
    m_wireless = wireless;
    refreshPlaceholder();
}

void StageArea::refreshPlaceholder()
{
    if (!m_phTitle)
        return;

    if (m_offlineMode) {
        m_phKicker->setText(QStringLiteral("已断开"));
        m_phTitle->setText(QStringLiteral("连接已断开"));
        m_phSub->setText(m_offlineText.isEmpty() ? QStringLiteral("可重新连接设备")
                                                 : m_offlineText);
        m_phStart->setText(QStringLiteral("↻   重新连接"));
        m_phHint->setText(QStringLiteral("检查数据线 / Wi-Fi 后点上方按钮，或到「连接」面板重新发起"));
    } else if (m_connecting) {
        m_phKicker->setText(QStringLiteral("连接中"));
        m_phTitle->setText(QStringLiteral("正在连接手机…"));
        m_phSub->setText(QStringLiteral("正在建立视频与控制通道"));
        m_phStart->setText(m_wireless ? QStringLiteral("▶   开始无线投屏")
                                      : QStringLiteral("▶   开始 USB 投屏"));
        m_phHint->setText(m_wireless ? QStringLiteral("Wi-Fi 无线 · 手机与电脑需在同一网络")
                                     : QStringLiteral("USB 数据线 · 或在「连接」面板切换无线投屏"));
    } else {
        m_phKicker->setText(QStringLiteral("待机"));
        m_phTitle->setText(QStringLiteral("等待画面"));
        m_phSub->setText(QStringLiteral("手机画面将按整块屏幕自动适配"));
        m_phStart->setText(m_wireless ? QStringLiteral("▶   开始无线投屏")
                                      : QStringLiteral("▶   开始 USB 投屏"));
        m_phHint->setText(m_wireless ? QStringLiteral("Wi-Fi 无线 · 手机与电脑需在同一网络")
                                     : QStringLiteral("USB 数据线 · 或在「连接」面板切换无线投屏"));
    }

    m_phKicker->setProperty("err", m_offlineMode);
    m_phKicker->style()->unpolish(m_phKicker);
    m_phKicker->style()->polish(m_phKicker);
    m_phSub->updateGeometry();
    if (m_placeholder && m_placeholder->layout())
        m_placeholder->layout()->activate();
}

// =====================================================================
// ToastHost
// =====================================================================
ToastHost::ToastHost(QWidget *parent)
    : QWidget(parent)
{
    setObjectName("ToastHost");
    // 这个容器占了窗口右侧一条从顶到底的整竖条，只是用来挂通知的。
    // 以前它对鼠标可见，结果压在手机画面上的那半边怎么点都没反应（点击被它吞了）。
    // 通知不需要点击，整块对鼠标透明，点在通知上也能操作手机。
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_lay = new QVBoxLayout(this);
    m_lay->setContentsMargins(0, 0, 0, 0);
    m_lay->setSpacing(6);
    m_lay->setAlignment(Qt::AlignTop);
}

void ToastHost::showToast(const QString &title, const QString &desc, bool error)
{
    auto *item = new QFrame;
    item->setObjectName(error ? "ToastErr" : "Toast");
    auto *v = new QVBoxLayout(item);
    v->setContentsMargins(10, 8, 10, 8);
    v->setSpacing(3);
    auto *t = new QLabel(title);
    t->setObjectName("ToastTitle");
    t->setWordWrap(true);
    v->addWidget(t);
    if (!desc.isEmpty()) {
        auto *d = new QLabel(desc);
        d->setObjectName("ToastDesc");
        d->setWordWrap(true);
        v->addWidget(d);
    }
    m_lay->addWidget(item);
    m_items << item;
    while (m_items.size() > 4) {
        auto *old = m_items.takeFirst();
        m_lay->removeWidget(old);
        old->deleteLater();
    }
    QTimer::singleShot(4200, item, [this, item]() {
        m_items.removeAll(item);
        m_lay->removeWidget(item);
        item->deleteLater();
    });
}

void ToastHost::relayout()
{
    if (!parentWidget())
        return;
}

// =====================================================================
// GuideDialog
// =====================================================================
GuideDialog::GuideDialog(QWidget *parent)
    : QFrame(parent)
{
    setObjectName("GuideMask");
    setAttribute(Qt::WA_StyledBackground, true);

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(24, 24, 24, 24);
    outer->setAlignment(Qt::AlignCenter);

    auto *modal = new QFrame;
    modal->setObjectName("GuideModal");
    modal->setMaximumWidth(650);
    auto *mv = new QVBoxLayout(modal);
    mv->setContentsMargins(0, 0, 0, 0);
    mv->setSpacing(0);

    auto *head = new QWidget;
    auto *hh = new QHBoxLayout(head);
    hh->setContentsMargins(16, 12, 16, 12);
    hh->setSpacing(10);
    auto *badge = new QLabel(QStringLiteral("?"));
    badge->setObjectName("DrawerIndex");
    badge->setFixedSize(25, 25);
    badge->setAlignment(Qt::AlignCenter);
    hh->addWidget(badge);
    auto *title = new QLabel(QStringLiteral("使用指南"));
    title->setObjectName("DrawerTitle");
    hh->addWidget(title);
    hh->addStretch();
    auto *close = new QToolButton;
    close->setObjectName("Mini");
    close->setText(QStringLiteral("关闭"));
    close->setCursor(Qt::PointingHandCursor);
    connect(close, &QToolButton::clicked, this, [this]() { hide(); });
    hh->addWidget(close);
    mv->addWidget(head);

    auto *browser = new QTextBrowser;
    browser->setObjectName("GuideBody");
    browser->setOpenExternalLinks(true);
    browser->setHtml(QStringLiteral(
        "<html><body>"
        "<h3>一、快速开始</h3><ol>"
        "<li>手机打开「开发者选项 → USB 调试」，用数据线连接电脑。</li>"
        "<li>点左侧「连接 → 开始 USB 投屏」，手机上点「允许」授权；出画面后即可触控。</li>"
        "<li>无线投屏：手机与电脑连同一个 Wi‑Fi，先插 USB 点「开启无线调试」，拔线后填「IP:端口」点「连接」；也可点「自动搜索」。</li>"
        "<li>连接成功后可切到「全屏」或「沉浸」，把画面放到最大。</li>"
        "<li>结束时点「停止投屏」；想连程序一起关掉，点「退出程序」。</li></ol>"
        "<h3>二、连接方式与排查</h3><ul>"
        "<li><b>USB 投屏</b>：最稳、延迟最低。可在「已授权设备」下拉里选具体设备；点「刷新」重新读列表，点「添加」授权新设备。</li>"
        "<li><b>无线投屏</b>：地址格式为 <code>192.168.1.100:5555</code>。「自动搜索」会扫描同一网段的 5555 端口；「断开」只断当前无线会话。</li>"
        "<li><b>开启无线调试</b>：首次必须先用 USB 连一次，工具会自动切到无线模式；成功后可以拔线。</li>"
        "<li><b>提示设备被占用</b>：先关掉其它 adb 窗口、手机助手、其它投屏工具，再点刷新；本工具开始 USB 投屏时会自动让出 adb server。</li>"
        "<li><b>断线</b>：舞台出现「连接已断开」时点「重新连接」。</li></ul>"
        "<h3>三、画面参数与投屏设置</h3><ul>"
        "<li><b>分辨率</b>：1280 适合大多数手机；越高越清晰也越吃带宽，原始分辨率负载最高。</li>"
        "<li><b>帧率</b>：60 最均衡；120 需要手机和高刷屏支持；30 / 15 适合弱网省带宽。</li>"
        "<li><b>码率</b>：8 Mbps 默认；画面糊可升到 16 / 32，卡顿则降到 4 / 2。</li>"
        "<li><b>视频源</b>：屏幕镜像 / 前摄像头 / 后摄像头，切换后重新连接生效。</li>"
        "<li><b>投屏时手机静音</b>：原生版不转发音频（电脑不出声），这个开关只把手机调成静音，取消即恢复有声。</li>"
        "<li><b>保持唤醒</b>：投屏期间把手机「自动锁屏时间」临时改成最大值；正常停止投屏或断开时会恢复原值。</li>"
        "<li><b>启动时关闭屏幕</b>：连接成功后立刻让手机熄屏，画面仍可投；<b>关闭投屏时熄屏</b>：停止时顺手锁屏。</li>"
        "<li><b>显示触摸点</b>：在手机上显示触控落点，方便演示和录屏。</li>"
        "<li>以上选项都会自动保存，下次打开沿用。</li></ul>"
        "<h3>四、画面操作与快捷键</h3><ul>"
        "<li>画面支持单击、长按、拖动、双指缩放；鼠标滚轮会作为手机上的滚动事件发送。</li>"
        "<li>点画面后可直接用电脑键盘打字，字母、数字、退格、回车都会同步到手机。</li>"
        "<li><kbd>Alt+P</kbd> 全屏 / 退出全屏；<kbd>Alt+O</kbd> 手机静音开关；<kbd>Alt+M</kbd> 镜像翻转；"
        "<kbd>Alt+I</kbd> 沉浸；<kbd>Alt+U</kbd> 收起面板；<kbd>Alt+X</kbd> 停止投屏；<kbd>Esc</kbd> 一次退出沉浸和全屏。</li>"
        "<li><b>自定义快捷键</b>：打开「页面设置 → 快捷键」，点一下要改的按键块，直接按下新组合即可。</li>"
        "<li><b>剪贴板</b>：<kbd>Ctrl+V</kbd> 把电脑剪贴板打到手机；<kbd>Ctrl+Shift+V</kbd> 让手机剪贴板回到电脑。</li></ul>"
        "<h3>五、控制抽屉：导航与系统键</h3><ul>"
        "<li><b>导航</b>：返回、主页、多任务、菜单。</li>"
        "<li><b>系统</b>：电源、音量加、音量减、亮屏、熄屏、旋转、通知栏、收起、控制栏、手机截屏、电脑截屏。</li>"
        "<li><b>画面旋转</b>：左旋、回正、右旋，只影响电脑里的显示方向，不改手机系统方向。</li>"
        "<li><b>镜像</b>：把画面像照镜子一样左右翻转，按钮高亮表示已开启。</li></ul>"
        "<h3>六、文本输入与中文</h3><ul>"
        "<li>「文本输入」框输入即自动上屏；退格、回车会同步到手机。</li>"
        "<li><b>发送</b>：把当前文本整段提交；<b>复制</b>：把文本复制到电脑剪贴板；<b>粘贴</b>：把电脑剪贴板写进输入框。</li>"
        "<li><b>中文输入插件</b>：约 18KB 的 ADB 输入法，直接把中文 commit 到手机输入框。</li>"
        "<li><b>剪贴板同步</b>：「电脑 → 手机」把电脑剪贴板贴到手机；「手机 → 电脑」把手机剪贴板复制到电脑。</li></ul>"
        "<h3>七、应用管理</h3><ul>"
        "<li>打开「应用」会自动读取手机应用列表；点「刷新」重新读取。</li>"
        "<li><b>筛选</b>：全部显示 / 第三方应用 / 系统应用；搜索框同时匹配中文名和包名。</li>"
        "<li><b>图标</b>：常用应用自带中文名；点页头「抓取图标」会从手机 APK 里取真实启动图标并缓存。"
        "资源被混淆的应用（国内很多）无法可靠识别，这类会保留首字母色块，不会硬塞一张错图。</li>"
        "<li><b>单个应用</b>：点「启动」打开；点「停止」强制结束。第三方应用可卸载，系统应用不提供卸载。</li>"
        "<li><b>安装 APK</b>：从电脑选包推送后调用 <b>pm install</b>，完成后刷新列表。</li>"
        "<li><b>多选与批处理</b>：顶部常驻「已选 N 项 / 全选 / 强行停止 / 停用 / 启用 / 清除数据… / 卸载… / 完成」。</li></ul>"
        "<h3>八、文件管理</h3><ul>"
        "<li><b>路径</b>：可直接输入 /sdcard 下的绝对路径回车打开；「↑」上一级；快捷入口有内部存储、下载、图片、相机、音乐、影片。</li>"
        "<li><b>新建 / 刷新 / 上传</b>：在当前目录新建文件夹、刷新列表、从电脑选文件上传。</li>"
        "<li>点文件夹进入下一级；点文件选中并弹出名称、类型、大小、修改时间、完整路径。</li>"
        "<li><b>复制 / 粘贴</b>：把选中项放进文件剪贴板，切到目标目录点「粘贴」；同名文件按覆盖处理（<code>cp -r</code>）。</li>"
        "<li><b>删除</b>：文件和文件夹可混合多选，二次确认后删除。</li></ul>"
        "<h3>九、状态与日志</h3><ul>"
        "<li><b>实时指标</b>：帧率、分辨率、丢帧、帧数、视频编码、码率，六项都是当前真实读数。</li>"
        "<li><b>实时日志</b>：连接、参数、触控、应用、文件、截屏、异常都会逐条记录；点「清空」清除当前日志。</li>"
        "<li>侧栏底部读数条显示帧率、分辨率、序列号、手机静音状态和当前视图。</li></ul>"
        "<h3>十、页面设置</h3><ul>"
        "<li><b>皮肤预设</b>：暖钨、薄荷、钴蓝、石墨，一键切换强调色和背景。</li>"
        "<li><b>自定义</b>：可单独改强调色、背景色，修改即时生效。</li>"
        "<li><b>侧栏位置</b>：左侧 / 右侧，工具轨和抽屉一起移动。</li>"
        "<li><b>快捷键</b>：全屏、手机静音、沉浸、镜像、收起面板、停止六项都可自选组合。</li></ul>"
        "<h3>十一、停止、重连与清理</h3><ul>"
        "<li><b>停止投屏</b>：结束投屏、恢复手机息屏时间，并把手机原输入法换回来，界面保留可重新连接。</li>"
        "<li><b>退出程序</b>：结束投屏后直接关闭程序（关窗前同样会恢复输入法）。</li></ul>"
        "<h3>十二、常见问题</h3><ul>"
        "<li><b>画面黑屏 / 无画面</b>：确认手机已解锁、USB 调试已授权。</li>"
        "<li><b>中文打不进去</b>：点「安装中文输入插件」，或改用「文本输入」框整段发送。</li>"
        "<li><b>系统应用没有卸载按钮</b>：系统应用默认不提供卸载，避免破坏系统功能。</li></ul>"
        "</body></html>"));
    mv->addWidget(browser, 1);
    outer->addWidget(modal);
    hide();
}

void GuideDialog::showCentered(QWidget *host)
{
    if (host)
        setGeometry(host->rect());
    show();
    raise();
}




