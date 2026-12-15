#include "ImeHelper.h"

#include "AdbManager.h"
#include "Settings.h"

#include <QFile>
#include <QProcess>

namespace ImeHelper {

QString pendingFor(const QString &serial)
{
    const QString pending = Settings::pendingIme();
    if (pending.isEmpty())
        return {};
    const int bar = pending.indexOf(QLatin1Char('|'));
    if (bar <= 0)
        return {};
    if (!serial.isEmpty() && pending.left(bar) != serial)
        return {};
    return pending.mid(bar + 1);
}

namespace {

void rememberCurrent(AdbManager *adb, const QString &serial, std::function<void()> next)
{
    adb->shell(serial, QStringLiteral("settings get secure default_input_method"),
               [adb, serial, next](bool ok, const QByteArray &out, const QByteArray &) {
                   QString cur = QString::fromUtf8(out).trimmed();
                   if (cur.startsWith(QLatin1Char('"')))
                       cur = cur.mid(1);
                   if (cur.endsWith(QLatin1Char('"')))
                       cur.chop(1);
                   if (ok && !cur.isEmpty() && cur != QString::fromLatin1(kImeId)
                       && Settings::pendingIme().isEmpty()) {
                       Settings::setPendingIme(serial + QLatin1Char('|') + cur);
                   }
                   next();
               },
               15000);
}

void switchTo(AdbManager *adb, const QString &serial,
              std::function<void(bool, const QString &)> cb)
{
    adb->shell(serial, QStringLiteral("ime enable %1").arg(QString::fromLatin1(kImeId)),
               [adb, serial, cb](bool, const QByteArray &, const QByteArray &) {
                   adb->shell(serial,
                              QStringLiteral("ime set %1").arg(QString::fromLatin1(kImeId)),
                              [cb](bool ok, const QByteArray &out, const QByteArray &err) {
                                  const QString text = QString::fromUtf8(ok ? out : err).trimmed();
                                  if (cb)
                                      cb(ok, ok ? QStringLiteral("已切换到中文输入插件")
                                                : QStringLiteral("切换失败：%1").arg(text.left(120)));
                              },
                              15000);
               },
               15000);
}

} // namespace

void install(AdbManager *adb, const QString &serial,
             std::function<void(bool, const QString &)> cb)
{
    if (!adb || serial.isEmpty()) {
        if (cb)
            cb(false, QStringLiteral("请先连接设备"));
        return;
    }
    const QString apk = AdbManager::assetsDir() + QStringLiteral("/ime-assistant.apk");
    if (!QFile::exists(apk)) {
        if (cb)
            cb(false, QStringLiteral("缺少 ime-assistant.apk，无法安装中文输入插件"));
        return;
    }
    const QString remote = QStringLiteral("/data/local/tmp/ime-assistant.apk");
    adb->run({QStringLiteral("-s"), serial, QStringLiteral("push"), apk, remote},
             [adb, serial, remote, cb](bool ok, const QByteArray &, const QByteArray &err) {
                 if (!ok) {
                     if (cb)
                         cb(false, QStringLiteral("推送失败：%1")
                                       .arg(QString::fromUtf8(err).trimmed().left(120)));
                     return;
                 }
                 adb->shell(serial, QStringLiteral("pm install -r %1").arg(remote),
                            [adb, serial, cb](bool ok2, const QByteArray &out2,
                                              const QByteArray &err2) {
                                const QString text =
                                    QString::fromUtf8(ok2 ? out2 : err2).trimmed();
                                if (!ok2 || !text.contains(QStringLiteral("Success"))) {
                                    if (cb)
                                        cb(false, QStringLiteral("安装失败：%1")
                                                      .arg(text.left(120)));
                                    return;
                                }
                                adb->shell(serial,
                                            QStringLiteral("pm grant com.scrcpy.imeassistant android.permission.WRITE_SECURE_SETTINGS; cmd appops set com.scrcpy.imeassistant android:write_settings allow; pm grant com.scrcpy.imeassistant com.android.permission.GET_INSTALLED_APPS"),
                                            [adb, serial, cb](bool, const QByteArray &, const QByteArray &) {
                                                rememberCurrent(adb, serial, [adb, serial, cb]() {
                                                    switchTo(adb, serial, cb);
                                                });
                                            },
                                            15000);
                            },
                            60000);
             },
             60000);
}

void restore(AdbManager *adb, const QString &serial,
             std::function<void(bool, const QString &)> cb)
{
    if (!adb || serial.isEmpty())
        return;
    if (pendingFor(serial).isEmpty() && Settings::pendingIme().isEmpty())
        return;
    const QString target = pendingFor(serial);
    const QString cmd = target.isEmpty() ? QStringLiteral("ime reset")
                                         : QStringLiteral("ime set %1").arg(target);
    adb->shell(serial, cmd, [cb](bool ok, const QByteArray &, const QByteArray &err) {
        if (ok)
            Settings::clearPendingIme();
        if (cb)
            cb(ok, ok ? QStringLiteral("已恢复手机原输入法")
                      : QStringLiteral("恢复输入法失败：%1")
                            .arg(QString::fromUtf8(err).trimmed().left(120)));
    }, 15000);
}

bool restoreBlocking(const QString &serial)
{
    if (serial.isEmpty())
        return false;
    const QString target = pendingFor(serial);
    if (target.isEmpty() && Settings::pendingIme().isEmpty())
        return false;
    QProcess proc;
    proc.start(AdbManager::adbPath(),
               {QStringLiteral("-s"), serial, QStringLiteral("shell"),
                target.isEmpty() ? QStringLiteral("ime reset")
                                 : QStringLiteral("ime set %1").arg(target)});
    const bool done = proc.waitForFinished(3000);
    const bool ok = done && proc.exitCode() == 0;
    if (ok)
        Settings::clearPendingIme();
    return ok;
}

} // namespace ImeHelper

