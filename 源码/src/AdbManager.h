#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

class QProcess;
class QTimer;

// 内置 adb 封装：只使用随包分发的 assets/adb/adb.exe，不依赖系统 PATH。
class AdbManager : public QObject
{
    Q_OBJECT
public:
    struct Device {
        QString serial;
        QString state;   // device / unauthorized / offline
        QString model;
    };

    using Callback = std::function<void(bool ok, const QByteArray &out, const QByteArray &err)>;
    using DeviceCallback = std::function<void(const QList<Device> &devices, bool ok, const QString &err)>;

    explicit AdbManager(QObject *parent = nullptr);
    ~AdbManager() override;

    static QString adbPath();
    static QString assetsDir();
    static QString serverJarPath();
    // 退出程序时同步结束 adb server（否则 adb.exe 会一直常驻后台）
    static void killServerBlocking(int timeoutMs = 4000);

    void run(const QStringList &args, Callback cb, int timeoutMs = 25000);
    void shell(const QString &serial, const QString &cmd, Callback cb, int timeoutMs = 25000);
    void listDevices(DeviceCallback cb);
    void cancelAll();

    QString lastError() const { return m_lastError; }

private:
    struct Job {
        Callback cb;
        QTimer *timer = nullptr;
        bool done = false;
        bool started = false;   // 进程真的起来过（FailedToStart 时为 false，不能算成功）
    };

    void finish(QProcess *p, bool timeout);

    QHash<QProcess *, Job> m_jobs;
    QString m_lastError;
};
