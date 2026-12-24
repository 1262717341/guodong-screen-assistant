#pragma once

#include "VideoFrame.h"

#include <QHash>
#include <QImage>
#include <QMainWindow>
#include <QString>

class AdbManager;
class ScrcpySession;
class MirrorView;
class RailBar;
class DrawerCard;
class HudDock;
class StageArea;
class ToastHost;
class GuideDialog;
class ConnectionsPage;
class ControlPanel;
class AppsPage;
class FilesPage;
class StatusPage;
class SettingsPage;
class ScreenRecorder;
class QAction;
class QTimer;
class QSystemTrayIcon;
class QLabel;
class QFrame;

// 旧版 v5.0.3 的界面结构：全幅舞台 + 左侧 64px 工具轨 + 悬浮抽屉 + 底部读数条
class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;
    // 命令行小钩子：--open-drawer <id> 直接打开某个抽屉（截图、自测用）
    void handleStartupArgs(const QStringList &args);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void buildUi();
    void buildDrawers();
    void layoutChrome();
    void openDrawer(const QString &id);
    void closeDrawer();
    void toggleDrawer(const QString &id);

    void handleAction(const QString &act);
    void startMirror(const QString &serial);
    void stopMirror();
    void stopService();
    void takeScreenshot();
    void toggleRecording();
    void beginRecording();
    void captureRecordFrame();
    void finishRecording(bool openFolder);
    void applyDevice(const QString &serial);
    void refreshDevices(bool manual = false);
    // 画面参数 / 附加设置在投屏中被改动：提示并重建会话，否则新值要等下次才开始生效
    void onOptionsChanged();
    void reconnectForOptions();

    void toggleImmersive();
    void setCollapsed(bool on);
    void toggleFullscreen();
    void enterFullscreen();
    void exitFullscreen();
    void buildFullscreenDock();
    void placeFullDock();

    void setupTray();
    void showMainWindow();
    void quitApp();
    void notify(const QString &text, const QString &desc = QString(), bool error = false);
    void updateHotkeys();
    void refreshHud();
    void placeHud();
    void saveGeometrySoon();
    void applyFrameTheme();   // 有边框时把系统标题栏染成界面同色
    QString linkText() const;
    int linkKind() const;

    AdbManager *m_adb = nullptr;
    ScrcpySession *m_session = nullptr;

    QWidget *m_root = nullptr;
    QWidget *m_titleBar = nullptr;   // 顶部隐形拖拽条
    QFrame *m_edge = nullptr;        // 无边框时的 1px 窗口轮廓
    QPoint m_titleStart;             // 按下点，用来区分「点一下」和「拖起来」
    QWidget *m_winBar = nullptr;     // 浮在画面右上角的窗口按钮
    QWidget *m_grip = nullptr;
    QPoint m_titleDragOffset;
    bool m_titleDragging = false;
    bool m_titlePressed = false;
    StageArea *m_stage = nullptr;
    RailBar *m_rail = nullptr;
    HudDock *m_hud = nullptr;
    ToastHost *m_toast = nullptr;
    QWidget *m_focusChip = nullptr;
    GuideDialog *m_guide = nullptr;

    QHash<QString, DrawerCard *> m_drawers;
    ConnectionsPage *m_connectionsPage = nullptr;
    ControlPanel *m_controlPage = nullptr;
    AppsPage *m_appsPage = nullptr;
    FilesPage *m_filesPage = nullptr;
    StatusPage *m_statusPage = nullptr;
    SettingsPage *m_settingsPage = nullptr;

    QString m_drawerId;
    bool m_drawerOpen = false;
    bool m_immersive = false;
    bool m_collapsed = false;
    bool m_reallyQuit = false;
    QString m_serial;
    int m_viewRotation = 0;
    bool m_viewMirrored = false;
    bool m_soundOff = false;
    bool m_audioMuted = false;    // 电脑端播放是否静音（「声音」按钮控制）；与手机静音 m_soundOff 分开
    Nv12FramePtr m_nv12Frame;     // 最新一帧（进全屏时直接复用，不再拷贝平面）

    QTimer *m_pollTimer = nullptr;
    QTimer *m_hudTimer = nullptr;
    int m_hudLastFrames = 0;      // 上次读数时的累计帧数，用来算真实 fps
    qint64 m_hudLastMs = 0;
    QTimer *m_optionsTimer = nullptr;
    QTimer *m_geomTimer = nullptr;
    QSystemTrayIcon *m_tray = nullptr;
    bool m_trayHintShown = false;

    QWidget *m_fullWindow = nullptr;
    MirrorView *m_fullView = nullptr;
    QWidget *m_fullDock = nullptr;
    QTimer *m_dockTimer = nullptr;
    bool m_dockDragging = false;

    enum class RecordState { Idle, Countdown, Recording, Finishing };
    RecordState m_recordState = RecordState::Idle;
    int m_recordCount = 0;
    QTimer *m_recordCountTimer = nullptr;
    QTimer *m_recordFrameTimer = nullptr;
    QTimer *m_recordClockTimer = nullptr;
    int m_recordSeconds = 0;
    ScreenRecorder *m_recorder = nullptr;
    QString m_recordPath;

    QHash<QString, QAction *> m_hotkeys;
};




