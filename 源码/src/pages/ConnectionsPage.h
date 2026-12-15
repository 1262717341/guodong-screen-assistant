#pragma once

#include <QWidget>

class AdbManager;
class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class QToolButton;
class QTcpSocket;

// 旧版「01 连接 · 画质」抽屉：连接方式 + 画面参数 + 附加设置
class ConnectionsPage : public QWidget
{
    Q_OBJECT
public:
    explicit ConnectionsPage(AdbManager *adb, QWidget *parent = nullptr);

    void setSerial(const QString &serial);
    void refreshDevices();
    QString currentSerial() const;
    // 0 = USB，1 = 无线。舞台上的「开始投屏」按它决定走哪条链路。
    int mode() const { return m_mode; }
    void setMode(int index) { selectMode(index); }   // 调试/自动化用：--drawer-mode wifi
    void startWirelessMirror();   // 供舞台的「开始无线投屏」直接复用
    // 常驻面板最底部的「开始投屏」条（USB / 无线共用一颗，文案随模式变）
    QWidget *footerBar() const { return m_footer; }

signals:
    void startMirrorRequested(const QString &serial);
    void message(const QString &text, bool error);
    void modeChanged(int mode);
    // 画面参数 / 附加设置被改动：正在投屏时要重建会话才能生效
    void optionsChanged();

private:
    void buildUi();
    QWidget *buildModeCards();
    QWidget *buildUsbSteps();
    QWidget *buildWifiSteps();
    QWidget *buildUsbZone();
    QWidget *buildWifiZone();
    QWidget *buildSharedZone();
    QWidget *buildParams();
    QWidget *buildOptions();
    QWidget *buildFooterBar();
    void updateStartButton();
    void selectMode(int index);
    void saveSettings();
    void updatePerfHint();
    void applyRecommendedQuality();
    void addDevice();
    void enableWireless();
    void connectWireless();
    void disconnectWireless();
    int m_mode = 0;
    void scanLan();
    void addScanResult(const QString &ip);
    void finishScan();

    AdbManager *m_adb = nullptr;
    QString m_serial;

    QFrame *m_usbCard = nullptr;
    QFrame *m_wifiCard = nullptr;
    QWidget *m_usbSteps = nullptr;
    QWidget *m_wifiSteps = nullptr;
    QWidget *m_usbZone = nullptr;
    QWidget *m_wifiZone = nullptr;

    QComboBox *m_deviceBox = nullptr;
    QToolButton *m_startBtn = nullptr;
    QWidget *m_footer = nullptr;
    QLabel *m_footerHint = nullptr;
    QLineEdit *m_hostEdit = nullptr;
    QListWidget *m_scanList = nullptr;
    QLabel *m_scanStatus = nullptr;
    QToolButton *m_scanBtn = nullptr;
    QToolButton *m_wifiConnectBtn = nullptr;
    QToolButton *m_wifiDisconnectBtn = nullptr;

    QComboBox *m_sizeBox = nullptr;
    QComboBox *m_fpsBox = nullptr;
    QComboBox *m_bitrateBox = nullptr;
    QComboBox *m_sourceBox = nullptr;
    QLabel *m_perfHint = nullptr;
    QToolButton *m_perfFix = nullptr;

    QComboBox *m_audioModeBox = nullptr;
    QCheckBox *m_stayAwake = nullptr;
    QCheckBox *m_screenOffStart = nullptr;
    QCheckBox *m_screenOffClose = nullptr;
    QCheckBox *m_showTouches = nullptr;

    QList<QTcpSocket *> m_probes;
    int m_scanPending = 0;
    QStringList m_scanFound;
    bool m_scanRunning = false;
};
