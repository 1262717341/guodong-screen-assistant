#pragma once

#include <QWidget>

class AdbManager;
class QLabel;
class QLineEdit;
class QPlainTextEdit;

class WirelessPage : public QWidget
{
    Q_OBJECT
public:
    explicit WirelessPage(AdbManager *adb, QWidget *parent = nullptr);
    void setSerial(const QString &serial);
    void refreshIp();

signals:
    void devicesChanged();

private:
    void buildUi();
    void appendLog(const QString &text, bool error = false);
    void enableTcpip();
    void connectDevice();
    void disconnectDevice();
    void pairDevice();

    AdbManager *m_adb = nullptr;
    QString m_serial;
    QLabel *m_usbLabel = nullptr;
    QLabel *m_ipLabel = nullptr;
    QLineEdit *m_addrEdit = nullptr;
    QLineEdit *m_pairEdit = nullptr;
    QLineEdit *m_codeEdit = nullptr;
    QPlainTextEdit *m_log = nullptr;
};
