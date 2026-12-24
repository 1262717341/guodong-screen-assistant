#include "DeviceGuard.h"

#include "AdbManager.h"
#include "ImeHelper.h"
#include "Settings.h"

#include <QPointer>
#include <QProcess>
#include <QStringList>
#include <QTimer>

namespace DeviceGuard {

namespace {

constexpr int kHeartbeatIntervalMs = 2000;

QString pendingRaw()
{
    return Settings::pendingScreenTimeout();
}

QTimer *heartbeatTimer()
{
    static QTimer *timer = nullptr;
    if (!timer) {
        timer = new QTimer;
        timer->setInterval(kHeartbeatIntervalMs);
    }
    return timer;
}

QPointer<AdbManager> g_adb;
QString g_serial;
QString g_session;
bool g_busy = false;
int g_gen = 0;

int parsePendingInt(const QString &raw, const QString &serial, bool allowZero)
{
    if (raw.isEmpty())
        return -1;
    const int bar = raw.indexOf(QLatin1Char('|'));
    if (bar <= 0)
        return -1;
    if (!serial.isEmpty() && raw.left(bar) != serial)
        return -1;
    bool ok = false;
    const int v = raw.mid(bar + 1).toInt(&ok);
    if (!ok || v < 0)
        return -1;
    if (!allowZero && v == 0)
        return -1;
    return v;
}

int pendingStayOnFor(const QString &serial)
{
    const int v = parsePendingInt(Settings::pendingStayOn(), serial, true);
    // 7 是 scrcpy-server 的 stay_awake 写进去的值（AC|USB|无线全开），不是用户原值。
    // 早先异常退出可能把 7 记成 pending，之后每次恢复都写回 7，等于永久污染；
    // 统一当作原值 0（Android 默认关闭充电常亮）处理，并在恢复后清掉记录。
    if (v == 7)
        return 0;
    return v;
}

QString restoreCommandFor(const QString &serial)
{
    QStringList cmds;
    const int ms = pendingTimeoutFor(serial);
    if (ms > 0)
        cmds << QStringLiteral("settings put system screen_off_timeout %1").arg(ms);
    const int stay = pendingStayOnFor(serial);
    if (stay >= 0)
        cmds << QStringLiteral("settings put global stay_on_while_plugged_in %1").arg(stay);
    return cmds.join(QStringLiteral("; "));
}

QString heartbeatCommand(bool beat)
{
    QStringList parts;
    // ① 新版插件（v5.2.2+）：WatchdogService 导出，shell 直接拉起前台服务，不受 Android 12+
    //    「后台不能启动前台服务」限制；服务已运行时重复 start 只是再送一次 onStartCommand。
    QString svc = QStringLiteral("am start-foreground-service -n com.scrcpy.imeassistant/.WatchdogService");
    // ② 兼容旧版插件（v5.2.1）：它只注册了导出的 HeartbeatReceiver 广播，这里照样发一份，
    //    让未升级的插件至少能按原逻辑工作；新版同时还能在广播里直接落盘 Prefs。
    QString bcast = QStringLiteral("am broadcast -n com.scrcpy.imeassistant/.HeartbeatReceiver "
                                   "-a com.scrcpy.ime.HEARTBEAT");
    if (beat) {
        const QString ime = ImeHelper::pendingFor(g_serial);
        const int timeout = pendingTimeoutFor(g_serial);
        const QString extraSession = QStringLiteral(" --es session %1 --ez beat true").arg(g_session);
        svc += extraSession;
        bcast += extraSession;
        if (!ime.isEmpty()) {
            const QString e = QStringLiteral(" --es ime '%1'")
                                  .arg(QString(ime).replace(QLatin1Char('\''), QStringLiteral("'\\''")));
            svc += e;
            bcast += e;
        }
        if (timeout > 0) {
            const QString e = QStringLiteral(" --ei timeout %1").arg(timeout);
            svc += e;
            bcast += e;
        }
        const int stayOn = pendingStayOnFor(g_serial);
        if (stayOn >= 0) {
            const QString e = QStringLiteral(" --ei stay_on %1").arg(stayOn);
            svc += e;
            bcast += e;
        }
    } else {
        svc += QStringLiteral(" --ez stop true");
        bcast += QStringLiteral(" --ez stop true");
    }
    parts << svc + QStringLiteral(" >/dev/null 2>&1")
          << bcast + QStringLiteral(" >/dev/null 2>&1");
    return parts.join(QStringLiteral("; "));
}

void sendOnce(bool beat)
{
    if (!g_adb || g_serial.isEmpty())
        return;
    if (g_busy)
        return;
    g_busy = true;
    const int gen = g_gen;
    AdbManager *adb = g_adb;
    adb->shell(g_serial, heartbeatCommand(beat),
               [gen](bool, const QByteArray &, const QByteArray &) {
                   if (gen == g_gen)
                       g_busy = false;
               },
               5000);
}

void onTick()
{
    sendOnce(true);
}

} // namespace

void snapshotScreenTimeoutBlocking(const QString &serial, bool enabled)
{
    if (!enabled || serial.isEmpty())
        return;
    // 两条一起读：scrcpy-server 的 stay_awake 在不同 Android 版本/ROM 上会改这两项
    // （screen_off_timeout 或 stay_on_while_plugged_in），都要记下原值
    QProcess proc;
    proc.start(AdbManager::adbPath(),
               {QStringLiteral("-s"), serial, QStringLiteral("shell"),
                QStringLiteral("settings get system screen_off_timeout; "
                               "settings get global stay_on_while_plugged_in")});
    if (!proc.waitForFinished(1500)) {
        proc.kill();
        proc.waitForFinished(300);
        return;
    }
    const QStringList lines =
        QString::fromUtf8(proc.readAllStandardOutput()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    bool ok = false;
    const int ms = lines.value(0).trimmed().toInt(&ok);
    // 2147483647（或其它接近 INT_MAX 的值）是 scrcpy-server 常亮写进去的，不是用户原值，
    // 把它当快照保存下来等于把污染值永久化。
    if (ok && ms > 0 && ms < 2000000000 && pendingTimeoutFor(serial) <= 0)
        Settings::setPendingScreenTimeout(serial + QLatin1Char('|') + QString::number(ms));
    bool ok2 = false;
    const int stay = lines.value(1).trimmed().toInt(&ok2);
    if (ok2 && stay >= 0 && stay <= 7 && pendingStayOnFor(serial) < 0) {
        // 7 只可能是上一次 scrcpy stay_awake 留下的，记原值为 0
        const int orig = (stay == 7) ? 0 : stay;
        Settings::setPendingStayOn(serial + QLatin1Char('|') + QString::number(orig));
    }
}

int pendingTimeoutFor(const QString &serial)
{
    return parsePendingInt(pendingRaw(), serial, false);
}

void restoreScreenTimeout(AdbManager *adb, const QString &serial,
                          std::function<void(bool, const QString &)> cb)
{
    if (!adb || serial.isEmpty())
        return;
    const QString cmd = restoreCommandFor(serial);
    if (cmd.isEmpty()) {
        if (cb)
            cb(true, QStringLiteral("没有需要恢复的息屏/常亮设置"));
        return;
    }
    adb->shell(serial, cmd,
               [cb, serial](bool ok, const QByteArray &, const QByteArray &err) {
                   if (ok) {
                       if (pendingTimeoutFor(serial) > 0)
                           Settings::clearPendingScreenTimeout();
                       if (pendingStayOnFor(serial) >= 0)
                           Settings::clearPendingStayOn();
                   }
                   if (cb)
                       cb(ok, ok ? QStringLiteral("已恢复手机息屏时间与充电常亮设置")
                                 : QStringLiteral("恢复息屏/常亮设置失败：%1")
                                       .arg(QString::fromUtf8(err).trimmed().left(120)));
               },
               15000);
}

bool restoreScreenTimeoutBlocking(const QString &serial)
{
    if (serial.isEmpty())
        return false;
    const QString cmd = restoreCommandFor(serial);
    if (cmd.isEmpty())
        return false;
    QProcess proc;
    proc.start(AdbManager::adbPath(),
               {QStringLiteral("-s"), serial, QStringLiteral("shell"), cmd});
    const bool done = proc.waitForFinished(2000);
    const bool ok = done && proc.exitCode() == 0;
    if (ok) {
        if (pendingTimeoutFor(serial) > 0)
            Settings::clearPendingScreenTimeout();
        if (pendingStayOnFor(serial) >= 0)
            Settings::clearPendingStayOn();
    }
    return ok;
}

void startHeartbeat(AdbManager *adb, const QString &serial, const QString &session)
{
    ++g_gen;
    g_busy = false;
    g_adb = adb;
    g_serial = serial;
    g_session = session.isEmpty() ? QStringLiteral("session") : session;
    QTimer *timer = heartbeatTimer();
    timer->stop();
    QObject::disconnect(timer, nullptr, nullptr, nullptr);
    QObject::connect(timer, &QTimer::timeout, timer, []() { onTick(); });
    if (adb && !serial.isEmpty()) {
        timer->start();
        sendOnce(true);   // 立即发一次，缩短插件布防前的空窗
    }
}

void stopHeartbeat(AdbManager *adb, const QString &serial, bool disarm)
{
    QTimer *timer = heartbeatTimer();
    timer->stop();
    ++g_gen;
    g_busy = false;
    if (disarm && adb && !serial.isEmpty()) {
        const QString cmd = heartbeatCommand(false);
        adb->shell(serial, cmd, nullptr, 5000);
    }
    g_adb = nullptr;
    g_serial.clear();
    g_session.clear();
}

} // namespace DeviceGuard