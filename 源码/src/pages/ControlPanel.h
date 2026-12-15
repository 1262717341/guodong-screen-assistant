#pragma once

#include <QWidget>

class AdbManager;
class ScrcpySession;
class QCheckBox;
class QLabel;
class QLineEdit;
class QToolButton;
class QPushButton;

// 旧版「02 控制 · 文本」抽屉：导航、系统键、画面旋转与镜像、文本上屏、剪贴板同步。
class ControlPanel : public QWidget
{
    Q_OBJECT
public:
    explicit ControlPanel(AdbManager *adb, ScrcpySession *session, QWidget *parent = nullptr);

    void setSerial(const QString &serial);
    void setRotation(int degrees);
    void setMirrored(bool mirrored);
    void appendDeviceClipboard(const QString &text);

    // 连接时自动装输入法；停止/断线/关窗时把手机原来的输入法换回去
    void installImeNow();
    void restoreImeIfNeeded();
    // 输入法在别处被切走/恢复后，刷新这里的提示与按钮
    void refreshImeState();

    // 「文字输入」底栏（输入框 + 发送 + 剪贴板双向），由抽屉挂到底部常驻
    QWidget *footerBar() { return m_footer; }

signals:
    void viewRotateRequested(int degrees);
    void viewMirrorChanged(bool mirrored);
    void pcShotRequested();
    void message(const QString &text, bool error);

private:
    void buildUi();
    QWidget *buildFooterBar();
    void runShell(const QString &cmd, const QString &logText, bool strict = true);
    void sendKeyPair(int keyCode);
    void installIme();
    void restoreIme();
    QString pendingImeForSerial() const;
    void sendTextNow();
    void onInputEdited(const QString &text);

    AdbManager *m_adb = nullptr;
    ScrcpySession *m_session = nullptr;
    QString m_serial;

    QLineEdit *m_input = nullptr;
    QWidget *m_footer = nullptr;
    QPushButton *m_mirrorBtn = nullptr;
    QCheckBox *m_imeAuto = nullptr;
    QLabel *m_imeStatus = nullptr;
    QToolButton *m_imeSetupBtn = nullptr;
    QToolButton *m_imeRestoreBtn = nullptr;

    QString m_lastSent;
    int m_rotation = 0;
    bool m_mirrored = false;
    bool m_imeInstalled = false;
};


