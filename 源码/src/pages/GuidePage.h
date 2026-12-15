#pragma once

#include <QWidget>

class AdbManager;
class QTextBrowser;

class GuidePage : public QWidget
{
    Q_OBJECT
public:
    explicit GuidePage(AdbManager *adb, QWidget *parent = nullptr);
    void setSerial(const QString &serial);

signals:
    void openDevSettingsRequested();

private:
    void buildUi();

    AdbManager *m_adb = nullptr;
    QString m_serial;
    QTextBrowser *m_browser = nullptr;
};
