#include "DeviceGuard.h"

#include "AdbManager.h"
#include "ImeHelper.h"
#include "Settings.h"

#include <QPointer>
#include <QProcess>
#include <QStringList>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace DeviceGuard {

namespace {

QPointer<AdbManager> g_adb;
QString g_serial;
QString g_session;
// 常驻的手机端心跳循环：整场投屏只起一个 adb.exe，2 秒一次的节拍全在手机 sh 里跑。
// 旧实现是 PC 每 2 秒起一次 adb.exe + 手机端跑两次 Java `am`（app_process），
// 每次都要冷启动一个 JVM，正好每 2 秒在手机上制造一次掉帧、在 PC 上阻塞一次 GUI 线程。
QProcess *g_loop = nullptr;
#ifdef Q_OS_WIN
// 把常驻 adb 子进程放进「父进程关闭即整组终止」的 Job：主程序哪怕被强杀/崩溃，
// 系统也会收走 adb.exe，手机端心跳立刻中断，看门狗 5 秒后照常恢复输入法与息屏设置。
// 否则孤儿 adb.exe 会继续替死掉的电脑端发心跳，看门狗永远不触发。
HANDLE g_job = nullptr;
#endif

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
    // 早先某次异常退出把 7 记成了 pending，之后每次恢复都写回 7，等于永久污染；
    // 这里把 7 统一当作原值 0（Android 默认关闭充电常亮）处理并会在恢复后清掉记录。
    if (v == 7)
        return 0;
    return v;
}

QString pendingRaw()
{
    return Settings::pendingScreenTimeout();
}

int pendingTimeoutRaw(const QString &serial)
{
    return parsePendingInt(pendingRaw(), serial, false);
}

QString shellQuote(const QString &s)
{
    QString q = s;
    q.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + q + QLatin1Char('\'');
}

QString restoreCommandFor(const QString &serial)
{
    QStringList cmds;
    const int ms = pendingTimeoutRaw(serial);
    if (ms > 0)
        cmds << QStringLiteral("settings put system screen_off_timeout %1").arg(ms);
    const int stay = pendingStayOnFor(serial);
    if (stay >= 0)
        cmds << QStringLiteral("settings put global stay_on_while_plugged_in %1").arg(stay);
    return cmds.join(QStringLiteral("; "));
}

// 用 /system/bin/cmd（原生 binder 客户端）代替 am：不启动 app_process，手机端几乎零开销
QString heartbeatCommand(bool beat)
{
    QStringList parts;
    // ① 新版插件（v5.2.2+）：WatchdogService 导出，shell 直接拉起前台服务，不受 Android 12+
    //    「后台不能启动前台服务」限制；服务已运行时重复 start 只是再送一次 onStartCommand。
    QString svc = QStringLiteral("cmd activity start-foreground-service -n com.scrcpy.imeassistant/.WatchdogService");
    // ② 兼容旧版插件（v5.2.1）：它只注册了导出的 HeartbeatReceiver 广播，这里照样发一份，
    //    让未升级的插件至少能按原逻辑工作；新版同时还能在广播里直接落盘 Prefs。
    QString bcast = QStringLiteral("cmd activity broadcast -n com.scrcpy.imeassistant/.HeartbeatReceiver "
                                   "-a com.scrcpy.ime.HEARTBEAT");
    if (beat) {
        const QString ime = ImeHelper::pendingFor(g_serial);
        const int timeout = pendingTimeoutRaw(g_serial);
        const QString extraSession =
            QStringLiteral(" --es session %1 --ez beat true").arg(shellQuote(g_session));
        svc += extraSession;
        bcast += extraSession;
        if (!ime.isEmpty()) {
            const QString e = QStringLiteral(" --es ime %1").arg(shellQuote(ime));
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

void killLoop()
{
#ifdef Q_OS_WIN
    if (g_job) {
        // KILL_ON_JOB_CLOSE：关掉句柄即连带结束 adb.exe
        CloseHandle(g_job);
        g_job = nullptr;
    }
#endif
    if (!g_loop)
        return;
    QProcess *p = g_loop;
    g_loop = nullptr;
    p->disconnect();
    if (p->state() != QProcess::NotRunning) {
        p->kill();
        p->waitForFinished(200);
    }
    delete p;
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
    if (ok && ms > 0 && ms < 2000000000 && pendingTimeoutRaw(serial) <= 0)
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
    return pendingTimeoutRaw(serial);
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
    killLoop();
    g_adb = adb;
    g_serial = serial;
    g_session = session.isEmpty() ? QStringLiteral("session") : session;
    if (!adb || serial.isEmpty())
        return;

    const QString script = QStringLiteral("while true; do %1; sleep 2; done").arg(heartbeatCommand(true));

    auto *proc = new QProcess;
    g_loop = proc;
    proc->setProgram(AdbManager::adbPath());
    proc->setArguments({QStringLiteral("-s"), serial, QStringLiteral("shell"), script});
    proc->setStandardOutputFile(QProcess::nullDevice());
    proc->setStandardErrorFile(QProcess::nullDevice());
#ifdef Q_OS_WIN
    if (!g_job) {
        g_job = CreateJobObjectW(nullptr, nullptr);
        if (g_job) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
            info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &info, sizeof(info));
        }
    }
    QObject::connect(proc, &QProcess::started, proc, [proc]() {
        if (g_loop != proc || !g_job || proc->processId() == 0)
            return;
        HANDLE h = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, DWORD(proc->processId()));
        if (h) {
            AssignProcessToJobObject(g_job, h);
            CloseHandle(h);
        }
    });
#endif
    proc->start();
}

void stopHeartbeat(AdbManager *adb, const QString &serial, bool disarm)
{
    killLoop();
    if (disarm && adb && !serial.isEmpty()) {
        const QString cmd = heartbeatCommand(false);
        adb->shell(serial, cmd, nullptr, 5000);
    }
    g_adb = nullptr;
    g_serial.clear();
    g_session.clear();
}

} // namespace DeviceGuard