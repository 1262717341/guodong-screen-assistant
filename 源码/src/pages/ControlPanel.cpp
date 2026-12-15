#include "pages/ControlPanel.h"

#include "AdbManager.h"
#include "Chrome.h"
#include "Icons.h"
#include "ImeHelper.h"
#include "ScrcpySession.h"
#include "Settings.h"
#include "Theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

enum {
    KEY_HOME = 3,
    KEY_BACK = 4,
    KEY_VOL_UP = 24,
    KEY_VOL_DOWN = 25,
    KEY_POWER = 26,
    KEY_MENU = 82,
    KEY_APP_SWITCH = 187,
    KEY_DEL = 67,
    KEY_ENTER = 66,
};

const char *kImeId = "com.scrcpy.imeassistant/.AdbIME";

} // namespace

ControlPanel::ControlPanel(AdbManager *adb, ScrcpySession *session, QWidget *parent)
    : QWidget(parent)
    , m_adb(adb)
    , m_session(session)
{
    buildUi();
}

void ControlPanel::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto mkBtn = [this](const QString &text, const QString &tip, int icon = -1) {
        auto *b = new QPushButton;
        b->setObjectName("Cbtn");
        b->setText(text);
        if (icon >= 0) {
            b->setIconSize(QSize(13, 13));
            b->setIcon(QIcon(Icons::glyph(icon, Theme::muted(), 18)));
        }
        b->setCursor(Qt::PointingHandCursor);
        b->setMinimumHeight(40);
        b->setMinimumWidth(0);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        if (!tip.isEmpty())
            b->setToolTip(tip);
        return b;
    };

    auto label = [](const QString &text) {
        auto *l = new QLabel(text);
        l->setObjectName("CtrlLabel");
        return l;
    };

    // 四列等宽网格：整页每个按钮一样大，不再三列/两列/单列混排
    auto mkGrid = [](int cols) {
        auto *g = new QGridLayout;
        g->setContentsMargins(0, 4, 0, 8);
        g->setHorizontalSpacing(4);
        g->setVerticalSpacing(6);
        for (int i = 0; i < cols; ++i)
            g->setColumnStretch(i, 1);
        return g;
    };
    auto addRow = [](QGridLayout *g, int row, const QList<QWidget *> &ws) {
        for (int i = 0; i < ws.size(); ++i)
            g->addWidget(ws.at(i), row, i);
    };

    // ---------- 导航：只留三个，多任务换到最左，菜单移进「更多」 ----------
    root->addWidget(label(QStringLiteral("导航")));
    auto *nav = mkGrid(3);
    auto *recents = mkBtn(QStringLiteral("多任务"), QStringLiteral("KEYCODE_APP_SWITCH"), 18);
    auto *home = mkBtn(QStringLiteral("主页"), QStringLiteral("KEYCODE_HOME"), 17);
    auto *back = mkBtn(QStringLiteral("返回"), QStringLiteral("KEYCODE_BACK"), 16);
    addRow(nav, 0, {recents, home, back});
    connect(recents, &QAbstractButton::clicked, this, [this]() { sendKeyPair(KEY_APP_SWITCH); });
    connect(home, &QAbstractButton::clicked, this, [this]() { sendKeyPair(KEY_HOME); });
    connect(back, &QAbstractButton::clicked, this, [this]() { sendKeyPair(KEY_BACK); });
    root->addLayout(nav);

    // ---------- 系统 ----------
    root->addWidget(label(QStringLiteral("系统")));
    auto *sys = mkGrid(4);
    auto *power = mkBtn(QStringLiteral("电源"), QStringLiteral("KEYCODE_POWER"), 20);
    auto *volUp = mkBtn(QStringLiteral("音量 +"), QStringLiteral("KEYCODE_VOLUME_UP"), 21);
    auto *volDown = mkBtn(QStringLiteral("音量 −"), QStringLiteral("KEYCODE_VOLUME_DOWN"), 22);
    auto *rotate = mkBtn(QStringLiteral("旋转"), QStringLiteral("旋转手机方向（不改变电脑窗口）"), 25);
    addRow(sys, 0, {power, volUp, volDown, rotate});
    connect(power, &QAbstractButton::clicked, this, [this]() { sendKeyPair(KEY_POWER); });
    connect(volUp, &QAbstractButton::clicked, this, [this]() { sendKeyPair(KEY_VOL_UP); });
    connect(volDown, &QAbstractButton::clicked, this, [this]() { sendKeyPair(KEY_VOL_DOWN); });
    connect(rotate, &QAbstractButton::clicked, this, [this]() {
        if (m_session->isStreaming())
            m_session->rotateDevice();
    });
    root->addLayout(sys);

    // ---------- 屏幕 ----------
    root->addWidget(label(QStringLiteral("屏幕")));
    auto *scr = mkGrid(4);
    auto *wake = mkBtn(QStringLiteral("亮屏"), QStringLiteral("把手机屏幕点亮"), 23);
    auto *sleep = mkBtn(QStringLiteral("熄屏"), QStringLiteral("让手机屏幕熄灭，画面照投"), 24);
    auto *notif = mkBtn(QStringLiteral("通知栏"), QStringLiteral("下拉通知栏"), 26);
    auto *collapse = mkBtn(QStringLiteral("收起"), QStringLiteral("收起通知栏"), 27);
    addRow(scr, 0, {wake, sleep, notif, collapse});
    connect(wake, &QAbstractButton::clicked, this, [this]() {
        if (m_session->isStreaming()) {
            m_session->setScreenPower(true);
            emit message(QStringLiteral("已请求手机亮屏"), false);
        }
    });
    connect(sleep, &QAbstractButton::clicked, this, [this]() {
        if (m_session->isStreaming()) {
            m_session->setScreenPower(false);
            emit message(QStringLiteral("已请求手机熄屏（画面继续）"), false);
        }
    });
    connect(notif, &QAbstractButton::clicked, this, [this]() {
        runShell(QStringLiteral("cmd statusbar expand-notifications"),
                 QStringLiteral("已展开通知栏"));
    });
    connect(collapse, &QAbstractButton::clicked, this, [this]() {
        runShell(QStringLiteral("cmd statusbar collapse"), QStringLiteral("已收起通知栏"));
    });
    root->addLayout(scr);

    // ---------- 画面旋转与镜像 ----------
    root->addWidget(label(QStringLiteral("画面旋转与镜像")));
    auto *rot = mkGrid(4);
    auto *rotL = mkBtn(QStringLiteral("左旋"), QStringLiteral("画面逆时针转 90°（只改电脑显示）"), 31);
    auto *rot0 = mkBtn(QStringLiteral("回正"), QStringLiteral("恢复原始方向"), 32);
    auto *rotR = mkBtn(QStringLiteral("右旋"), QStringLiteral("画面顺时针转 90°（只改电脑显示）"), 33);
    m_mirrorBtn = new QPushButton;
    m_mirrorBtn->setObjectName("CbtnToggle");
    m_mirrorBtn->setText(QStringLiteral("镜像"));
    m_mirrorBtn->setIconSize(QSize(13, 13));
    m_mirrorBtn->setIcon(QIcon(Icons::glyph(34, Theme::muted(), 18)));
    m_mirrorBtn->setCheckable(true);
    m_mirrorBtn->setCursor(Qt::PointingHandCursor);
    m_mirrorBtn->setMinimumHeight(40);
    m_mirrorBtn->setMinimumWidth(0);
    m_mirrorBtn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_mirrorBtn->setToolTip(QStringLiteral("左右镜像显示，只改电脑画面，不动手机"));
    addRow(rot, 0, {rotL, rot0, rotR, m_mirrorBtn});
    connect(rotL, &QAbstractButton::clicked, this, [this]() {
        m_rotation = (m_rotation + 270) % 360;
        emit viewRotateRequested(m_rotation);
    });
    connect(rot0, &QAbstractButton::clicked, this, [this]() {
        m_rotation = 0;
        emit viewRotateRequested(0);
    });
    connect(rotR, &QAbstractButton::clicked, this, [this]() {
        m_rotation = (m_rotation + 90) % 360;
        emit viewRotateRequested(m_rotation);
    });
    connect(m_mirrorBtn, &QAbstractButton::toggled, this, [this](bool on) {
        m_mirrored = on;
        emit viewMirrorChanged(on);
    });
    root->addLayout(rot);

    // ---------- 更多：菜单、控制栏、手机截屏、电脑截屏 ----------
    root->addWidget(label(QStringLiteral("更多")));
    auto *more = mkGrid(4);
    auto *menu = mkBtn(QStringLiteral("菜单"), QStringLiteral("KEYCODE_MENU"), 19);
    auto *quickSettings = mkBtn(QStringLiteral("控制栏"), QStringLiteral("展开快捷设置面板"), 28);
    auto *phoneShot = mkBtn(QStringLiteral("手机截屏"), QStringLiteral("截图并保存到手机相册"), 29);
    auto *pcShot = mkBtn(QStringLiteral("电脑截屏"), QStringLiteral("截取当前画面保存到电脑"), 30);
    addRow(more, 0, {menu, quickSettings, phoneShot, pcShot});
    connect(menu, &QAbstractButton::clicked, this, [this]() { sendKeyPair(KEY_MENU); });
    connect(quickSettings, &QAbstractButton::clicked, this, [this]() {
        runShell(QStringLiteral("cmd statusbar expand-settings"), QStringLiteral("已展开快捷设置"));
    });
    connect(phoneShot, &QAbstractButton::clicked, this, [this]() {
        const QString name = QStringLiteral("scrcpy_%1.png")
                                 .arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"));
        const QString path = QStringLiteral("/sdcard/Pictures/") + name;
        // 多屏设备上 screencap 会往 stderr 打一行 Warning，但那不是失败：
        // 以前按 stderr 非空判定就会误报"命令失败"，看着像点了没反应。这里丢掉这条警告，只看退出码。
        runShell(QStringLiteral("screencap -p %1 2>/dev/null").arg(path),
                 QStringLiteral("手机截屏已保存：%1").arg(path), false);
        runShell(QStringLiteral("am broadcast -a android.intent.action.MEDIA_SCANNER_SCAN_FILE "
                                "-d file://%1 >/dev/null 2>&1").arg(path),
                 QString(), false);
    });
    connect(pcShot, &QAbstractButton::clicked, this, [this]() { emit pcShotRequested(); });
    root->addLayout(more);

    // ---------- 中文输入 ----------
    root->addWidget(Ui::kicker(QStringLiteral("中文输入")));
    auto *imeRow = new QHBoxLayout;
    imeRow->setContentsMargins(0, 4, 0, 0);
    imeRow->setSpacing(6);
    m_imeStatus = new QLabel(QStringLiteral("中文输入：未连接设备"));
    m_imeStatus->setObjectName("ImeStatus");
    imeRow->addWidget(m_imeStatus, 1);
    m_imeSetupBtn = Ui::miniButton(QStringLiteral("安装中文输入插件"));
    connect(m_imeSetupBtn, &QAbstractButton::clicked, this, &ControlPanel::installIme);
    imeRow->addWidget(m_imeSetupBtn);
    m_imeRestoreBtn = Ui::miniButton(QStringLiteral("恢复手机输入法"));
    m_imeRestoreBtn->hide();
    connect(m_imeRestoreBtn, &QAbstractButton::clicked, this, &ControlPanel::restoreIme);
    imeRow->addWidget(m_imeRestoreBtn);
    root->addLayout(imeRow);

    m_imeAuto = new QCheckBox(QStringLiteral("连接时自动安装并启用（切到 ADB 输入法）"));
    m_imeAuto->setChecked(Settings::imeAuto());
    connect(m_imeAuto, &QCheckBox::toggled, this, [](bool on) { Settings::setImeAuto(on); });
    root->addWidget(m_imeAuto);

    auto *imeHint = new QLabel(QStringLiteral("中文走「ADB 输入法」插件直接 commit 到手机输入框，不依赖剪贴板；"
                                              "插件约 85KB，首次发送时点「安装中文输入插件」即可。"));
    imeHint->setObjectName("Hint");
    imeHint->setWordWrap(true);
    root->addWidget(imeHint);
    root->addStretch();

    // 「文字输入」常驻抽屉底部（输入框 + 发送 + 剪贴板双向），由 MainWindow 挂到底栏
    m_footer = buildFooterBar();
}

QWidget *ControlPanel::buildFooterBar()
{
    auto *bar = new QFrame;
    bar->setObjectName("ControlFooter");
    auto *v = new QVBoxLayout(bar);
    v->setContentsMargins(14, 6, 14, 6);
    v->setSpacing(6);

    m_input = new QLineEdit;
    m_input->setPlaceholderText(QStringLiteral("输入即自动上屏，退格 / 回车同步手机"));
    m_input->setMinimumHeight(36);
    connect(m_input, &QLineEdit::textEdited, this, &ControlPanel::onInputEdited);
    connect(m_input, &QLineEdit::returnPressed, this, [this]() {
        if (m_session->isStreaming()) {
            m_session->sendKey(0, KEY_ENTER);
            m_session->sendKey(1, KEY_ENTER);
        }
    });

    auto *send = new QToolButton;
    send->setObjectName("PrimaryBlock");
    send->setText(QStringLiteral("发送"));
    send->setCursor(Qt::PointingHandCursor);
    send->setMinimumHeight(36);
    send->setFixedWidth(72);
    connect(send, &QAbstractButton::clicked, this, &ControlPanel::sendTextNow);

    auto *row = new QHBoxLayout;
    row->setSpacing(6);
    row->addWidget(m_input, 1);
    row->addWidget(send);
    v->addLayout(row);

    auto *pc2 = new QToolButton;
    pc2->setObjectName("GhostBlock");
    pc2->setText(QStringLiteral("电脑 → 手机"));
    pc2->setCursor(Qt::PointingHandCursor);
    pc2->setMinimumHeight(34);
    pc2->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(pc2, &QAbstractButton::clicked, this, [this]() {
        const QString text = QApplication::clipboard()->text();
        if (text.isEmpty()) {
            emit message(QStringLiteral("电脑剪贴板是空的"), true);
            return;
        }
        if (!m_session->isStreaming()) {
            emit message(QStringLiteral("请先开始投屏"), true);
            return;
        }
        m_session->sendClipboard(text, true);
        emit message(QStringLiteral("已把电脑剪贴板发到手机"), false);
    });

    auto *dev2 = new QToolButton;
    dev2->setObjectName("GhostBlock");
    dev2->setText(QStringLiteral("手机 → 电脑"));
    dev2->setCursor(Qt::PointingHandCursor);
    dev2->setMinimumHeight(34);
    dev2->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(dev2, &QAbstractButton::clicked, this, [this]() {
        if (!m_session->isStreaming()) {
            emit message(QStringLiteral("请先开始投屏"), true);
            return;
        }
        m_session->getClipboard();
        emit message(QStringLiteral("正在向手机索取剪贴板…"), false);
    });

    auto *clipRow = new QHBoxLayout;
    clipRow->setSpacing(6);
    clipRow->addWidget(pc2, 1);
    clipRow->addWidget(dev2, 1);
    v->addLayout(clipRow);

    return bar;
}

void ControlPanel::setSerial(const QString &serial)
{
    m_serial = serial;
    if (m_imeStatus) {
        m_imeStatus->setText(serial.isEmpty() ? QStringLiteral("中文输入：未连接设备")
                                              : QStringLiteral("中文输入：准备就绪"));
    }
}

void ControlPanel::setRotation(int degrees)
{
    m_rotation = ((degrees % 360) + 360) % 360;
}

void ControlPanel::setMirrored(bool mirrored)
{
    m_mirrored = mirrored;
    if (m_mirrorBtn && m_mirrorBtn->isChecked() != mirrored) {
        const QSignalBlocker block(m_mirrorBtn);
        m_mirrorBtn->setChecked(mirrored);
    }
}

void ControlPanel::appendDeviceClipboard(const QString &text)
{
    if (text.isEmpty())
        return;
    QApplication::clipboard()->setText(text);
    m_input->setText(text);
    m_lastSent = text;
    emit message(QStringLiteral("已把手机剪贴板同步到电脑"), false);
}

void ControlPanel::sendKeyPair(int keyCode)
{
    if (!m_session->isStreaming()) {
        emit message(QStringLiteral("请先开始投屏"), true);
        return;
    }
    m_session->sendKey(0, keyCode);
    m_session->sendKey(1, keyCode);
}

void ControlPanel::runShell(const QString &cmd, const QString &logText, bool strict)
{
    if (!m_adb || m_serial.isEmpty()) {
        emit message(QStringLiteral("没有可用设备"), true);
        return;
    }
    m_adb->shell(m_serial, cmd, [this, logText, strict](bool ok, const QByteArray &, const QByteArray &err) {
        const QString text = QString::fromUtf8(err).trimmed();
        if (!ok || (strict && !text.isEmpty())) {
            if (!text.isEmpty())
                emit message(QStringLiteral("命令失败：%1").arg(text.left(120)), true);
            return;
        }
        if (!logText.isEmpty())
            emit message(logText, false);
    });
}

// 输入即上屏：与上次已发送的内容比出新增/删除的部分，删除发退格，
// 新增走 ImeHelper::sendTextSmart——ASCII 走 scrcpy 注键，中文/emoji 走输入法插件广播
// （旧版 5.0 的同一套规则，直接 TYPE_INJECT_TEXT 送中文在手机上是打不出来的）。
void ControlPanel::onInputEdited(const QString &text)
{
    if (!m_session->isStreaming())
        return;
    if (m_lastSent == text)
        return;

    int common = 0;
    const int maxCommon = qMin(m_lastSent.size(), text.size());
    while (common < maxCommon && m_lastSent.at(common) == text.at(common))
        ++common;

    const QString removed = m_lastSent.mid(common);
    const QString added = text.mid(common);
    for (int i = 0; i < removed.size(); ++i) {
        m_session->sendKey(0, KEY_DEL);
        m_session->sendKey(1, KEY_DEL);
    }
    if (!added.isEmpty()) {
        ImeHelper::sendTextSmart(m_adb, m_session, m_serial, added,
                                 [this](bool ok, const QString &msg) {
                                     // 纯 ASCII 直接成功时没有文案，不弹提示；中文上屏成功/失败才提示
                                     if (!msg.isEmpty())
                                         emit message(msg, !ok);
                                 });
    }
    m_lastSent = text;
}

void ControlPanel::sendTextNow()
{
    const QString text = m_input->text();
    if (text.isEmpty())
        return;
    if (!m_session->isStreaming()) {
        emit message(QStringLiteral("请先开始投屏"), true);
        return;
    }
    m_lastSent = text;
    ImeHelper::sendTextSmart(m_adb, m_session, m_serial, text,
                             [this, text](bool ok, const QString &msg) {
                                 if (!ok) {
                                     emit message(msg.isEmpty() ? QStringLiteral("文字上屏失败") : msg, true);
                                     return;
                                 }
                                 emit message(msg.isEmpty()
                                                  ? QStringLiteral("已发送文本：%1").arg(text.left(30))
                                                  : msg,
                                              false);
                             },
                             /*allowClipboardFallback=*/false);
}

void ControlPanel::installImeNow()
{
    installIme();
}

void ControlPanel::refreshImeState()
{
    const bool pending = !pendingImeForSerial().isEmpty();
    m_imeInstalled = pending;
    if (m_imeStatus) {
        m_imeStatus->setText(pending
                                 ? QStringLiteral("中文输入：ADB 输入法使用中，停止投屏会恢复原输入法")
                                 : QStringLiteral("中文输入：手机原输入法"));
    }
    if (m_imeRestoreBtn)
        m_imeRestoreBtn->setVisible(pending);
}

void ControlPanel::installIme()
{
    if (!m_adb || m_serial.isEmpty()) {
        emit message(QStringLiteral("请先连接设备"), true);
        return;
    }
    emit message(QStringLiteral("正在安装中文输入插件…"), false);
    ImeHelper::install(m_adb, m_serial, [this](bool ok, const QString &text) {
        m_imeInstalled = ok;
        if (m_imeStatus) {
            m_imeStatus->setText(ok ? QStringLiteral("中文输入：ADB 输入法已启用")
                                    : QStringLiteral("中文输入：%1").arg(text.left(40)));
        }
        if (m_imeRestoreBtn)
            m_imeRestoreBtn->setVisible(ok);
        emit message(text, !ok);
    });
}

// 待恢复的输入法按序列号记着：换手机不会把另一台的原输入法写过来
QString ControlPanel::pendingImeForSerial() const
{
    return ImeHelper::pendingFor(m_serial);
}

void ControlPanel::restoreImeIfNeeded()
{
    if (pendingImeForSerial().isEmpty())
        return;
    restoreIme();
}

void ControlPanel::restoreIme()
{
    if (!m_adb)
        return;
    const QString target = pendingImeForSerial();
    if (target.isEmpty() && Settings::pendingIme().isEmpty()) {
        emit message(QStringLiteral("没有要恢复的输入法"), false);
        return;
    }
    if (m_serial.isEmpty()) {
        // 设备已经拔了：保留待恢复记录，下次连上再补
        if (m_imeStatus)
            m_imeStatus->setText(QStringLiteral("中文输入：已断开，下次连接时恢复"));
        return;
    }

    ImeHelper::restore(m_adb, m_serial, [this](bool ok, const QString &text) {
        if (!ok) {
            emit message(text, true);
            return;
        }
        m_imeInstalled = false;
        if (m_imeStatus)
            m_imeStatus->setText(QStringLiteral("中文输入：%1").arg(text));
        if (m_imeRestoreBtn)
            m_imeRestoreBtn->hide();
    });
}




