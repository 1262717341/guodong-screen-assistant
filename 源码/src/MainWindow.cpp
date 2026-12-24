#include "MainWindow.h"

#include "AdbManager.h"
#include "Chrome.h"
#include "DeviceGuard.h"
#include "Icons.h"
#include "ImeHelper.h"
#include "MirrorView.h"
#include "ScrcpySession.h"
#include "ScreenRecorder.h"
#include "Settings.h"
#include "Theme.h"
#include "Version.h"
#include "pages/AppsPage.h"
#include "pages/ConnectionsPage.h"
#include "pages/ControlPanel.h"
#include "pages/FilesPage.h"
#include "pages/SettingsPage.h"
#include "pages/StatusPage.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QWindow>
#include <QCoreApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QListWidget>
#include <QMimeData>
#ifdef Q_OS_WIN
#include <dwmapi.h>
#include <windows.h>
#endif
#include <memory>
#include <QClipboard>
#include <QCloseEvent>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QProcess>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QScreen>
#include <QShortcut>
#include <QStandardPaths>
#include <QDesktopServices>
#include <QUrl>
#include <QSystemTrayIcon>
#include <QTableWidget>
#include <QSizeGrip>
#include <QThread>
#include <functional>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

// 全屏里的浮动控制条：拖标题行可以移动
class DragPanel : public QFrame
{
public:
    explicit DragPanel(QWidget *parent) : QFrame(parent) {}
    std::function<void(bool)> dragState;   // 拖拽开始/结束，用来暂停自动收起

protected:
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->pos().y() < 38 && e->button() == Qt::LeftButton) {
            m_dragOrigin = e->pos();
            if (dragState)
                dragState(true);
            e->accept();
            return;                     // 抓住鼠标，拖动期间不会丢事件
        }
        // 点在按钮上的不抢事件，交给按钮自己处理
        QFrame::mousePressEvent(e);
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (m_dragOrigin.isNull() || !parentWidget())
            return;
        if (!(e->buttons() & Qt::LeftButton)) {   // 按键丢了就别跟着鼠标跑
            m_dragOrigin = QPoint();
            if (dragState)
                dragState(false);
            return;
        }
        QPoint target = pos() + e->pos() - m_dragOrigin;
        const QRect host = parentWidget()->rect();
        target.setX(qBound(8, target.x(), qMax(8, host.width() - width() - 8)));
        target.setY(qBound(8, target.y(), qMax(8, host.height() - height() - 8)));
        move(target);
        e->accept();
    }
    void mouseReleaseEvent(QMouseEvent *e) override
    {
        const bool wasDragging = !m_dragOrigin.isNull();
        m_dragOrigin = QPoint();
        if (wasDragging && dragState)
            dragState(false);
        QFrame::mouseReleaseEvent(e);
    }

private:
    QPoint m_dragOrigin;
};

// 宽屏（3440 等）上 216px 的浮条太小，按屏幕宽度等比放大
double fsDockScale()
{
    auto *s = QGuiApplication::primaryScreen();
    const int w = s ? s->geometry().width() : 1920;
    return qBound(1.0, w / 1920.0, 1.6);
}

QPushButton *fsKey(const QString &text, QWidget *parent, int glyph = -1)
{
    const int k = int(15 * fsDockScale());
    auto *b = new QPushButton(parent);
    b->setObjectName("FsKey");
    b->setText(text);
    if (glyph >= 0) {
        b->setIcon(QIcon(Icons::glyph(glyph, QColor("#cfd6e2"), k)));
        b->setIconSize(QSize(k, k));
    }
    b->setCursor(Qt::PointingHandCursor);
    b->setMinimumHeight(int(29 * fsDockScale()));
    b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return b;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("果冻投屏助手 v%1").arg(QString::fromLatin1(AppInfo::kVersion)));
    setWindowIcon(QIcon(QStringLiteral(":/icons/app.ico")));
    // 「用系统标题栏」是把拖动彻底交给 Windows：原生拖动、边缘吸附、Alt+Space 菜单都在
    setWindowFlags(Qt::Window | (Settings::useSystemFrame() ? Qt::Window : Qt::FramelessWindowHint));
    {
        const QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1280, 720);
        const int w = qMin(1460, int(avail.width() * 0.94));
        const int h = qMin(940, int(avail.height() * 0.94));
        resize(qMax(w, 1024), qMax(h, 620));
        // 有边框时标题栏占掉一条高度，最小高度补回 32px，别让画面被压扁
    setMinimumSize(460, Settings::useSystemFrame() ? 452 : 420);
        // 上次的窗口位置和大小：有就还原，省得每次重新拖
        const QByteArray geo = Settings::windowGeometry();
        if (!geo.isEmpty())
            restoreGeometry(geo);
    }

    m_adb = new AdbManager(this);
    m_session = new ScrcpySession(m_adb, this);

    // 无边框窗口 + 超大尺寸时 Windows 偶尔会把窗口放到屏幕外（实测出现 -261,-720），
    // 结果用户以为程序没起来。显示后再校正一次：尺寸收进可用区、位置拉回屏幕内。
    QTimer::singleShot(400, this, [this]() {
        const QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1280, 720);
        QSize want = size();
        if (want.width() > avail.width() || want.height() > avail.height()) {
            want.setWidth(qMin(want.width(), int(avail.width() * 0.94)));
            want.setHeight(qMin(want.height(), int(avail.height() * 0.94)));
            resize(want);
        }
        if (!avail.contains(QRect(pos(), want))) {
            move(avail.x() + (avail.width() - want.width()) / 2,
                 avail.y() + (avail.height() - want.height()) / 2);
        }
        applyFrameTheme();
    });

    buildUi();

    // 用系统标题栏时，自绘的隐形拖拽条和右上角那三个按钮都收起来，别重复
    if (Settings::useSystemFrame()) {
        if (m_titleBar)
            m_titleBar->hide();
        if (m_winBar)
            m_winBar->hide();
    }

    connect(m_session, &ScrcpySession::nv12Frame, this,
            [this](const Nv12FramePtr &frame) {
        if (!frame || frame->w <= 0 || frame->h <= 0)
            return;
        // 留一份最新帧引用，进全屏时新视图不用等下一帧；shared_ptr 传引用，零拷贝
        m_nv12Frame = frame;
        if (m_stage->view()) {
            m_stage->view()->setNv12(frame);
            // 停止时解码线程还在路上的帧会晚到：这时候不能再把画面翻出来，
            // 否则 HUD 写着「待机」、屏幕上还挂着手机的最后一帧
            if (m_stage->view()->isHidden()
                && m_session->state() != ScrcpySession::Idle) {
                m_stage->setIdle(false);
                m_stage->setOffline(false);
            }
        }
        if (m_fullView && m_fullView->isVisible())
            m_fullView->setNv12(frame);
    });
    connect(m_session, &ScrcpySession::audioPcm, this, [this](const QByteArray &pcm) {
        if (m_recordState == RecordState::Recording && m_recorder && m_recorder->hasAudio())
            m_recorder->addAudio(pcm);
    });
    // 解码可能按半尺寸出图（省 CPU），触摸坐标要按设备真实分辨率反算
    connect(m_session, &ScrcpySession::videoSizeChanged, this, [this](int w, int h) {
        if (w <= 0 || h <= 0)
            return;
        if (m_stage->view())
            m_stage->view()->setVideoSize(QSize(w, h));
        if (m_fullView)
            m_fullView->setVideoSize(QSize(w, h));
    });
    connect(m_session, &ScrcpySession::started, this, [this]() {
        m_rail->setState(linkText(), linkKind());
        m_rail->setStopEnabled(true);
        m_stage->setConnecting(false);
        m_stage->setOffline(false);
        if (Settings::turnScreenOff()) {
            QTimer::singleShot(400, this, [this]() { m_session->setScreenPower(false); });
        }
        // 声音输出：pc 模式投屏时手机自动静音；both/phone 保留手机原声，不再额外发静音键
        m_soundOff = (Settings::audioMode() == QLatin1String("pc"));
        // 新会话的电脑端播放器默认不静音；「声音」按钮的状态必须从这里起算
        m_audioMuted = false;
        // 看门狗心跳：每 2 秒把「还在投屏 + 恢复目标（原输入法、原息屏时间）」发给手机插件；
        // 电脑端崩溃/断线后插件 5 秒收不到心跳会自动恢复
        if (!m_serial.isEmpty()) {
            DeviceGuard::startHeartbeat(m_adb, m_serial, m_serial);
            m_pollTimer->stop();   // 投屏期间不再每 5 秒起一次 adb 进程查设备，避免周期性抖动
        }
        // 「连接时自动安装并启用」：首次或插件升级时才真正 push + 安装，已是最新则只确认状态。
        // 推迟 1.5 秒再做：首帧刚到时手机端正在起编码器 + 本机在补第一颗 IDR，
        // 这时候再跑 adb shell 查包名/设置会和首屏抢资源，正是「刚连接时卡一下」的来源之一。
        if (Settings::imeAuto() && !m_serial.isEmpty()) {
            const QString serial = m_serial;
            QTimer::singleShot(1500, this, [this, serial]() {
                if (!m_session || !m_session->isStreaming() || m_serial != serial)
                    return;
                ImeHelper::install(m_adb, serial, [this](bool ok, const QString &text) {
                    if (!ok)
                        notify(QStringLiteral("中文输入插件未能启用"), text, true);
                    else if (m_statusPage)
                        m_statusPage->appendLog(QStringLiteral("中文输入插件已启用"));
                });
            });
        }
        notify(QStringLiteral("投屏已开始"), QStringLiteral("左键拖动即可操作手机"));
        refreshHud();
    });
    connect(m_session, &ScrcpySession::stopped, this, [this]() {
        m_audioMuted = false;
        m_rail->setState(linkText(), linkKind());
        m_rail->setStopEnabled(false);
        m_stage->setIdle(true);
        m_stage->setOffline(false);
        // 停止后别留在最后一帧：HUD 已经写「待机」，画面还挂着手机桌面会自相矛盾
        m_nv12Frame.reset();
        m_stage->view()->clearFrame();
        if (m_fullView)
            m_fullView->clearFrame();
        // 手机还停在 ADB 输入法会打字不出字：停止时把原输入法换回去；息屏时间也写回原值
        DeviceGuard::stopHeartbeat(m_adb, m_serial, true);
        DeviceGuard::restoreScreenTimeout(m_adb, m_serial, [this](bool ok, const QString &text) {
            if (m_statusPage) {
                if (ok && Settings::pendingScreenTimeout().isEmpty())
                    m_statusPage->appendLog(text);
                else if (!ok)
                    m_statusPage->appendLog(text, true);
            }
        });
        ImeHelper::restore(m_adb, m_serial, nullptr);
        if (!m_pollTimer->isActive())
            m_pollTimer->start();
        if (m_controlPage)
            m_controlPage->refreshImeState();
        if (Settings::screenOffOnClose() && !m_serial.isEmpty())
            m_adb->shell(m_serial, QStringLiteral("input keyevent 223"), nullptr);
        refreshHud();
        // 再补一刀：万一还有极晚的帧把画面点回来
        QTimer::singleShot(500, this, [this]() {
            if (m_session->state() == ScrcpySession::Idle) {
                m_stage->setIdle(true);
                m_stage->view()->clearFrame();
            }
        });
    });
    connect(m_session, &ScrcpySession::failed, this, [this](const QString &reason) {
        m_audioMuted = false;
        m_rail->setState(QStringLiteral("未连接"), 0);
        m_rail->setStopEnabled(false);
        m_stage->setIdle(true);
        m_stage->setOffline(true);
        m_stage->setOfflineText(reason);
        m_nv12Frame.reset();
        m_stage->view()->clearFrame();
        if (m_controlPage)
            m_controlPage->refreshImeState();
        // 异常断开不 disarm：停掉本机心跳，让手机端看门狗 5 秒后用最后一次心跳里的目标兜底恢复；
        // 电脑端这边也尽力写回（设备还在时立即生效）
        DeviceGuard::stopHeartbeat(m_adb, m_serial, false);
        DeviceGuard::restoreScreenTimeout(m_adb, m_serial, nullptr);
        ImeHelper::restore(m_adb, m_serial, nullptr);
        if (!m_pollTimer->isActive())
            m_pollTimer->start();
        notify(QStringLiteral("投屏失败"), reason, true);
    });
    connect(m_session, &ScrcpySession::deviceClipboard, this, [this](const QString &text) {
        if (m_controlPage)
            m_controlPage->appendDeviceClipboard(text);
    });

    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(5000);
    connect(m_pollTimer, &QTimer::timeout, this, [this]() { refreshDevices(); });
    m_pollTimer->start();

    m_hudTimer = new QTimer(this);
    m_hudTimer->setInterval(900);
    connect(m_hudTimer, &QTimer::timeout, this, &MainWindow::refreshHud);
    m_hudTimer->start();

    setupTray();
    updateHotkeys();
    refreshDevices(true);
    layoutChrome();
}

MainWindow::~MainWindow() = default;

void MainWindow::buildUi()
{
    m_root = new QWidget;
    m_root->setObjectName("Root");
    setCentralWidget(m_root);

    // 无系统标题栏。窗口按钮做成半透明浮层，压在投屏舞台右上角；顶部留 10px 隐形拖拽条
    m_titleBar = new QWidget(m_root);            // 隐形拖拽条（不显示任何底色）
    m_titleBar->setObjectName("DragStrip");
    m_titleBar->setCursor(Qt::ArrowCursor);
    m_titleBar->installEventFilter(this);

    // 无边框时给窗口画一圈 1px 描边：不占任何高度，但边界清楚，
    // 不会像"一块悬在桌面上的画"那样糊在背景里
    m_edge = new QFrame(m_root);
    m_edge->setObjectName("WinEdge");
    m_edge->setFrameShape(QFrame::NoFrame);
    m_edge->setAttribute(Qt::WA_TransparentForMouseEvents);
    // 全局装一层过滤器，才能收到子控件（画面、面板）上的 Alt+左键
    qApp->installEventFilter(this);

    m_winBar = new QWidget(m_root);
    m_winBar->setObjectName("WinBar");
    {
        auto *tb = new QHBoxLayout(m_winBar);
        tb->setContentsMargins(5, 4, 5, 4);
        tb->setSpacing(2);
        auto winBtn = [this](const QString &text, const QString &obj, const QString &tip) {
            auto *b = new QToolButton(m_winBar);
            b->setObjectName(obj);
            b->setText(text);
            b->setToolTip(tip);
            b->setCursor(Qt::PointingHandCursor);
            b->setFixedSize(32, 24);
            b->setFocusPolicy(Qt::NoFocus);
            return b;
        };
        auto *minB = winBtn(QStringLiteral("—"), QStringLiteral("WinMin"), QStringLiteral("最小化"));
        auto *maxB = winBtn(QStringLiteral("□"), QStringLiteral("WinMax"), QStringLiteral("最大化 / 还原"));
        auto *closeB = winBtn(QStringLiteral("×"), QStringLiteral("WinClose"), QStringLiteral("关闭"));
        tb->addWidget(minB);
        tb->addWidget(maxB);
        tb->addWidget(closeB);
        connect(minB, &QAbstractButton::clicked, this, &QWidget::showMinimized);
        connect(maxB, &QAbstractButton::clicked, this, [this, maxB]() {
            if (isMaximized()) {
                showNormal();
                maxB->setText(QStringLiteral("□"));
            } else {
                showMaximized();
                maxB->setText(QStringLiteral("❐"));
            }
        });
        connect(closeB, &QAbstractButton::clicked, this, &QWidget::close);
    }
    m_winBar->adjustSize();

    m_stage = new StageArea(m_root);
    // 主画面必须拿到会话，否则鼠标点击、滚轮、键盘全都发不出去：
    // 以前只有全屏视图 setSession 过，窗口模式下点画面毫无反应，
    // 看起来就像"卡住了 / 延迟很大"。
    if (m_stage->view())
        m_stage->view()->setSession(m_session);
    connect(m_stage, &StageArea::startRequested, this, [this]() {
        // 连接面板选的是无线，舞台上的按钮就走无线：先 adb connect，再用 IP 起会话
        if (m_connectionsPage && m_connectionsPage->mode() == 1) {
            m_connectionsPage->startWirelessMirror();
            return;
        }
        const QString serial = m_connectionsPage ? m_connectionsPage->currentSerial() : QString();
        if (serial.isEmpty()) {
            notify(QStringLiteral("没有可用设备"), QStringLiteral("检查 USB 调试授权，或在「连接」面板选无线"), true);
            openDrawer(QStringLiteral("connect"));
            return;
        }
        startMirror(serial);
    });
    connect(m_stage, &StageArea::reconnectRequested, this, [this]() {
        refreshDevices(true);
        if (!m_serial.isEmpty())
            startMirror(m_serial);
    });
    // 画面点击的具体坐标一直只在 MirrorView 里算完就丢了，点歪了完全没线索。
    // 接到状态页日志里，出问题时能直接看到「点到哪、换算成哪个设备坐标」。
    if (m_stage->view()) {
        connect(m_stage->view(), &MirrorView::debugTouch, this, [this](const QString &text) {
            if (m_statusPage)
                m_statusPage->appendLog(text);
        });
        // 画面上的键盘输入按旧版 5.0 的规则上屏：ASCII 走 scrcpy 注键，中文走输入法插件广播
        connect(m_stage->view(), &MirrorView::textInputRequested, this, [this](const QString &text) {
            if (!m_session->isStreaming())
                return;
            ImeHelper::sendTextSmart(m_adb, m_session, m_serial, text,
                                     [this](bool ok, const QString &msg) {
                                         if (!ok)
                                             notify(QStringLiteral("文字上屏失败"), msg, true);
                                         else if (!msg.isEmpty())
                                             notify(msg);
                                     });
        });
    }

    m_rail = new RailBar(QString::fromLatin1(AppInfo::kVersion), m_root);
    m_rail->setFixedWidth(68);
    connect(m_rail, &RailBar::drawerRequested, this, [this](const QString &id) { toggleDrawer(id); });
    connect(m_rail, &RailBar::action, this, &MainWindow::handleAction);
    m_rail->setActiveDrawer(QString());

    m_hud = new HudDock(m_root);
    // 压在画面上的读数条不该抢走触摸：让它对鼠标透明，点在它上面也能操作手机
    m_hud->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_hud->hide();

    m_toast = new ToastHost(m_root);
    m_toast->setAttribute(Qt::WA_TransparentForMouseEvents, true);

    // 沉浸时的「退出沉浸」小条
    m_focusChip = new QWidget(m_root);
    auto *ch = new QHBoxLayout(m_focusChip);
    ch->setContentsMargins(0, 0, 0, 0);
    auto *chip = new QToolButton;
    chip->setObjectName("FocusChip");
    chip->setText(QStringLiteral("退出沉浸 · Esc"));
    chip->setCursor(Qt::PointingHandCursor);
    connect(chip, &QAbstractButton::clicked, this, &MainWindow::toggleImmersive);
    ch->addWidget(chip);
    m_focusChip->hide();

    m_grip = new QSizeGrip(m_root);

    m_titleBar->raise();

    m_rail->raise();
    m_toast->raise();
}

void MainWindow::handleStartupArgs(const QStringList &args)
{
    const int idx = args.indexOf(QStringLiteral("--open-drawer"));
    if (idx > 0 && idx + 1 < args.size()) {
        const QString id = args.at(idx + 1);
        QTimer::singleShot(500, this, [this, id]() { openDrawer(id); });
    }
    // 临时自测钩子：--test-drop <本地文件> 模拟资源管理器的拖入（向列表 viewport 发 DragEnter/Drop）
    const int tdi = args.indexOf(QStringLiteral("--test-drop"));
    if (tdi > 0 && tdi + 1 < args.size()) {
        const QString local = args.at(tdi + 1);
        QTimer::singleShot(5000, this, [this, local]() {
            if (!m_filesPage) {
                qWarning() << "test-drop: no files page";
                return;
            }
            auto *list = m_filesPage->findChild<QListWidget *>(QStringLiteral("FileGrid"));
            if (!list) {
                qWarning() << "test-drop: no list";
                return;
            }
            auto *md = new QMimeData;
            md->setUrls({QUrl::fromLocalFile(local)});
            const QPoint pos(200, 200);
            QDragEnterEvent enter(pos, Qt::CopyAction, md, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(list->viewport(), &enter);
            qWarning() << "test-drop viewport enter accepted=" << enter.isAccepted();
            QDropEvent drop(QPointF(pos), Qt::CopyAction, md, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(list->viewport(), &drop);
            qWarning() << "test-drop viewport drop accepted=" << drop.isAccepted();
            if (!drop.isAccepted()) {
                QDragEnterEvent enter2(pos, Qt::CopyAction, md, Qt::LeftButton, Qt::NoModifier);
                QCoreApplication::sendEvent(list, &enter2);
                qWarning() << "test-drop list enter accepted=" << enter2.isAccepted();
                QDropEvent drop2(QPointF(pos), Qt::CopyAction, md, Qt::LeftButton, Qt::NoModifier);
                QCoreApplication::sendEvent(list, &drop2);
                qWarning() << "test-drop list drop accepted=" << drop2.isAccepted();
            }
        });
    }
    // 免点击直接开始投屏：自动化验证时前台窗口抢不到焦点，点击注入并不可靠
    if (args.contains(QStringLiteral("--autostart"))) {
        QTimer::singleShot(1200, this, [this]() {
            if (!m_serial.isEmpty()) {
                startMirror(m_serial);
                return;
            }
            refreshDevices(true);
            QTimer::singleShot(2500, this, [this]() {
                if (!m_serial.isEmpty())
                    startMirror(m_serial);
            });
        });
    }
    // 免点击直接切到无线/有线面板：自动化验证时前台窗口抢不到焦点，点击注入并不可靠
    const int mi = args.indexOf(QStringLiteral("--drawer-mode"));
    if (mi > 0 && mi + 1 < args.size()) {
        const bool wifi = (args.at(mi + 1).compare(QStringLiteral("wifi"), Qt::CaseInsensitive) == 0);
        QTimer::singleShot(700, this, [this, wifi]() {
            openDrawer(QStringLiteral("connect"));   // 幂等：已创建时只负责显示
            QTimer::singleShot(400, this, [this, wifi]() {
                if (m_connectionsPage)
                    m_connectionsPage->setMode(wifi ? 1 : 0);
            });
        });
    }
    // 验证「投屏中改设置 → 提示并自动重建会话」：启动后投屏成功再等 4 秒模拟一次设置变更
    if (args.contains(QStringLiteral("--selftest-options"))) {
        connect(m_session, &ScrcpySession::started, this, [this]() {
            QTimer::singleShot(4000, this, [this]() { onOptionsChanged(); });
        });
    }
    // 投屏成功后自动发一条控制指令，用来分诊「控制通道通不通」和「触摸结构对不对」：
    //   back/home/key 之一 → 只验通道；touch → 验触摸报文
    const int ci = args.indexOf(QStringLiteral("--selftest-cmd"));
    if (ci > 0 && ci + 1 < args.size()) {
        const QString cmd = args.at(ci + 1);
        const int tx = (ci + 2 < args.size()) ? args.at(ci + 2).toInt() : 0;
        const int ty = (ci + 3 < args.size()) ? args.at(ci + 3).toInt() : 0;
        connect(m_session, &ScrcpySession::started, this, [this, cmd, tx, ty]() {
            QTimer::singleShot(3000, this, [this, cmd, tx, ty]() {
                if (cmd == QLatin1String("back")) {
                    m_session->sendKey(0, 4);
                    m_session->sendKey(1, 4);
                } else if (cmd == QLatin1String("home")) {
                    m_session->sendKey(0, 3);
                    m_session->sendKey(1, 3);
                } else if (cmd == QLatin1String("touch")) {
                    m_session->sendTouch(0, quint64(-1), tx, ty, 1.0f, 1);
                    QTimer::singleShot(60, this, [this, tx, ty]() { m_session->sendTouch(1, quint64(-1), tx, ty, 0.0f, 0); });
                } else if (cmd == QLatin1String("touch0")) {
                    m_session->sendTouch(0, 0, tx, ty, 1.0f, 1);
                    QTimer::singleShot(60, this, [this, tx, ty]() { m_session->sendTouch(1, 0, tx, ty, 0.0f, 0); });
                }
                if (m_statusPage)
                    m_statusPage->appendLog(QStringLiteral("自检：已发送控制指令 %1 %2 %3")
                                                .arg(cmd).arg(tx).arg(ty));
            });
        });
    }
}

void MainWindow::layoutChrome()
{
    if (!m_root)
        return;
    const QRect area = m_root->rect();
    const int top = 0;                  // 不再有标题栏，按钮浮在画面上
    // 换成系统标题栏时，标题栏已经吃掉一条高度，四周留白再收紧一点，把画面尽量让回来
    const int m = Settings::useSystemFrame() ? 6 : 12;
    const int railW = 68;

    if (m_titleBar)
        m_titleBar->setGeometry(0, 0, area.width(), 10);   // 只有 10px 的隐形拖拽带

    if (m_edge) {
        // 只有无边框模式需要自己画轮廓；有边框交给系统
        const bool borderless = !Settings::useSystemFrame();
        m_edge->setVisible(borderless && !m_immersive);
        if (borderless)
            m_edge->setGeometry(0, 0, area.width(), area.height());
        m_edge->raise();
    }

    if (m_winBar) {
        m_winBar->adjustSize();
        m_winBar->move(qMax(0, area.width() - m_winBar->width() - m), m);
        m_winBar->raise();
    }

    if (m_grip)
            m_grip->setGeometry(area.width() - 18, area.height() - 18, 16, 16);

    if (m_immersive) {
        m_stage->setGeometry(QRect(0, top, area.width(), area.height() - top));
        m_focusChip->adjustSize();
        m_focusChip->move(area.width() - m_focusChip->width() - 16, top + 16);
        m_toast->setGeometry(area.width() - 380, top + 16, 364, 200);
        return;
    }

    const bool right = Settings::sidebarRight();
    const int contentTop = top + m;
    const int contentH = area.height() - contentTop - m;

    const QRect railRect = right ? QRect(area.width() - m - railW, contentTop, railW, contentH)
                                 : QRect(m, contentTop, railW, contentH);
    m_rail->setGeometry(railRect);

    // 应用管理 / 文件管理：铺满可用宽度、不显示手机画面
    const bool wide = m_drawerOpen
                      && (m_drawerId == QLatin1String("apps") || m_drawerId == QLatin1String("files"));
    // 窗口能缩到很窄：抽屉宽度跟着可用空间收，别把画面挤成负宽度
    const int roomForDrawer = area.width() - railW - 3 * m - 150;
    int drawerW = qMin(360, qMax(220, roomForDrawer));
    int drawerX = right ? railRect.left() - drawerW : railRect.right() + 1;
    if (wide) {
        const int avail = area.width() - 2 * m - railW - m - 6;
        drawerW = qMax(200, qMin(avail, 1180));
        const int free = avail - drawerW;
        drawerX = right ? (m + qMax(0, free) / 2) : (railRect.right() + 1 + 6 + qMax(0, free) / 2);
    }
    // 底部读数条（HUD）已经挪进画面里，不再压着抽屉，抽屉保持整高
    const QRect drawerRect(drawerX, contentTop, drawerW, contentH);
    for (auto *d : m_drawers)
        d->setGeometry(drawerRect);
    // 宽页的页头工具很多，右上角还压着窗口按钮：给同步留出位置
    const int winInset = (wide && m_winBar) ? m_winBar->width() + 10 : 0;
    for (auto it = m_drawers.constBegin(); it != m_drawers.constEnd(); ++it)
        it.value()->setHeadRightInset(winInset);
    if (m_winBar && wide)
        m_winBar->raise();

    m_stage->setVisible(!wide);
    if (!wide) {
        const int stageLeft = right ? m : (m + railW + m + (m_drawerOpen ? drawerW : 0));
        const int stageRight = right ? (m + railW + m + (m_drawerOpen ? drawerW : 0)) : m;
        m_stage->setGeometry(QRect(stageLeft, top + 6,
                                   qMax(0, area.width() - stageLeft - stageRight),
                                   qMax(0, area.height() - top - 12)));
    }

    placeHud();

    m_focusChip->adjustSize();
    m_focusChip->move(qMax(m, area.width() - m_focusChip->width() - 16), top + 16);
    const int toastW = qMin(364, qMax(220, area.width() - 2 * m));
    m_toast->setGeometry(qMax(m, area.width() - toastW - 16), top + 16, toastW,
                         qMax(0, area.height() - top - 40));
}

void MainWindow::openDrawer(const QString &id)
{
    if (!m_drawers.contains(id)) {
        DrawerCard *card = nullptr;
        if (id == QLatin1String("connect")) {
            card = new DrawerCard(QStringLiteral("01"), QStringLiteral("连接 · 画质"), m_root);
            auto *sc = card->scrollBody();
            auto *inner = new QWidget;
            auto *v = new QVBoxLayout(inner);
            v->setContentsMargins(0, 0, 0, 0);
            v->setSpacing(0);
            m_connectionsPage = new ConnectionsPage(m_adb, inner);
            connect(m_connectionsPage, &ConnectionsPage::startMirrorRequested, this,
                    [this](const QString &serial) { startMirror(serial); });
            connect(m_connectionsPage, &ConnectionsPage::message, this,
                    [this](const QString &t, bool e) { notify(t, QString(), e); });
            connect(m_connectionsPage, &ConnectionsPage::optionsChanged, this,
                    &MainWindow::onOptionsChanged);
            // 「开始投屏」条常驻抽屉底部，只占按钮 + 一行小字的高度
            if (QWidget *footer = m_connectionsPage->footerBar())
                card->setBottomBar(footer);
            // 面板里切 USB / 无线，舞台待机占位的按钮文案跟着变，避免「面板选无线、按钮写 USB」
            connect(m_connectionsPage, &ConnectionsPage::modeChanged, this, [this](int mode) {
                if (m_stage)
                    m_stage->setStartMode(mode == 1);
            });
            if (m_stage)
                m_stage->setStartMode(m_connectionsPage->mode() == 1);
            v->addWidget(m_connectionsPage);
            sc->setWidget(inner);
            // 内容比视口高一点时，Qt 会因为某个输入框拿到焦点而自动滚下去，
            // 结果一打开抽屉卡片顶端就被裁掉一截，看着像有块空白压在上面。这里强制回到顶部。
            sc->verticalScrollBar()->setValue(0);
            QTimer::singleShot(0, sc, [sc]() { sc->verticalScrollBar()->setValue(0); });
            QTimer::singleShot(160, sc, [sc]() { sc->verticalScrollBar()->setValue(0); });
        } else if (id == QLatin1String("control")) {
            card = new DrawerCard(QStringLiteral("02"), QStringLiteral("控制 · 文本"), m_root);
            auto *sc = card->scrollBody();
            auto *inner = new QWidget;
            auto *v = new QVBoxLayout(inner);
            v->setContentsMargins(0, 0, 0, 8);
            v->setSpacing(0);
            m_controlPage = new ControlPanel(m_adb, m_session, inner);
            connect(m_controlPage, &ControlPanel::message, this,
                    [this](const QString &t, bool e) { notify(t, QString(), e); });
            connect(m_controlPage, &ControlPanel::viewRotateRequested, this, [this](int deg) {
                m_viewRotation = deg;
                m_stage->view()->setViewRotation(deg);
                if (m_fullView)
                    m_fullView->setViewRotation(deg);
            });
            connect(m_controlPage, &ControlPanel::viewMirrorChanged, this, [this](bool on) {
                m_viewMirrored = on;
                m_stage->view()->setViewMirrored(on);
                if (m_fullView)
                    m_fullView->setViewMirrored(on);
            });
            connect(m_controlPage, &ControlPanel::pcShotRequested, this, &MainWindow::takeScreenshot);
            v->addWidget(m_controlPage);
            sc->setWidget(inner);
            // 文字输入框和剪贴板双向键常驻抽屉底部
            if (QWidget *cfooter = m_controlPage->footerBar())
                card->setBottomBar(cfooter);
            if (!m_serial.isEmpty())
                m_controlPage->setSerial(m_serial);
        } else if (id == QLatin1String("apps")) {
            card = new DrawerCard(QStringLiteral("05"), QStringLiteral("应用管理"), m_root);
            auto *sc = card->scrollBody();
            m_appsPage = new AppsPage(m_adb, sc);
            connect(m_appsPage, &AppsPage::message, this, [this](const QString &t, bool e) {
                if (e)
                    notify(t, QString(), true);
            });
            sc->setWidget(m_appsPage);
            if (!m_serial.isEmpty())
                m_appsPage->setSerial(m_serial);
            {
                // 排序 + 查看样式（列表 / 大图标）
                auto *tools = card->tools();
                auto *installBtn = new QToolButton;
                installBtn->setObjectName(QStringLiteral("MiniTool"));
                installBtn->setText(QStringLiteral("安装 APK"));
                installBtn->setToolTip(QStringLiteral("选一个本地 .apk，推送到手机并安装"));
                installBtn->setCursor(Qt::PointingHandCursor);
                connect(installBtn, &QToolButton::clicked, this, [this]() { m_appsPage->installApk(); });
                tools->addWidget(installBtn);
                auto *refreshAppsBtn = new QToolButton;
                refreshAppsBtn->setObjectName(QStringLiteral("MiniTool"));
                refreshAppsBtn->setText(QStringLiteral("刷新"));
                refreshAppsBtn->setToolTip(QStringLiteral("重新读取应用列表"));
                refreshAppsBtn->setCursor(Qt::PointingHandCursor);
                connect(refreshAppsBtn, &QToolButton::clicked, this, [this]() { m_appsPage->refresh(); });
                tools->addWidget(refreshAppsBtn);
                auto *sortBox = new QComboBox;
                sortBox->setObjectName(QStringLiteral("MiniCombo"));
                sortBox->addItems({QStringLiteral("名称"), QStringLiteral("版本"), QStringLiteral("来源")});
                sortBox->setToolTip(QStringLiteral("排序依据"));
                auto *orderBtn = new QToolButton;
                orderBtn->setObjectName(QStringLiteral("MiniTool"));
                orderBtn->setText(QStringLiteral("↑"));
                orderBtn->setToolTip(QStringLiteral("升序 / 降序"));
                auto *viewBtn = new QToolButton;
                viewBtn->setObjectName(QStringLiteral("MiniTool"));
                viewBtn->setText(QStringLiteral("列表"));
                viewBtn->setToolTip(QStringLiteral("切换列表 / 大图标"));
                tools->addWidget(sortBox);
                tools->addWidget(orderBtn);
                tools->addWidget(viewBtn);

                struct SortState { int key = 0; bool asc = true; int view = 0; };
                auto st = std::make_shared<SortState>();
                auto apply = [this, st, sortBox, orderBtn, viewBtn]() {
                    st->key = sortBox->currentIndex();
                    m_appsPage->setSortKey(st->key, st->asc);
                    m_appsPage->setViewMode(st->view);
                    orderBtn->setText(st->asc ? QStringLiteral("↑") : QStringLiteral("↓"));
                    viewBtn->setText(st->view == 0 ? QStringLiteral("列表") : QStringLiteral("大图标"));
                };
                connect(sortBox, &QComboBox::currentIndexChanged, this, [apply](int) { apply(); });
                connect(orderBtn, &QToolButton::clicked, this, [this, st, apply]() {
                    st->asc = !st->asc;
                    apply();
                });
                connect(viewBtn, &QToolButton::clicked, this, [this, st, apply]() {
                    st->view = st->view == 0 ? 1 : 0;
                    apply();
                });
                apply();
            }
            // 300px 抽屉里放不下四列：藏掉「类型」，版本列固定窄宽
            if (auto *t = m_appsPage->findChild<QTableWidget *>()) {
                auto *h = t->horizontalHeader();
                h->setMinimumSectionSize(24);
                h->setSectionResizeMode(0, QHeaderView::Fixed);
                h->resizeSection(0, 30);
                h->setSectionResizeMode(1, QHeaderView::Stretch);
                h->setSectionResizeMode(2, QHeaderView::Fixed);
                h->resizeSection(2, 96);
                h->setSectionResizeMode(3, QHeaderView::Fixed);
                h->resizeSection(3, 92);
                t->verticalHeader()->setDefaultSectionSize(42);
            }
        } else if (id == QLatin1String("files")) {
            card = new DrawerCard(QStringLiteral("06"), QStringLiteral("文件管理"), m_root);
            auto *sc = card->scrollBody();
            m_filesPage = new FilesPage(m_adb, sc);
            connect(m_filesPage, &FilesPage::message, this, [this](const QString &t, bool e) {
                if (e)
                    notify(t, QString(), true);
            });
            sc->setWidget(m_filesPage);
            if (!m_serial.isEmpty())
                m_filesPage->setSerial(m_serial);
            {
                auto *tools = card->tools();
                auto mkTool = [this, tools](const QString &text, const QString &tip, auto fn) {
                    auto *b = new QToolButton;
                    b->setObjectName(QStringLiteral("MiniTool"));
                    b->setText(text);
                    b->setToolTip(tip);
                    b->setCursor(Qt::PointingHandCursor);
                    connect(b, &QToolButton::clicked, this, fn);
                    tools->addWidget(b);
                    return b;
                };
                mkTool(QStringLiteral("↑ 上一级"), QStringLiteral("返回上级目录"), [this]() { m_filesPage->goUp(); });
                mkTool(QStringLiteral("＋ 新建文件夹"), QStringLiteral("在当前目录新建文件夹"), [this]() { m_filesPage->makeDir(); });
                mkTool(QStringLiteral("上传文件"), QStringLiteral("把电脑上的文件推送到当前目录"), [this]() { m_filesPage->upload(); });
                mkTool(QStringLiteral("刷新"), QStringLiteral("重新读取当前目录"), [this]() { m_filesPage->refresh(); });
                auto *sortBox = new QComboBox;
                sortBox->setObjectName(QStringLiteral("MiniCombo"));
                sortBox->addItems({QStringLiteral("名称"), QStringLiteral("大小"), QStringLiteral("类型")});
                sortBox->setToolTip(QStringLiteral("排序依据"));
                auto *orderBtn = new QToolButton;
                orderBtn->setObjectName(QStringLiteral("MiniTool"));
                orderBtn->setText(QStringLiteral("↑"));
                orderBtn->setToolTip(QStringLiteral("升序 / 降序"));
                auto *viewBtn = new QToolButton;
                viewBtn->setObjectName(QStringLiteral("MiniTool"));
                viewBtn->setText(QStringLiteral("列表"));
                viewBtn->setToolTip(QStringLiteral("切换列表 / 大图标"));
                tools->addWidget(sortBox);
                tools->addWidget(orderBtn);
                tools->addWidget(viewBtn);

                struct SortState { int key = 0; bool asc = true; int view = 0; };
                auto st = std::make_shared<SortState>();
                auto apply = [this, st, sortBox, orderBtn, viewBtn]() {
                    st->key = sortBox->currentIndex();
                    m_filesPage->setSortKey(st->key, st->asc);
                    m_filesPage->setViewMode(st->view);
                    orderBtn->setText(st->asc ? QStringLiteral("↑") : QStringLiteral("↓"));
                    viewBtn->setText(st->view == 0 ? QStringLiteral("列表") : QStringLiteral("大图标"));
                };
                connect(sortBox, &QComboBox::currentIndexChanged, this, [apply](int) { apply(); });
                connect(orderBtn, &QToolButton::clicked, this, [this, st, apply]() {
                    st->asc = !st->asc;
                    apply();
                });
                connect(viewBtn, &QToolButton::clicked, this, [this, st, apply]() {
                    st->view = st->view == 0 ? 1 : 0;
                    apply();
                });
                apply();
            }
            if (auto *t = m_filesPage->findChild<QTableWidget *>()) {
                auto *h = t->horizontalHeader();
                h->setMinimumSectionSize(24);
                h->setSectionResizeMode(0, QHeaderView::Fixed);
                h->resizeSection(0, 30);
                h->setSectionResizeMode(1, QHeaderView::Stretch);
                h->setSectionResizeMode(2, QHeaderView::Fixed);
                h->resizeSection(2, 100);
                h->setSectionResizeMode(3, QHeaderView::Fixed);
                h->resizeSection(3, 110);
                t->verticalHeader()->setDefaultSectionSize(42);
            }
        } else if (id == QLatin1String("status")) {
            card = new DrawerCard(QStringLiteral("03"), QStringLiteral("状态 · 日志"), m_root);
            m_statusPage = new StatusPage(m_adb, m_session, card);
            card->body()->addWidget(m_statusPage, 1);
            if (!m_serial.isEmpty())
                m_statusPage->setSerial(m_serial);
        } else if (id == QLatin1String("appearance")) {
            card = new DrawerCard(QStringLiteral("04"), QStringLiteral("页面设置"), m_root);
            auto *sc = card->scrollBody();
            auto *inner = new QWidget;
            auto *v = new QVBoxLayout(inner);
            v->setContentsMargins(0, 0, 0, 8);
            v->setSpacing(0);
            m_settingsPage = new SettingsPage(inner);
            connect(m_settingsPage, &SettingsPage::themeChanged, this, [this](const QString &) {
                m_rail->refreshIcons();
                layoutChrome();
                refreshHud();
                for (auto *d : m_drawers)
                    d->update();
            });
            connect(m_settingsPage, &SettingsPage::logVisibilityChanged, this, [this](bool) {
                layoutChrome();
            });
            connect(m_settingsPage, &SettingsPage::hotkeysChanged, this, &MainWindow::updateHotkeys);
            v->addWidget(m_settingsPage);
            sc->setWidget(inner);
        }
        if (!card)
            return;
        card->hide();
        m_drawers.insert(id, card);
        // 底部读数条早已移进画面里，这里不再给它留空，否则按钮上方会多出一整条空白
        card->body()->setContentsMargins(14, 12, 14, 2);
    }

    for (auto it = m_drawers.constBegin(); it != m_drawers.constEnd(); ++it)
        it.value()->setVisible(it.key() == id);

    m_drawerId = id;
    m_drawerOpen = true;
    m_collapsed = false;
    m_rail->setActiveDrawer(id);
    m_rail->setCollapseChecked(false);
    m_drawers.value(id)->raise();
    layoutChrome();
    refreshHud();
}

void MainWindow::closeDrawer()
{
    m_drawerOpen = false;
    m_drawerId.clear();
    for (auto *d : m_drawers)
        d->hide();
    m_rail->setActiveDrawer(QString());
    layoutChrome();
    refreshHud();
}

void MainWindow::toggleDrawer(const QString &id)
{
    if (m_drawerOpen && m_drawerId == id)
        closeDrawer();
    else
        openDrawer(id);
}

void MainWindow::handleAction(const QString &act)
{
    if (act == QLatin1String("stop")) {
        stopMirror();
    } else if (act == QLatin1String("stopserver")) {
        stopService();
    } else if (act == QLatin1String("shot")) {
        takeScreenshot();
    } else if (act == QLatin1String("record")) {
        toggleRecording();
    } else if (act == QLatin1String("focus")) {
        toggleImmersive();
    } else if (act == QLatin1String("collapse")) {
        setCollapsed(!m_collapsed);
    } else if (act == QLatin1String("fullscreen")) {
        toggleFullscreen();
    } else if (act == QLatin1String("mute")) {
        if (m_serial.isEmpty()) {
            notify(QStringLiteral("还没连接设备"), QString(), true);
            return;
        }
        if (m_session && m_session->isAudioPlaying()) {
            // 正在转发音频时，静音键控制电脑端播放。不能复用 m_soundOff：
            // pc（仅电脑）模式下它投屏一开始就是 true（表示手机已静音），
            // 而电脑端播放器此时是不静音的，复用会导致「开机第一次按→已恢复」的反向提示
            m_audioMuted = !m_audioMuted;
            m_session->setAudioMuted(m_audioMuted);
            notify(m_audioMuted ? QStringLiteral("电脑声音已静音") : QStringLiteral("电脑声音已恢复"));
            refreshHud();
            return;
        }
        m_soundOff = !m_soundOff;
        m_adb->shell(m_serial, QStringLiteral("input keyevent 164"), [this](bool ok, const QByteArray &, const QByteArray &) {
            notify(ok ? (m_soundOff ? QStringLiteral("手机已静音") : QStringLiteral("手机已恢复有声"))
                      : QStringLiteral("静音切换失败"), QString(), !ok);
            refreshHud();
        });
    } else if (act == QLatin1String("guide")) {
        if (!m_guide)
            m_guide = new GuideDialog(m_root);
        m_guide->showCentered(m_root);
    } else if (act == QLatin1String("settings")) {
        toggleDrawer(QStringLiteral("appearance"));
    }
}

void MainWindow::startMirror(const QString &serial)
{
    if (serial.isEmpty())
        return;
    // 先同步把上一次异常退出残留的恢复目标（原输入法/原息屏时间）写回手机，
    // 再进入本次会话的快照——否则可能把上次被改大的值当成「原值」再存一遍
    ImeHelper::restoreBlocking(serial);
    DeviceGuard::restoreScreenTimeoutBlocking(serial);
    applyDevice(serial);

    // 摄像头模式与按屏幕镜像共用同一套 socket，凭 server 参数切换
    SessionOptions opt;
    opt.serial = serial;
    opt.maxSize = Settings::maxSize();
    opt.bitRate = Settings::bitRate();
    opt.maxFps = Settings::maxFps();
    opt.stayAwake = Settings::stayAwake();
    opt.showTouches = Settings::showTouches();
    opt.turnScreenOff = Settings::turnScreenOff();
    opt.videoSource = Settings::videoSource();
    opt.audioMode = Settings::audioMode();
    opt.audio = (opt.audioMode != QLatin1String("phone"));

    m_stage->setIdle(true);
    m_stage->setConnecting(true);
    m_stage->setOffline(false);
    m_rail->setState(QStringLiteral("连接中"), linkKind());
    m_session->start(opt);
    refreshHud();
}

void MainWindow::stopMirror()
{
    if (m_recordState != RecordState::Idle)
        finishRecording(false);
    if (m_session->state() == ScrcpySession::Idle) {
        notify(QStringLiteral("当前没有在投屏"));
        return;
    }
    m_session->stop();
}

void MainWindow::stopService()
{
    m_session->stop();
    QThread::msleep(120);
    quitApp();
}

void MainWindow::takeScreenshot()
{
    // 画面现在只存在于 GPU 纹理里，直接从控件读回一张位图即可
    QImage img;
    if (m_stage->view())
        img = m_stage->view()->grab().toImage();
    if (img.isNull()) {
        notify(QStringLiteral("还没有画面"), QStringLiteral("先开始投屏再截屏"), true);
        return;
    }
    // 电脑截屏：默认存到「此电脑 → 图片」文件夹，存完自动用系统看图程序打开
    QString dir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (dir.isEmpty())
        dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    QDir().mkpath(dir);
    const QString path = dir + QStringLiteral("/shot_")
                       + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss") + QStringLiteral(".png");
    if (img.save(path)) {
        QApplication::clipboard()->setText(path);
        notify(QStringLiteral("已保存截图"), path);
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    } else {
        notify(QStringLiteral("截图保存失败"), path, true);
    }
}

void MainWindow::toggleRecording()
{
    if (m_recordState == RecordState::Countdown) {
        if (m_recordCountTimer)
            m_recordCountTimer->stop();
        m_recordState = RecordState::Idle;
        if (m_rail) {
            m_rail->setActionLabel(QStringLiteral("record"), QStringLiteral("录屏"), false);
            m_rail->setActionSubLabel(QStringLiteral("record"), QString());
        }
        notify(QStringLiteral("已取消录屏"));
        return;
    }
    if (m_recordState == RecordState::Recording) {
        finishRecording(true);
        return;
    }
    if (m_recordState == RecordState::Finishing)
        return;

    MirrorView *view = m_fullView ? m_fullView : (m_stage ? m_stage->view() : nullptr);
    if (!view || !m_session || !m_session->isStreaming()) {
        notify(QStringLiteral("还没有画面"), QStringLiteral("先开始投屏再录屏"), true);
        return;
    }
    if (view->grab().toImage().isNull()) {
        notify(QStringLiteral("还没有画面"), QStringLiteral("先开始投屏再录屏"), true);
        return;
    }

    m_recordState = RecordState::Countdown;
    m_recordCount = 5;
    if (m_rail)
        m_rail->setActionLabel(QStringLiteral("record"), QStringLiteral("%1s").arg(m_recordCount), true);
    if (Settings::audioMode() == QLatin1String("phone")) {
        notify(QStringLiteral("录屏将没有声音"),
               QStringLiteral("当前声音输出为「仅手机」，如需录进声音请在「连接 → 声音输出」选择「仅电脑」或「手机+电脑」"), true);
    } else {
        notify(QStringLiteral("5 秒后开始录屏"), QStringLiteral("再次点击「录屏」可取消，录制中再点一次结束保存"));
    }

    if (!m_recordCountTimer) {
        m_recordCountTimer = new QTimer(this);
        m_recordCountTimer->setInterval(1000);
        connect(m_recordCountTimer, &QTimer::timeout, this, [this]() {
            if (m_recordState != RecordState::Countdown)
                return;
            --m_recordCount;
            if (m_recordCount > 0) {
                if (m_rail)
                    m_rail->setActionLabel(QStringLiteral("record"),
                                           QStringLiteral("%1s").arg(m_recordCount), true);
                return;
            }
            m_recordCountTimer->stop();
            beginRecording();
        });
    }
    m_recordCountTimer->start();
}

void MainWindow::beginRecording()
{
    MirrorView *view = m_fullView ? m_fullView : (m_stage ? m_stage->view() : nullptr);
    if (!view) {
        m_recordState = RecordState::Idle;
        if (m_rail)
            m_rail->setActionLabel(QStringLiteral("record"), QStringLiteral("录屏"), false);
        return;
    }
    QImage first = view->grab().toImage();
    if (first.isNull()) {
        m_recordState = RecordState::Idle;
        if (m_rail)
            m_rail->setActionLabel(QStringLiteral("record"), QStringLiteral("录屏"), false);
        notify(QStringLiteral("录屏启动失败"), QStringLiteral("没有读到画面"), true);
        return;
    }

    // 录屏保存到「此电脑 → 视频」；没有视频目录时退回文档目录
    QString dir = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    if (dir.isEmpty())
        dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (dir.isEmpty())
        dir = QDir::homePath();
    QDir().mkpath(dir);
    m_recordPath = dir + QStringLiteral("/录屏_")
                 + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"))
                 + QStringLiteral(".avi");

    delete m_recorder;
    m_recorder = new ScreenRecorder;
    const bool withAudio = Settings::audioMode() != QLatin1String("phone")
                           && m_session && m_session->isStreaming();
    if (!m_recorder->start(m_recordPath, first.width(), first.height(), 20, withAudio)) {
        delete m_recorder;
        m_recorder = nullptr;
        m_recordState = RecordState::Idle;
        if (m_rail)
            m_rail->setActionLabel(QStringLiteral("record"), QStringLiteral("录屏"), false);
        notify(QStringLiteral("录屏启动失败"), QStringLiteral("无法创建文件：%1").arg(m_recordPath), true);
        return;
    }
    m_recorder->addFrame(first);

    m_recordState = RecordState::Recording;
    m_recordSeconds = 0;
    if (m_rail) {
        m_rail->setActionLabel(QStringLiteral("record"), QStringLiteral("录屏中"), true);
        m_rail->setActionSubLabel(QStringLiteral("record"), QStringLiteral("00:00"));
    }
    if (!m_recordClockTimer) {
        m_recordClockTimer = new QTimer(this);
        m_recordClockTimer->setInterval(1000);
        connect(m_recordClockTimer, &QTimer::timeout, this, [this]() {
            if (m_recordState != RecordState::Recording)
                return;
            ++m_recordSeconds;
            if (m_rail)
                m_rail->setActionSubLabel(QStringLiteral("record"),
                    QStringLiteral("%1:%2").arg(m_recordSeconds / 60, 2, 10, QLatin1Char('0')).arg(m_recordSeconds % 60, 2, 10, QLatin1Char('0')));
        });
    }
    m_recordClockTimer->start();
    notify(QStringLiteral("开始录屏"),
           withAudio ? QStringLiteral("正在同步录制电脑播放的声音；再次点击结束并保存")
                     : QStringLiteral("当前未录入声音；再次点击「停止录屏」结束并保存"));

    if (!m_recordFrameTimer) {
        m_recordFrameTimer = new QTimer(this);
        m_recordFrameTimer->setInterval(50);
        connect(m_recordFrameTimer, &QTimer::timeout, this, &MainWindow::captureRecordFrame);
    }
    m_recordFrameTimer->start();
}

void MainWindow::captureRecordFrame()
{
    if (m_recordState != RecordState::Recording || !m_recorder)
        return;
    MirrorView *view = m_fullView ? m_fullView : (m_stage ? m_stage->view() : nullptr);
    if (!view)
        return;
    const QImage img = view->grab().toImage();
    if (!img.isNull())
        m_recorder->addFrame(img);
}

void MainWindow::finishRecording(bool openFolder)
{
    if (m_recordState != RecordState::Recording)
        return;
    m_recordState = RecordState::Finishing;
    if (m_recordFrameTimer)
        m_recordFrameTimer->stop();
    if (m_recordClockTimer)
        m_recordClockTimer->stop();
    if (m_rail) {
        m_rail->setActionLabel(QStringLiteral("record"), QStringLiteral("录屏完成"), true);
        m_rail->setActionSubLabel(QStringLiteral("record"), QString());
    }

    const QString path = m_recordPath;
    bool ok = false;
    if (m_recorder) {
        ok = m_recorder->stop();
        delete m_recorder;
        m_recorder = nullptr;
    }
    m_recordState = RecordState::Idle;

    if (ok) {
        notify(QStringLiteral("录屏已保存"), path);
        if (openFolder) {
            // 打开资源管理器并定位到录屏文件
            QProcess::startDetached(QStringLiteral("explorer.exe"),
                                    {QStringLiteral("/select,"), QDir::toNativeSeparators(path)});
        }
    } else {
        notify(QStringLiteral("录屏保存失败"), path, true);
    }

    QTimer::singleShot(1600, this, [this]() {
        if (m_recordState == RecordState::Idle && m_rail)
            m_rail->setActionLabel(QStringLiteral("record"), QStringLiteral("录屏"), false);
    });
}

void MainWindow::applyDevice(const QString &serial)
{
    m_serial = serial;
    Settings::setLastSerial(serial);
    m_rail->setState(linkText(), linkKind());
    if (m_connectionsPage)
        m_connectionsPage->setSerial(serial);
    if (m_controlPage)
        m_controlPage->setSerial(serial);
    if (m_statusPage)
        m_statusPage->setSerial(serial);
    if (m_appsPage)
        m_appsPage->setSerial(serial);
    if (m_filesPage)
        m_filesPage->setSerial(serial);
    // 上次异常退出没来得及恢复的输入法/息屏时间，设备一露面就补回来
    ImeHelper::restore(m_adb, serial, nullptr);
    DeviceGuard::restoreScreenTimeout(m_adb, serial, nullptr);
    if (m_controlPage)
        m_controlPage->refreshImeState();
    refreshHud();
}

void MainWindow::onOptionsChanged()
{
    // 没在投屏就不用管：这些值下次开始投屏时自然会带上
    if (!m_session || !m_session->isStreaming())
        return;
    if (!m_optionsTimer) {
        m_optionsTimer = new QTimer(this);
        m_optionsTimer->setSingleShot(true);
        m_optionsTimer->setInterval(700);
        connect(m_optionsTimer, &QTimer::timeout, this, &MainWindow::reconnectForOptions);
    }
    // 连着改分辨率、帧率、码率时合并成一次重连，别来回闪画面
    m_optionsTimer->start();
}

void MainWindow::reconnectForOptions()
{
    if (!m_session || !m_session->isStreaming() || m_serial.isEmpty())
        return;
    const QString serial = m_serial;
    notify(QStringLiteral("设置已更新"), QStringLiteral("正在重新建立投屏连接以生效"));
    if (m_statusPage)
        m_statusPage->appendLog(QStringLiteral("设置变更，正在重新建立投屏"));
    m_session->stop();
    QTimer::singleShot(500, this, [this, serial]() { startMirror(serial); });
}

void MainWindow::refreshDevices(bool manual)
{
    m_adb->listDevices([this, manual](const QList<AdbManager::Device> &devices, bool ok, const QString &err) {
        if (!ok) {
            m_rail->setState(QStringLiteral("adb 异常"), 0);
            if (manual)
                notify(QStringLiteral("adb 执行失败"), err, true);
            return;
        }
        const QString want = m_serial.isEmpty() ? Settings::lastSerial() : m_serial;
        QString pick;
        for (const AdbManager::Device &d : devices) {
            if (d.state != QLatin1String("device"))
                continue;
            if (d.serial == want) {
                pick = want;
                break;
            }
            if (pick.isEmpty())
                pick = d.serial;
        }
        if (pick.isEmpty()) {
            if (!m_session->isStreaming())
                m_rail->setState(QStringLiteral("未连接"), 0);
            if (manual)
                notify(QStringLiteral("未检测到设备"), QStringLiteral("检查 USB 调试授权"), true);
            return;
        }
        if (pick != m_serial)
            applyDevice(pick);
        else if (!m_session->isStreaming())
            m_rail->setState(linkText(), linkKind());
    });
}

QString MainWindow::linkText() const
{
    // 「连着 USB 线」不等于「连上了投屏」：没在投屏就该说未连接，
    // 否则待机时显示「有线」，用户会以为已经在投了。
    if (!m_session || !m_session->isStreaming())
        return QStringLiteral("未连接");
    return m_serial.contains(QStringLiteral(":")) ? QStringLiteral("无线连接") : QStringLiteral("有线连接");
}

int MainWindow::linkKind() const
{
    if (!m_session || !m_session->isStreaming())
        return 0;
    return m_serial.contains(QStringLiteral(":")) ? 2 : 1;
}

void MainWindow::refreshHud()
{
    if (!m_hud)
        return;
    const bool on = m_session->isStreaming();
    const QString live = on ? QStringLiteral("投屏中") : QStringLiteral("待机");

    // 真帧率：拿两次刷新之间的帧数差算，不再写死 60（设成 120 时读数一直是 60，很误导）
    int fpsNow = 0;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (on) {
        const int frames = m_session->frameCount();
        if (m_hudLastMs > 0 && nowMs > m_hudLastMs && frames >= m_hudLastFrames) {
            fpsNow = qRound((frames - m_hudLastFrames) * 1000.0 / double(nowMs - m_hudLastMs));
        }
        if (fpsNow <= 0)
            fpsNow = m_session->maxFps();   // 第一轮还没差值，先按设定上限显示
        m_hudLastFrames = frames;
        m_hudLastMs = nowMs;
    } else {
        m_hudLastFrames = 0;
        m_hudLastMs = 0;
    }
    // 画面底部只保留「投屏中」三个字；其余状态全部在「状态 · 日志」实时指标里显示
    m_hud->setInfo(live, QString(), QString(), QString(), QString(), QString());
    if (m_statusPage)
        m_statusPage->setMirrorStatus(m_soundOff, m_viewMirrored, m_viewRotation);
    // 文本长度会变（分辨率、序列号、旋转），重新贴合一次位置
    placeHud();
}

void MainWindow::placeHud()
{
    if (!m_hud || !m_stage)
        return;
    // 只有真在投屏、画面露着的时候才有必要显示；待机/宽页/沉浸都收起来
    const bool live = m_session && m_session->isStreaming();
    if (m_immersive || !live || !m_stage->isVisible()) {
        m_hud->hide();
        return;
    }
    const QRect sr = m_stage->geometry();
    const QSize hs = m_hud->sizeHint();
    const int pad = 12;
    // 窗口可以缩得很窄，读数条不能撑出画面
    const int availW = qMax(60, sr.width() - pad * 2);
    const int w = qMin(hs.width(), availW);
    const int h = qMax(24, hs.height());
    // 贴工具轨那一侧：状态栏在左就靠画面左，挪到右侧就跟着靠画面右；垂直贴画面底
    const int x = Settings::sidebarRight() ? (sr.right() - w - pad) : (sr.left() + pad);
    const QRect g(qMax(sr.left(), x), sr.bottom() - h - 8, w, h);
    // 每 900 ms 的定时刷新里，位置/文本没变就别反复 setGeometry/show/raise：
    // 这些调用会碰合成器重排，是「安静画面也有周期性小抖动」的隐性来源之一
    if (m_hud->geometry() != g)
        m_hud->setGeometry(g);
    if (!m_hud->isVisible()) {
        m_hud->show();
        m_hud->raise();
    }
}

void MainWindow::toggleImmersive()
{
    m_immersive = !m_immersive;
    m_rail->setImmersiveChecked(m_immersive);
    m_rail->setVisible(!m_immersive);
    m_focusChip->setVisible(m_immersive);
    if (m_immersive) {
        for (auto *d : m_drawers)
            d->hide();
    } else if (m_drawerOpen) {
        m_drawers.value(m_drawerId)->show();
    }
    layoutChrome();
    if (m_immersive)
        notify(QStringLiteral("已进入沉浸"), QStringLiteral("Esc 退出"));
}

void MainWindow::setCollapsed(bool on)
{
    m_collapsed = on;
    m_rail->setCollapseChecked(on);
    if (on) {
        closeDrawer();
        notify(QStringLiteral("已折叠抽屉"), QStringLiteral("再点一次「折叠」展开"));
    } else {
        notify(QStringLiteral("已展开抽屉"), QStringLiteral("点任一入口打开对应面板"));
    }
}

// ---------- 全屏 ----------
void MainWindow::toggleFullscreen()
{
    if (m_fullWindow)
        exitFullscreen();
    else
        enterFullscreen();
}

void MainWindow::enterFullscreen()
{
    if (m_fullWindow)
        return;
    if (!m_session->isStreaming()) {
        if (m_rail)
            m_rail->setFullscreenChecked(false);
        notify(QStringLiteral("还没有画面"), QStringLiteral("先开始投屏，再进全屏"), true);
        return;
    }
    if (m_rail)
        m_rail->setFullscreenChecked(true);
    m_fullWindow = new QWidget(nullptr, Qt::Window);
    m_fullWindow->setWindowTitle(QStringLiteral("scrcpy 全屏"));
    m_fullWindow->setStyleSheet("background:#05070a;");
    auto *lay = new QVBoxLayout(m_fullWindow);
    lay->setContentsMargins(0, 0, 0, 0);

    m_fullView = new MirrorView(m_fullWindow);
    m_fullView->setSession(m_session);
    connect(m_fullView, &MirrorView::textInputRequested, this, [this](const QString &text) {
        if (!m_session->isStreaming())
            return;
        ImeHelper::sendTextSmart(m_adb, m_session, m_serial, text,
                                 [this](bool ok, const QString &msg) {
                                     if (!ok)
                                         notify(QStringLiteral("文字上屏失败"), msg, true);
                                     else if (!msg.isEmpty())
                                         notify(msg);
                                 });
    });
    m_fullView->setVideoSize(QSize(m_session->videoWidth(), m_session->videoHeight()));
    m_fullView->setViewRotation(m_viewRotation);
    m_fullView->setViewMirrored(m_viewMirrored);
    if (m_nv12Frame)
        m_fullView->setNv12(m_nv12Frame);
    lay->addWidget(m_fullView);

    auto *esc = new QShortcut(QKeySequence(Qt::Key_Escape), m_fullWindow);
    connect(esc, &QShortcut::activated, this, &MainWindow::exitFullscreen);

    buildFullscreenDock();
    // 画面控件会吃掉鼠标事件，必须自己装过滤器，否则浮条收起后再也唤不出来
    for (auto *w : m_fullWindow->findChildren<QWidget *>())
        w->installEventFilter(this);

    m_fullWindow->showFullScreen();
    if (m_fullDock) {
        m_fullDock->adjustSize();
        placeFullDock();
        m_fullDock->raise();
    }
    m_fullView->setFocus();
}

void MainWindow::buildFullscreenDock()
{
    auto *dock = new DragPanel(m_fullWindow);
    dock->setObjectName("FsDock");
    const double k = fsDockScale();
    dock->setFixedWidth(int(216 * k));
    const QString accent = Theme::accent().name();
    dock->setStyleSheet(QStringLiteral("QLabel#FsTitle{font-size:%1px;}"
                                       "QPushButton#FsKey{font-size:%2px;}"
                                       "QPushButton#FsPrimary,QPushButton#FsDanger{font-size:%3px;}"
                                       "QPushButton#FsPrimary{background:%4;color:#12140f;"
                                       "border:none;border-radius:8px;font-weight:600;"
                                       "text-align:center;padding:0 6px;}"
                                       "QPushButton#FsPrimary:hover{background:%5;}"
                                       "QPushButton#FsDanger{background:#3a1c1c;color:#ffd9d9;"
                                       "border:1px solid #6d2b2b;border-radius:8px;padding:0 6px;}"
                                       "QPushButton#FsDanger:hover{background:#4a2323;}"
                                       "QLineEdit{font-size:%3px;}")
                            .arg(int(13 * k))
                            .arg(int(11 * k))
                            .arg(int(12 * k))
                            .arg(accent)
                            .arg(QColor(accent).lighter(112).name()));
    auto *dv = new QVBoxLayout(dock);
    dv->setContentsMargins(int(10 * k), int(8 * k), int(10 * k), int(10 * k));
    dv->setSpacing(int(4 * k));

    auto *headRow = new QHBoxLayout;
    headRow->setSpacing(4);
    auto *title = new QLabel(QStringLiteral("控制"));
    title->setObjectName("FsTitle");
    headRow->addWidget(title);
    headRow->addStretch();
    auto *collapse = new QToolButton;
    collapse->setObjectName("FsClose");
    collapse->setText(QStringLiteral("×"));
    collapse->setCursor(Qt::PointingHandCursor);
    headRow->addWidget(collapse);
    dv->addLayout(headRow);

    auto *body = new QWidget;
    auto *bv = new QVBoxLayout(body);
    bv->setContentsMargins(0, 0, 0, 0);
    bv->setSpacing(6);
    dv->addWidget(body);

    auto *grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(4);

    auto addKey = [this, grid](int row, int col, const QString &text, int keyCode, int glyph) {
        auto *b = fsKey(text, grid->parentWidget(), glyph);
        connect(b, &QAbstractButton::clicked, this, [this, keyCode]() {
            if (!m_session->isStreaming())
                return;
            m_session->sendKey(0, keyCode);
            m_session->sendKey(1, keyCode);
        });
        grid->addWidget(b, row, col);
    };

    addKey(0, 0, QStringLiteral("返回"), 4, 16);
    addKey(0, 1, QStringLiteral("主页"), 3, 17);
    addKey(0, 2, QStringLiteral("多任务"), 187, 18);
    addKey(1, 0, QStringLiteral("电源"), 26, 20);
    addKey(1, 1, QStringLiteral("音量+"), 24, 21);
    addKey(1, 2, QStringLiteral("音量-"), 25, 22);
    addKey(2, 0, QStringLiteral("菜单"), 82, 19);
    addKey(2, 1, QStringLiteral("通知栏"), 83, 26);
    addKey(2, 2, QStringLiteral("控制栏"), 84, 28);

    auto *collapse2 = fsKey(QStringLiteral("收起"), grid->parentWidget(), 27);
    connect(collapse2, &QAbstractButton::clicked, this, [this]() {
        if (m_serial.isEmpty())
            return;
        m_adb->shell(m_serial, QStringLiteral("cmd statusbar collapse"), nullptr, 10000);
    });
    grid->addWidget(collapse2, 3, 0);

    auto *shot = fsKey(QStringLiteral("截屏"), grid->parentWidget(), 29);
    connect(shot, &QAbstractButton::clicked, this, &MainWindow::takeScreenshot);
    grid->addWidget(shot, 3, 1);

    auto *rotL = fsKey(QStringLiteral("左旋"), grid->parentWidget(), 31);
    connect(rotL, &QAbstractButton::clicked, this, [this]() {
        m_viewRotation = (m_viewRotation + 270) % 360;
        if (m_fullView)
            m_fullView->setViewRotation(m_viewRotation);
        m_stage->view()->setViewRotation(m_viewRotation);
    });
    grid->addWidget(rotL, 3, 2);

    auto *rot0 = fsKey(QStringLiteral("回正"), grid->parentWidget(), 32);
    connect(rot0, &QAbstractButton::clicked, this, [this]() {
        m_viewRotation = 0;
        if (m_fullView)
            m_fullView->setViewRotation(0);
        m_stage->view()->setViewRotation(0);
    });
    grid->addWidget(rot0, 4, 0);

    auto *rotR = fsKey(QStringLiteral("右旋"), grid->parentWidget(), 33);
    connect(rotR, &QAbstractButton::clicked, this, [this]() {
        m_viewRotation = (m_viewRotation + 90) % 360;
        if (m_fullView)
            m_fullView->setViewRotation(m_viewRotation);
        m_stage->view()->setViewRotation(m_viewRotation);
    });
    grid->addWidget(rotR, 4, 1);

    auto *mirror = fsKey(QStringLiteral("镜像"), grid->parentWidget(), 34);
    connect(mirror, &QAbstractButton::clicked, this, [this]() {
        m_viewMirrored = !m_viewMirrored;
        if (m_fullView)
            m_fullView->setViewMirrored(m_viewMirrored);
        m_stage->view()->setViewMirrored(m_viewMirrored);
        if (m_controlPage)
            m_controlPage->setMirrored(m_viewMirrored);
    });
    grid->addWidget(mirror, 4, 2);

    bv->addLayout(grid);

    auto *input = new QLineEdit;
    input->setPlaceholderText(QStringLiteral("文本上屏"));
    input->setMinimumHeight(int(30 * k));
    bv->addWidget(input);
    auto *send = new QPushButton;
    send->setObjectName("FsPrimary");
    send->setText(QStringLiteral("发送文本到手机"));
    // 浮条窄，图标 + 五个字容易挤在一起：这里只用文字，靠底色承担主操作感
    send->setMinimumHeight(int(36 * k));
    send->setCursor(Qt::PointingHandCursor);
    auto sendFsText = [this, input]() {
        const QString text = input->text();
        if (text.isEmpty() || !m_session->isStreaming())
            return;
        ImeHelper::sendTextSmart(m_adb, m_session, m_serial, text,
                                 [this, input](bool ok, const QString &msg) {
                                     if (!ok) {
                                         notify(QStringLiteral("文字上屏失败"),
                                                msg.isEmpty() ? QStringLiteral("请稍后重试") : msg, true);
                                         return;
                                     }
                                     input->clear();
                                     if (!msg.isEmpty())
                                         notify(msg);
                                 });
    };
    connect(send, &QAbstractButton::clicked, this, sendFsText);
    connect(input, &QLineEdit::returnPressed, this, sendFsText);
    bv->addWidget(send);

    auto *footRow = new QHBoxLayout;
    footRow->setSpacing(int(6 * k));

    auto *leave = new QPushButton;
    leave->setObjectName("FsKey");
    leave->setText(QStringLiteral("退出全屏"));
    leave->setMinimumHeight(int(36 * k));
    leave->setCursor(Qt::PointingHandCursor);
    connect(leave, &QAbstractButton::clicked, this, &MainWindow::exitFullscreen);
    footRow->addWidget(leave, 1);

    auto *stop = new QPushButton;
    stop->setObjectName("FsDanger");
    stop->setText(QStringLiteral("停止投屏"));
    stop->setIcon(QIcon(Icons::glyph(20, QColor("#ffd9d9"), int(15 * k))));
    stop->setIconSize(QSize(int(15 * k), int(15 * k)));
    stop->setMinimumHeight(int(36 * k));
    stop->setCursor(Qt::PointingHandCursor);
    connect(stop, &QAbstractButton::clicked, this, [this]() {
        stopMirror();
        exitFullscreen();
    });
    footRow->addWidget(stop, 1);
    bv->addLayout(footRow);

    connect(collapse, &QAbstractButton::clicked, this, [this, body]() {
        const QPoint keep = m_fullDock ? m_fullDock->pos() : QPoint();
        body->setVisible(!body->isVisible());
        if (m_fullDock) {
            m_fullDock->adjustSize();
            m_fullDock->move(keep);   // 收起/展开都在同一个位置，不回到默认位
        }
    });

    dock->adjustSize();
    dock->show();
    m_fullDock = dock;
    dock->dragState = [this](bool dragging) {
        m_dockDragging = dragging;
        if (!m_dockTimer)
            return;
        if (dragging)
            m_dockTimer->stop();
        else
            m_dockTimer->start(3800);  // 拖完给足回位时间，别马上收
    };
    m_fullWindow->installEventFilter(this);
    // 浮动条及其子控件都要上报鼠标移动，否则光标停在浮条上会误判“鼠标没动”
    dock->installEventFilter(this);
    for (auto *child : dock->findChildren<QWidget *>())
        child->installEventFilter(this);
    if (!m_dockTimer) {
        m_dockTimer = new QTimer(this);
        m_dockTimer->setSingleShot(true);
        m_dockTimer->setInterval(3200);
        connect(m_dockTimer, &QTimer::timeout, this, [this]() {
            if (!m_fullDock)
                return;
            if (m_dockDragging) {                 // 正在拖就不收
                m_dockTimer->start();
                return;
            }
            const QPoint p = m_fullDock->mapFromGlobal(QCursor::pos());
            if (m_fullDock->rect().contains(p)) { // 光标还在浮条上也不收
                m_dockTimer->start();
                return;
            }
            m_fullDock->hide();
        });
    }
    m_dockTimer->start();
    QTimer::singleShot(0, this, &MainWindow::placeFullDock);
}

void MainWindow::placeFullDock()
{
    if (!m_fullDock || !m_fullWindow)
        return;
    const int w = m_fullWindow->width();
    const int h = m_fullWindow->height();
    const int margin = qMax(12, int(18 * fsDockScale()));
    // 默认贴着屏幕右侧、垂直居中：不压手机画面中间，也符合「打开/关闭都在右边」的习惯
    m_fullDock->move(qMax(margin, w - m_fullDock->width() - margin),
                     qMax(margin, (h - m_fullDock->height()) / 2));
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    // Alt + 左键在任意位置按住就能搬窗口，不用去找顶部那条窄拖动区
    if (event->type() == QEvent::MouseButtonPress) {
        auto *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton && (me->modifiers() & Qt::AltModifier)) {
            QWidget *w = qobject_cast<QWidget *>(watched);
            if (w && w->window() == this) {
                if (QWindow *win = windowHandle()) {
                    win->startSystemMove();
                    return true;
                }
            }
        }
    }

    // 自绘拖拽条：按下后交给系统原生拖动（Aero 吸附、跨屏、半屏都跟着有）
    if (m_titleBar && watched == m_titleBar) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton && !isMaximized()) {
                m_titlePressed = true;
                m_titleStart = me->globalPosition().toPoint();
                m_titleDragOffset = me->globalPosition().toPoint() - frameGeometry().topLeft();
                return true;
            }
        } else if (event->type() == QEvent::MouseMove) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (m_titlePressed && (me->buttons() & Qt::LeftButton) && !isMaximized()) {
                // 手指抖两下不算拖动，否则双击最大化就废了
                if ((me->globalPosition().toPoint() - m_titleStart).manhattanLength() < 4)
                    return true;
                m_titlePressed = false;
                if (QWindow *win = windowHandle()) {
                    win->startSystemMove();
                    return true;
                }
                move(me->globalPosition().toPoint() - m_titleDragOffset);   // 兜底
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonRelease) {
            m_titlePressed = false;
        } else if (event->type() == QEvent::MouseButtonDblClick) {
            if (isMaximized()) {
                showNormal();
            } else {
                showMaximized();
            }
            return true;
        }
    }

    const bool inDock = m_fullDock && watched->isWidgetType()
        && (watched == m_fullDock
            || (static_cast<QWidget *>(watched) && m_fullDock->isAncestorOf(static_cast<QWidget *>(watched))));
    const bool inFull = m_fullWindow && watched->isWidgetType()
        && (watched == m_fullWindow
            || (static_cast<QWidget *>(watched) && m_fullWindow->isAncestorOf(static_cast<QWidget *>(watched))));

    if (inFull) {
        if (event->type() == QEvent::Resize) {
            QTimer::singleShot(0, this, &MainWindow::placeFullDock);
        } else if (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonPress) {
            if (m_fullDock) {
                // 只在「右侧热区」或「浮条原来待的地方」唤回：
                // 浮条默认悬浮在屏幕右侧，鼠标移到右边缘就弹出
                const QPoint local = m_fullWindow->mapFromGlobal(QCursor::pos());
                const int hot = qMax(64, int(84 * fsDockScale()));
                const bool nearRight = local.x() >= m_fullWindow->width() - hot;
                const bool nearDock = m_fullDock->geometry().adjusted(-40, -40, 40, 40)
                                          .contains(local);
                if (nearRight || nearDock) {
                    m_fullDock->show();
                    m_fullDock->raise();
                }
            }
            if (m_dockTimer)
                m_dockTimer->start();
        }
    } else if (inDock) {
        // 光标在浮动条（含按钮）上活动，就持续保活
        if (event->type() == QEvent::MouseMove
            || event->type() == QEvent::Enter
            || event->type() == QEvent::MouseButtonPress
            || event->type() == QEvent::MouseButtonRelease) {
            if (m_dockTimer)
                m_dockTimer->start();
        }
    }
    return QMainWindow::eventFilter(watched, event);
}


void MainWindow::exitFullscreen()
{
    if (!m_fullWindow)
        return;
    if (m_rail)
        m_rail->setFullscreenChecked(false);
    m_fullWindow->close();
    m_fullWindow->deleteLater();
    m_fullWindow = nullptr;
    m_fullDock = nullptr;
    m_fullView = nullptr;
}

void MainWindow::applyFrameTheme()
{
#ifdef Q_OS_WIN
    // 有边框时把系统标题栏染成界面同色：不然白条压在深色 UI 上非常割裂，
    // 这也是「加边框就看着不顺眼」的主要原因
    if (!Settings::useSystemFrame())
        return;
    const HWND hwnd = reinterpret_cast<HWND>(winId());
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    const QColor bg = Theme::bg();
    const QColor fg = Theme::ink();
    COLORREF caption = RGB(bg.red(), bg.green(), bg.blue());
    COLORREF text = RGB(fg.red(), fg.green(), fg.blue());
    // 35/36 只有 Win11 支持；老系统上调用会失败，退回上一步的深色模式也够用
    DwmSetWindowAttribute(hwnd, 35 /*DWMWA_CAPTION_COLOR*/, &caption, sizeof(caption));
    DwmSetWindowAttribute(hwnd, 36 /*DWMWA_TEXT_COLOR*/, &text, sizeof(text));
#endif
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    // 中央控件在这一刻还没拿到新尺寸，等一轮事件循环再排
    layoutChrome();
    QTimer::singleShot(0, this, &MainWindow::layoutChrome);
    saveGeometrySoon();
}

void MainWindow::moveEvent(QMoveEvent *event)
{
    QMainWindow::moveEvent(event);
    saveGeometrySoon();
}

void MainWindow::saveGeometrySoon()
{
    // 拖动/拉伸时事件很密，攒一下再写注册表
    if (!m_geomTimer) {
        m_geomTimer = new QTimer(this);
        m_geomTimer->setSingleShot(true);
        m_geomTimer->setInterval(600);
        connect(m_geomTimer, &QTimer::timeout, this, [this]() {
            if (isMinimized())
                return;
            Settings::setWindowGeometry(saveGeometry());
        });
    }
    m_geomTimer->start();
}

void MainWindow::setupTray()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;
    m_tray = new QSystemTrayIcon(this);
    m_tray->setIcon(windowIcon());
    m_tray->setToolTip(windowTitle());

    auto *menu = new QMenu(this);
    menu->addAction(QStringLiteral("显示主窗口"), this, &MainWindow::showMainWindow);
    menu->addAction(QStringLiteral("停止投屏"), this, &MainWindow::stopMirror);
    menu->addSeparator();
    menu->addAction(QStringLiteral("关闭程序"), this, &MainWindow::quitApp);
    m_tray->setContextMenu(menu);
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            showMainWindow();
    });
    m_tray->show();
}

void MainWindow::showMainWindow()
{
    if (isMinimized())
        showNormal();
    else
        show();
    raise();
    activateWindow();
}

void MainWindow::quitApp()
{
    m_reallyQuit = true;
    close();
    QCoreApplication::quit();
}

void MainWindow::notify(const QString &text, const QString &desc, bool error)
{
    if (m_toast)
        m_toast->showToast(text, desc, error);
}

void MainWindow::updateHotkeys()
{
    auto bind = [this](const QString &id, const QString &def, const std::function<void()> &fn) {
        QAction *a = m_hotkeys.value(id);
        if (!a) {
            a = new QAction(this);
            addAction(a);
            m_hotkeys.insert(id, a);
            connect(a, &QAction::triggered, this, fn);
        }
        a->setShortcut(QKeySequence(Settings::hotkey(id, def)));
    };
    bind(QStringLiteral("fullscreen"), QStringLiteral("Alt+P"), [this]() { toggleFullscreen(); });
    bind(QStringLiteral("mute"), QStringLiteral("Alt+O"), [this]() { handleAction(QStringLiteral("mute")); });
    bind(QStringLiteral("flip"), QStringLiteral("Alt+M"), [this]() {
        m_viewMirrored = !m_viewMirrored;
        m_stage->view()->setViewMirrored(m_viewMirrored);
        if (m_fullView)
            m_fullView->setViewMirrored(m_viewMirrored);
        if (m_controlPage)
            m_controlPage->setMirrored(m_viewMirrored);
        refreshHud();
    });
    bind(QStringLiteral("focus"), QStringLiteral("Alt+I"), [this]() { toggleImmersive(); });
    bind(QStringLiteral("rail"), QStringLiteral("Alt+U"), [this]() { setCollapsed(!m_collapsed); });
    bind(QStringLiteral("stop"), QStringLiteral("Alt+X"), [this]() { stopMirror(); });

    // 固定快捷键
    static bool fixedDone = false;
    if (!fixedDone) {
        fixedDone = true;
        auto *esc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
        connect(esc, &QShortcut::activated, this, [this]() {
            if (m_fullWindow) {
                exitFullscreen();
                return;
            }
            if (m_immersive)
                toggleImmersive();
        });
        auto *paste = new QShortcut(QKeySequence(QStringLiteral("Ctrl+V")), this);
        connect(paste, &QShortcut::activated, this, [this]() {
            const QString text = QApplication::clipboard()->text();
            if (text.isEmpty() || !m_session->isStreaming())
                return;
            // 与旧版一致：ASCII 走文本注入，中文走输入法插件广播，失败再退回剪贴板粘贴
            ImeHelper::sendTextSmart(m_adb, m_session, m_serial, text,
                                     [this](bool ok, const QString &msg) {
                                         if (!ok)
                                             notify(QStringLiteral("粘贴到手机失败"), msg, true);
                                         else
                                             notify(msg.isEmpty() ? QStringLiteral("已把电脑剪贴板发送到手机") : msg);
                                     });
        });
        auto *getClip = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+V")), this);
        connect(getClip, &QShortcut::activated, this, [this]() {
            if (!m_session->isStreaming())
                return;
            m_session->getClipboard();
            notify(QStringLiteral("正在从手机取剪贴板…"));
        });
        auto *rotate = new QShortcut(QKeySequence(QStringLiteral("Ctrl+R")), this);
        connect(rotate, &QShortcut::activated, this, [this]() {
            if (m_session->isStreaming())
                m_session->rotateDevice();
        });
        auto *shot = new QShortcut(QKeySequence(QStringLiteral("Ctrl+S")), this);
        connect(shot, &QShortcut::activated, this, &MainWindow::takeScreenshot);
    }
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_recordState == RecordState::Recording)
        finishRecording(false);
    if (m_recordState == RecordState::Countdown && m_recordCountTimer)
        m_recordCountTimer->stop();
    if (m_recordClockTimer)
        m_recordClockTimer->stop();
    // 关窗前记一次窗口位置：下次启动回到原处
    if (!isMinimized())
        Settings::setWindowGeometry(saveGeometry());
    if (!m_reallyQuit && m_tray) {
        hide();
        event->ignore();
        if (!m_trayHintShown) {
            m_tray->showMessage(QStringLiteral("果冻投屏助手"),
                                QStringLiteral("已最小化到托盘。右键托盘图标可停止投屏或关闭程序。"),
                                QSystemTrayIcon::Information, 3500);
            m_trayHintShown = true;
        }
        return;
    }
    if (m_fullWindow)
        exitFullscreen();
    if (m_session->state() != ScrcpySession::Idle) {
        m_session->stop();
        QThread::msleep(150);
    }
    // 关窗时异步回调来不及跑：同步把手机原来的输入法和息屏时间换回去
    if (!m_serial.isEmpty()) {
        ImeHelper::restoreBlocking(m_serial);
        DeviceGuard::restoreScreenTimeoutBlocking(m_serial);
    }
    m_adb->cancelAll();
    if (m_tray) {
        m_tray->hide();
        m_tray->setContextMenu(nullptr);
    }
    event->accept();
}


























