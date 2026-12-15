#pragma once

#include <QImage>
#include <QWidget>

class AdbManager;
class ScrcpySession;
class MirrorView;
class ControlPanel;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;

// 投屏页：只负责看画面和操作。画面参数在「连接」页先选好。
class MirrorPage : public QWidget
{
    Q_OBJECT
public:
    MirrorPage(AdbManager *adb, ScrcpySession *session, QWidget *parent = nullptr);

    void setSerial(const QString &serial);
    ScrcpySession *session() const { return m_session; }
    MirrorView *view() const { return m_view; }
    void appendLog(const QString &line, bool error = false);
    void startMirror();
    void stopMirror();
    void takeScreenshot();
    void toggleFullScreen();
    void applyViewRotation(int deg);
    void applyViewMirror(bool on);
    void setLogVisible(bool visible);   // 设置页的「运行日志」开关，当场生效
    int viewRotation() const { return m_viewRotation; }
    bool viewMirrored() const { return m_viewMirrored; }

signals:
    void fullScreenRequested();
    void message(const QString &text);
    void viewTransformChanged();   // 旋转/镜像变了，全屏视图要跟着同步

private:
    void buildUi();
    QWidget *buildTopActions();
    QWidget *buildIdlePage();
    QWidget *buildLogBox();
    void showIdle(bool idle);
    void updateButtons();

    AdbManager *m_adb = nullptr;
    ScrcpySession *m_session = nullptr;
    QString m_serial;

    MirrorView *m_view = nullptr;
    ControlPanel *m_panel = nullptr;
    QStackedWidget *m_viewStack = nullptr;
    QWidget *m_idlePage = nullptr;
    QPushButton *m_startBtn = nullptr;
    QPushButton *m_stopBtn = nullptr;
    QLabel *m_statLabel = nullptr;
    QLabel *m_stateLabel = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QWidget *m_logHeader = nullptr;   // 「运行日志 / 清空」标题行，跟日志框一起显隐
    QImage m_lastFrame;
    int m_viewRotation = 0;
    bool m_viewMirrored = false;
};
