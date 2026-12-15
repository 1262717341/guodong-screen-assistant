#include "pages/MirrorPage.h"

#include "AdbManager.h"
#include "Icons.h"
#include "MirrorView.h"
#include "ScrcpySession.h"
#include "Settings.h"
#include "Theme.h"
#include "pages/ControlPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QStackedWidget>
#include <QTimer>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

QWidget *separator()
{
    auto *line = new QWidget;
    line->setFixedSize(1, 22);
    line->setStyleSheet("background:#232b38;");
    return line;
}

} // namespace

MirrorPage::MirrorPage(AdbManager *adb, ScrcpySession *session, QWidget *parent)
    : QWidget(parent)
    , m_adb(adb)
    , m_session(session)
{
    buildUi();

    connect(m_session, &ScrcpySession::log, this, [this](const QString &line, bool error) {
        appendLog(line, error);
    });
    connect(m_session, &ScrcpySession::started, this, [this]() {
        appendLog(QStringLiteral("投屏已建立"));
        updateButtons();
    });
    connect(m_session, &ScrcpySession::stopped, this, [this]() {
        appendLog(QStringLiteral("投屏已停止"));
        m_view->clearFrame();
        showIdle(true);
        updateButtons();
    });
    connect(m_session, &ScrcpySession::failed, this, [this](const QString &reason) {
        appendLog(QStringLiteral("投屏失败：%1").arg(reason), true);
        m_stateLabel->setText(QStringLiteral("未连接"));
        m_stateLabel->setObjectName("PillErr");
        m_stateLabel->style()->unpolish(m_stateLabel);
        m_stateLabel->style()->polish(m_stateLabel);
        m_view->clearFrame();
        showIdle(true);
        updateButtons();
    });
    connect(m_session, &ScrcpySession::videoFrame, this, [this](const QImage &image) {
        m_lastFrame = image;
        m_view->setFrame(image);
        showIdle(false);
        if (m_stateLabel->text() != QStringLiteral("投屏中")) {
            m_stateLabel->setText(QStringLiteral("投屏中"));
            m_stateLabel->setObjectName("Pill");
            m_stateLabel->style()->unpolish(m_stateLabel);
            m_stateLabel->style()->polish(m_stateLabel);
        }
    });
    connect(m_session, &ScrcpySession::videoSizeChanged, this, [this](int w, int h) {
        m_statLabel->setText(QStringLiteral("分辨率 %1 × %2").arg(w).arg(h));
    });
    connect(m_session, &ScrcpySession::deviceClipboard, this, [this](const QString &text) {
        appendLog(QStringLiteral("手机剪贴板：%1").arg(text.left(80)));
        if (m_panel)
            m_panel->appendDeviceClipboard(text);
    });

    updateButtons();
}

void MirrorPage::buildUi()
{
    // 旧版结构：左边「02 控制 · 文本」常驻面板，右边整块画面
    auto *outer = new QHBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_panel = new ControlPanel(m_adb, m_session, this);
    outer->addWidget(m_panel);

    auto *right = new QWidget;
    auto *root = new QVBoxLayout(right);
    root->setContentsMargins(16, 14, 18, 16);
    root->setSpacing(12);

    // 标题行
    auto *titleRow = new QHBoxLayout;
    auto *title = new QLabel(QStringLiteral("投屏"));
    title->setObjectName("PageTitle");
    titleRow->addWidget(title);
    m_stateLabel = new QLabel(QStringLiteral("未连接"));
    m_stateLabel->setObjectName("PillErr");
    titleRow->addWidget(m_stateLabel);
    titleRow->addStretch();
    m_statLabel = new QLabel(QStringLiteral("分辨率 —"));
    m_statLabel->setObjectName("Stat");
    titleRow->addWidget(m_statLabel);
    titleRow->addSpacing(8);
    titleRow->addWidget(buildTopActions());
    root->addLayout(titleRow);

    m_view = new MirrorView(this);
    m_view->setSession(m_session);
    connect(m_view, &MirrorView::debugTouch, this, [this](const QString &t) { appendLog(t); });
    m_view->setPlaceholder(QString());

    // 待机页和画面用 QStackedWidget 切换：旧版那种「大图标 + 等待画面 + 主按钮」的观感
    m_idlePage = buildIdlePage();
    m_viewStack = new QStackedWidget(this);
    m_viewStack->addWidget(m_idlePage);
    m_viewStack->addWidget(m_view);
    m_viewStack->setCurrentIndex(0);
    root->addWidget(m_viewStack, 1);

    root->addWidget(buildLogBox());
    outer->addWidget(right, 1);

    // 控制面板 <-> 画面
    connect(m_panel, &ControlPanel::viewRotateRequested, this, [this](int deg) {
        m_viewRotation = deg;
        m_view->setViewRotation(deg);
        emit viewTransformChanged();
    });
    connect(m_panel, &ControlPanel::viewMirrorChanged, this, [this](bool on) {
        m_viewMirrored = on;
        m_view->setViewMirrored(on);
        emit viewTransformChanged();
    });
    connect(m_panel, &ControlPanel::pcShotRequested, this, &MirrorPage::takeScreenshot);
    connect(m_panel, &ControlPanel::message, this, [this](const QString &text, bool error) {
        appendLog(text, error);
    });
}

QWidget *MirrorPage::buildLogBox()
{
    auto *box = new QWidget;
    auto *root = new QVBoxLayout(box);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(6);

    auto *logRow = new QHBoxLayout;
    auto *logTitle = new QLabel(QStringLiteral("运行日志"));
    logTitle->setObjectName("Muted");
    logRow->addWidget(logTitle);
    logRow->addStretch();
    auto *clearBtn = new QPushButton(QStringLiteral("清空"));
    clearBtn->setObjectName("Ghost");
    clearBtn->setFixedHeight(26);
    connect(clearBtn, &QPushButton::clicked, this, [this]() { m_log->clear(); });
    logRow->addWidget(clearBtn);
    // 标题行 + 日志框作为一个整体显隐，否则关掉日志后底部还留着「运行日志 / 清空」一行
    m_logHeader = new QWidget;
    m_logHeader->setLayout(logRow);
    root->addWidget(m_logHeader);

    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(2000);
    setLogVisible(Settings::logVisible());
    root->addWidget(m_log);
    return box;
}

QWidget *MirrorPage::buildIdlePage()
{
    auto *w = new QWidget;
    w->setObjectName("IdlePage");
    auto *lay = new QVBoxLayout(w);
    lay->setAlignment(Qt::AlignCenter);
    lay->setSpacing(0);

    auto *icon = new QLabel;
    icon->setPixmap(Icons::nav(0, Theme::accent(), Theme::accent()).pixmap(80, 80));
    icon->setAlignment(Qt::AlignCenter);
    lay->addWidget(icon);
    lay->addSpacing(18);

    auto *title = new QLabel(QStringLiteral("等待画面"));
    title->setObjectName("IdleTitle");
    title->setAlignment(Qt::AlignCenter);
    lay->addWidget(title);
    lay->addSpacing(8);

    auto *sub = new QLabel(QStringLiteral("手机画面将按窗口大小自动适配\n"
                                          "参数在「连接」页选好，点下面的按钮开始"));
    sub->setObjectName("IdleSub");
    sub->setAlignment(Qt::AlignCenter);
    lay->addWidget(sub);
    lay->addSpacing(22);

    auto *btn = new QPushButton(QStringLiteral("▶   开始投屏"));
    btn->setObjectName("Primary");
    btn->setCursor(Qt::PointingHandCursor);
    btn->setMinimumWidth(196);
    btn->setMinimumHeight(40);
    connect(btn, &QPushButton::clicked, this, &MirrorPage::startMirror);
    m_startBtn = btn;

    auto *row = new QHBoxLayout;
    row->addStretch();
    row->addWidget(btn);
    row->addStretch();
    lay->addLayout(row);
    lay->addSpacing(10);

    auto *hint = new QLabel(QStringLiteral("还没连手机？先到左边的「连接」页选设备"));
    hint->setObjectName("IdleSub");
    hint->setAlignment(Qt::AlignCenter);
    lay->addWidget(hint);
    return w;
}

void MirrorPage::setLogVisible(bool visible)
{
    if (!m_log)
        return;
    m_log->setFixedHeight(visible ? 130 : 0);
    m_log->setVisible(visible);
    if (m_logHeader)
        m_logHeader->setVisible(visible);
}

void MirrorPage::showIdle(bool idle)
{
    if (!m_viewStack)
        return;
    m_viewStack->setCurrentIndex(idle ? 0 : 1);
}

QWidget *MirrorPage::buildTopActions()
{
    auto *bar = new QWidget;
    auto *lay = new QHBoxLayout(bar);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(8);

    auto *stopBtn = new QPushButton(QStringLiteral("停止投屏"));
    stopBtn->setObjectName("Danger");
    stopBtn->setCursor(Qt::PointingHandCursor);
    connect(stopBtn, &QPushButton::clicked, this, &MirrorPage::stopMirror);
    lay->addWidget(stopBtn);
    m_stopBtn = stopBtn;

    auto *fullBtn = new QPushButton(QStringLiteral("全屏 F11"));
    connect(fullBtn, &QPushButton::clicked, this, [this]() { emit fullScreenRequested(); });
    lay->addWidget(fullBtn);

    auto *shotBtn = new QPushButton(QStringLiteral("截图"));
    connect(shotBtn, &QPushButton::clicked, this, &MirrorPage::takeScreenshot);
    lay->addWidget(shotBtn);
    return bar;
}

void MirrorPage::setSerial(const QString &serial)
{
    m_serial = serial;
    if (m_panel)
        m_panel->setSerial(serial);
    updateButtons();
}

void MirrorPage::appendLog(const QString &line, bool error)
{
    if (!m_log)
        return;
    const QString ts = QDateTime::currentDateTime().toString("HH:mm:ss");
    if (error)
        m_log->appendHtml(QStringLiteral("<span style='color:#ff7b8a'>[%1] %2</span>")
                              .arg(ts, line.toHtmlEscaped()));
    else
        m_log->appendHtml(QStringLiteral("<span style='color:#6f7c92'>[%1]</span> %2")
                              .arg(ts, line.toHtmlEscaped()));
}

void MirrorPage::updateButtons()
{
    const bool running = m_session->state() != ScrcpySession::Idle;
    if (m_startBtn)
        m_startBtn->setEnabled(!running && !m_serial.isEmpty());
    if (m_stopBtn)
        m_stopBtn->setEnabled(running);
}

void MirrorPage::startMirror()
{
    if (m_serial.isEmpty()) {
        appendLog(QStringLiteral("请先选择 USB 设备"), true);
        emit message(QStringLiteral("请先选择设备"));
        return;
    }

    // 参数在连接页已经存进设置，这里直接沿用
    SessionOptions opts;
    opts.serial = m_serial;
    opts.maxSize = Settings::maxSize();
    opts.bitRate = Settings::bitRate();
    opts.maxFps = Settings::maxFps();
    opts.stayAwake = Settings::stayAwake();
    opts.showTouches = Settings::showTouches();
    opts.turnScreenOff = Settings::turnScreenOff();
    opts.videoSource = Settings::videoSource();
    opts.audioMode = Settings::audioMode();
    opts.audio = (opts.audioMode != QLatin1String("phone"));

    m_stateLabel->setText(QStringLiteral("连接中…"));
    m_stateLabel->setObjectName("Pill");
    m_stateLabel->style()->unpolish(m_stateLabel);
    m_stateLabel->style()->polish(m_stateLabel);
    m_view->setPlaceholder(QStringLiteral("正在连接手机…"));

    m_session->start(opts);
    updateButtons();
    QTimer::singleShot(200, this, &MirrorPage::updateButtons);
}

void MirrorPage::stopMirror()
{
    m_session->stop();
    m_stateLabel->setText(QStringLiteral("未连接"));
    m_stateLabel->setObjectName("PillErr");
    m_stateLabel->style()->unpolish(m_stateLabel);
    m_stateLabel->style()->polish(m_stateLabel);
    updateButtons();
}

void MirrorPage::toggleFullScreen()
{
    emit fullScreenRequested();
}

void MirrorPage::applyViewRotation(int deg)
{
    if (!m_view)
        return;
    m_viewRotation = deg;
    m_view->setViewRotation(deg);
    if (m_panel)
        m_panel->setRotation(deg);
    emit viewTransformChanged();
}

void MirrorPage::applyViewMirror(bool on)
{
    if (!m_view)
        return;
    m_viewMirrored = on;
    m_view->setViewMirrored(on);
    if (m_panel)
        m_panel->setMirrored(on);
    emit viewTransformChanged();
}

void MirrorPage::takeScreenshot()
{
    if (m_lastFrame.isNull()) {
        emit message(QStringLiteral("还没有画面可截图"));
        return;
    }
    QString dir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (dir.isEmpty())
        dir = QDir::homePath();
    dir += QStringLiteral("/scrcpy截图");
    QDir().mkpath(dir);
    const QString path = QStringLiteral("%1/scrcpy_%2.png")
                             .arg(dir, QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"));
    if (m_lastFrame.save(path)) {
        appendLog(QStringLiteral("截图已保存：%1").arg(path));
        emit message(QStringLiteral("截图已保存到 %1").arg(path));
    } else {
        appendLog(QStringLiteral("截图保存失败：%1").arg(path), true);
    }
}
