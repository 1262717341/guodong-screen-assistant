#include "AdbManager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>

AdbManager::AdbManager(QObject *parent)
    : QObject(parent)
{
}

AdbManager::~AdbManager()
{
    cancelAll();
}

QString AdbManager::assetsDir()
{
    const QString exeDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        exeDir + "/assets",
        exeDir + "/../assets",
        exeDir + "/../../assets",
        exeDir + "/../../../assets",
    };
    for (const QString &c : candidates) {
        if (QFileInfo::exists(c + "/adb/adb.exe"))
            return QDir(c).absolutePath();
    }
    return QDir(exeDir + "/assets").absolutePath();
}

QString AdbManager::adbPath()
{
    return assetsDir() + "/adb/adb.exe";
}

QString AdbManager::serverJarPath()
{
    return assetsDir() + "/scrcpy-server.jar";
}

void AdbManager::killServerBlocking(int timeoutMs)
{
    const QString adb = adbPath();
    if (!QFileInfo::exists(adb))
        return;
    QProcess p;
    p.start(adb, {QStringLiteral("kill-server")});
    if (!p.waitForStarted(1500))
        return;
    if (!p.waitForFinished(timeoutMs)) {
        p.kill();
        p.waitForFinished(1000);
    }
}

void AdbManager::run(const QStringList &args, Callback cb, int timeoutMs)
{
    const QString adb = adbPath();
    if (!QFileInfo::exists(adb)) {
        m_lastError = QStringLiteral("找不到 adb：%1").arg(adb);
        if (cb)
            cb(false, QByteArray(), m_lastError.toUtf8());
        return;
    }

    auto *p = new QProcess(this);
    p->setProgram(adb);
    p->setArguments(args);
    p->setProcessChannelMode(QProcess::SeparateChannels);

    auto *timer = new QTimer(this);
    timer->setSingleShot(true);

    Job job;
    job.cb = std::move(cb);
    job.timer = timer;
    m_jobs.insert(p, job);

    connect(timer, &QTimer::timeout, this, [this, p]() { finish(p, true); });
    connect(p, &QProcess::started, this, [this, p]() {
        auto it = m_jobs.find(p);
        if (it != m_jobs.end())
            it->started = true;
    });
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            finish(p, false);
    });
    connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, p](int, QProcess::ExitStatus) { finish(p, false); });

    timer->start(qMax(2000, timeoutMs));
    p->start();
}

void AdbManager::finish(QProcess *p, bool timeout)
{
    auto it = m_jobs.find(p);
    if (it == m_jobs.end() || it->done)
        return;
    it->done = true;

    if (it->timer) {
        it->timer->stop();
        it->timer->deleteLater();
    }

    const QByteArray out = p->readAllStandardOutput();
    const QByteArray err = p->readAllStandardError();
    // 进程没起来过（FailedToStart）时 exitCode 也是 0，不能误判成成功
    const bool ok = it->started && !timeout && p->exitStatus() == QProcess::NormalExit
                    && p->exitCode() == 0;
    if (timeout && p->state() != QProcess::NotRunning)
        p->kill();

    Callback cb = it->cb;
    m_jobs.erase(it);
    p->deleteLater();

    if (!ok) {
        m_lastError = QString::fromUtf8(err).trimmed();
        if (m_lastError.isEmpty())
            m_lastError = timeout ? QStringLiteral("adb 命令超时") : QString::fromUtf8(out).trimmed();
    }
    if (cb)
        cb(ok, out, err);
}

void AdbManager::shell(const QString &serial, const QString &cmd, Callback cb, int timeoutMs)
{
    QStringList args;
    if (!serial.isEmpty())
        args << "-s" << serial;
    args << "shell" << cmd;
    run(args, std::move(cb), timeoutMs);
}

void AdbManager::listDevices(DeviceCallback cb)
{
    run({"devices", "-l"}, [cb](bool ok, const QByteArray &out, const QByteArray &err) {
        QList<Device> list;
        const QString text = QString::fromUtf8(out);
        const QStringList lines = text.split('\n', Qt::SkipEmptyParts);
        for (const QString &raw : lines) {
            const QString line = raw.trimmed();
            if (line.isEmpty() || line.startsWith("List of devices") || line.startsWith('*'))
                continue;
            const QStringList parts = line.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
            if (parts.size() < 2)
                continue;
            Device d;
            d.serial = parts.at(0);
            d.state = parts.at(1);
            for (int i = 2; i < parts.size(); ++i) {
                if (parts.at(i).startsWith("model:")) {
                    d.model = parts.at(i).mid(6);
                    d.model.replace('_', ' ');
                }
            }
            list << d;
        }
        cb(list, ok, ok ? QString() : QString::fromUtf8(err).trimmed());
    });
}

void AdbManager::cancelAll()
{
    const auto keys = m_jobs.keys();
    for (QProcess *p : keys) {
        auto it = m_jobs.find(p);
        if (it != m_jobs.end())
            it->done = true;
        if (p->state() != QProcess::NotRunning)
            p->kill();
        p->deleteLater();
    }
    m_jobs.clear();
}
