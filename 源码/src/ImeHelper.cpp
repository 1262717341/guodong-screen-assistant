#include "ImeHelper.h"

#include "AdbManager.h"
#include "ScrcpySession.h"
#include "Settings.h"

#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QPointer>
#include <QProcess>
#include <QQueue>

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

bool hasNonAscii(const QString &text)
{
    for (const QChar ch : text) {
        if (ch.unicode() > 0x7f)
            return true;
    }
    return false;
}

namespace {

// 刚确认过「手机当前就是插件输入法」的序列号：逐字上屏时少一次 adb 往返。
// 只信很短的一段时间；用户中途在手机上手工切走输入法，过期后重新确认。
QHash<QString, qint64> &imeReadyStamp()
{
    static QHash<QString, qint64> stamps;
    return stamps;
}

void markImeReady(const QString &serial)
{
    if (!serial.isEmpty())
        imeReadyStamp().insert(serial, QDateTime::currentMSecsSinceEpoch());
}

void clearImeReady(const QString &serial)
{
    imeReadyStamp().remove(serial);
}

bool imeRecentlyReady(const QString &serial)
{
    const auto it = imeReadyStamp().constFind(serial);
    if (it == imeReadyStamp().constEnd())
        return false;
    return QDateTime::currentMSecsSinceEpoch() - it.value() < 10000;
}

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
                              [cb, serial](bool ok, const QByteArray &out, const QByteArray &err) {
                                  const QString text = QString::fromUtf8(ok ? out : err).trimmed();
                                  if (ok)
                                      markImeReady(serial);
                                  if (cb)
                                      cb(ok, ok ? QStringLiteral("已切换到中文输入插件")
                                                : QStringLiteral("切换失败：%1").arg(text.left(120)));
                              },
                              15000);
               },
               15000);
}

// ---------- 文字上屏队列（与旧版 v5.0 的 sendTextSmart 同一套规则） ----------

struct TextJob {
    QPointer<AdbManager> adb;
    QPointer<ScrcpySession> session;
    QString serial;
    QString text;
    std::function<void(bool, const QString &)> cb;
    bool clipboardFallback = true;
};

QQueue<TextJob> &textQueue()
{
    static QQueue<TextJob> q;
    return q;
}

bool &textBusy()
{
    static bool busy = false;
    return busy;
}

void pumpTextQueue();

void completeTextJob(const TextJob &job, bool ok, const QString &message)
{
    if (job.cb)
        job.cb(ok, message);
    textBusy() = false;
    pumpTextQueue();
}

void fallbackOrFail(const TextJob &job, const QString &reason)
{
    if (job.clipboardFallback && job.session && job.session->isStreaming()) {
        job.session->sendClipboard(job.text, true);
        completeTextJob(job, true, QStringLiteral("中文已尝试走剪贴板"));
        return;
    }
    const QString why = reason.trimmed().isEmpty() ? QStringLiteral("未知错误") : reason.trimmed();
    completeTextJob(job, false, QStringLiteral("中文上屏失败：%1").arg(why.left(100)));
}

// 插件收到 ADB_INPUT_B64 后用 InputConnection.commitText 整段写到手机输入框
void broadcastTextJob(const TextJob &job)
{
    if (!job.adb) {
        fallbackOrFail(job, QStringLiteral("adb 已关闭"));
        return;
    }
    const QString b64 = QString::fromLatin1(job.text.toUtf8().toBase64());
    job.adb->shell(job.serial,
                   QStringLiteral("am broadcast -a ADB_INPUT_B64 --es msg %1").arg(b64),
                   [job](bool ok, const QByteArray &out, const QByteArray &err) {
                       const QString all = QString::fromUtf8(out + '\n' + err).trimmed();
                       if (ok && !all.contains(QStringLiteral("Error"), Qt::CaseInsensitive)) {
                           completeTextJob(job, true, QStringLiteral("已上屏"));
                           return;
                       }
                       // 广播失败很可能是输入法被切走了：清掉「已就绪」缓存，下次重新确认
                       clearImeReady(job.serial);
                       fallbackOrFail(job, all);
                   },
                   15000);
}

void ensureImeThenBroadcast(const TextJob &job)
{
    AdbManager *adb = job.adb;
    if (!adb || job.serial.isEmpty()) {
        fallbackOrFail(job, QStringLiteral("请先连接设备"));
        return;
    }
    // ① 已经确认手机当前停在插件输入法：直接广播
    if (imeRecentlyReady(job.serial)) {
        broadcastTextJob(job);
        return;
    }
    const QString serial = job.serial;
    adb->shell(serial, QStringLiteral("settings get secure default_input_method"),
               [job](bool ok, const QByteArray &out, const QByteArray &) {
                   QString cur = QString::fromUtf8(out).trimmed();
                   if (cur.startsWith(QLatin1Char('"')))
                       cur = cur.mid(1);
                   if (cur.endsWith(QLatin1Char('"')))
                       cur.chop(1);
                   if (ok && cur == QString::fromLatin1(kImeId)) {
                       markImeReady(job.serial);
                       broadcastTextJob(job);
                       return;
                   }
                   AdbManager *adb = job.adb;
                   if (!adb) {
                       fallbackOrFail(job, QStringLiteral("adb 已关闭"));
                       return;
                   }
                   // ② 插件装了没有：没装走安装流程，装了就直接启用并切过去
                   adb->shell(job.serial,
                              QStringLiteral("pm list packages com.scrcpy.imeassistant"),
                              [job](bool ok2, const QByteArray &out2, const QByteArray &) {
                                  if (!ok2 || !QString::fromUtf8(out2).contains(
                                                   QStringLiteral("package:com.scrcpy.imeassistant"))) {
                                      install(job.adb, job.serial,
                                              [job](bool ok3, const QString &text3) {
                                                  if (ok3)
                                                      broadcastTextJob(job);
                                                  else
                                                      fallbackOrFail(job, text3);
                                              });
                                      return;
                                  }
                                  rememberCurrent(job.adb, job.serial, [job]() {
                                      switchTo(job.adb, job.serial,
                                               [job](bool ok3, const QString &text3) {
                                                   if (ok3)
                                                       broadcastTextJob(job);
                                                   else
                                                       fallbackOrFail(job, text3);
                                               });
                                  });
                              },
                              15000);
               },
               15000);
}

void pumpTextQueue()
{
    if (textBusy())
        return;
    while (!textQueue().isEmpty()) {
        TextJob job = textQueue().dequeue();
        if (job.text.isEmpty())
            continue;
        // 纯 ASCII / 数字 / 符号：scrcpy 文本注入，不碰输入法、不破坏手机侧按键
        if (!hasNonAscii(job.text)) {
            if (job.session && job.session->isStreaming())
                job.session->sendText(job.text);
            if (job.cb)
                job.cb(true, QString());
            continue;
        }
        textBusy() = true;
        ensureImeThenBroadcast(job);
        return;
    }
    textBusy() = false;
}

} // namespace

void sendTextSmart(AdbManager *adb, ScrcpySession *session, const QString &serial,
                   const QString &text,
                   std::function<void(bool, const QString &)> cb,
                   bool allowClipboardFallback)
{
    if (text.isEmpty()) {
        if (cb)
            cb(true, QString());
        return;
    }
    TextJob job;
    job.adb = adb;
    job.session = session;
    job.serial = serial;
    job.text = text;
    job.cb = std::move(cb);
    job.clipboardFallback = allowClipboardFallback;
    textQueue().enqueue(job);
    pumpTextQueue();
}

const QString &kGrantCmd()
{
    static const QString cmd = QStringLiteral(
        "pm grant com.scrcpy.imeassistant android.permission.WRITE_SECURE_SETTINGS; "
        "cmd appops set com.scrcpy.imeassistant android:write_settings allow; "
        "pm grant com.scrcpy.imeassistant com.android.permission.GET_INSTALLED_APPS");
    return cmd;
}

// 授权 → 记下原输入法 → 切到插件；切换成功才把「已装版本」写成内置 APK 版本
void grantAndSwitch(AdbManager *adb, const QString &serial,
                    std::function<void(bool, const QString &)> cb)
{
    adb->shell(serial, kGrantCmd(),
               [adb, serial, cb](bool, const QByteArray &, const QByteArray &) {
                   rememberCurrent(adb, serial, [adb, serial, cb]() {
                       switchTo(adb, serial, [cb](bool ok, const QString &text) {
                           if (ok)
                               Settings::setInstalledImeVersion(
                                   QString::fromLatin1(kImeApkVersion));
                           if (cb)
                               cb(ok, text);
                       });
                   });
               },
               15000);
}

void install(AdbManager *adb, const QString &serial,
             std::function<void(bool, const QString &)> cb)
{
    if (!adb || serial.isEmpty()) {
        if (cb)
            cb(false, QStringLiteral("请先连接设备"));
        return;
    }
    // 短时间重连（例如切换画质自动重连）：上一条会话刚确认过插件是最新版且正在使用，
    // 不用再跑两条 adb shell 去查包名和默认输入法，直接放行，避免首帧阶段多两次手机端命令。
    if (Settings::installedImeVersion() == QString::fromLatin1(kImeApkVersion)
        && imeRecentlyReady(serial)) {
        if (cb)
            cb(true, QStringLiteral("中文输入插件已就绪"));
        return;
    }
    // 先看插件装没装、是不是内置的最新版：
    // 已装且版本一致时不再 push + pm install -r（以前每次投屏首帧后都会重装一遍，
    // 手机端 PackageManager 安装恰好撞上刚开始推流，首几秒最容易掉帧）。
    adb->shell(serial, QStringLiteral("pm list packages com.scrcpy.imeassistant"),
               [adb, serial, cb](bool ok, const QByteArray &out, const QByteArray &) {
                   const bool installed =
                       ok && QString::fromUtf8(out).contains(
                                 QStringLiteral("package:com.scrcpy.imeassistant"));
                   const bool sameVersion =
                       installed
                       && Settings::installedImeVersion()
                              == QString::fromLatin1(kImeApkVersion);
                   if (sameVersion) {
                       // 已是最新版本：只需确认当前默认输入法，已经是插件就完全不打扰手机
                       adb->shell(
                           serial, QStringLiteral("settings get secure default_input_method"),
                           [adb, serial, cb](bool ok2, const QByteArray &out2,
                                             const QByteArray &) {
                               QString cur = QString::fromUtf8(out2).trimmed();
                               if (cur.startsWith(QLatin1Char('"')))
                                   cur = cur.mid(1);
                               if (cur.endsWith(QLatin1Char('"')))
                                   cur.chop(1);
                               if (ok2 && cur == QString::fromLatin1(kImeId)) {
                                   markImeReady(serial);
                                   if (cb)
                                       cb(true, QStringLiteral("中文输入插件已就绪"));
                                   return;
                               }
                               grantAndSwitch(adb, serial, cb);
                           },
                           15000);
                       return;
                   }

                   const QString apk =
                       AdbManager::assetsDir() + QStringLiteral("/ime-assistant.apk");
                   if (!QFile::exists(apk)) {
                       if (cb)
                           cb(false, QStringLiteral("缺少 ime-assistant.apk，无法安装中文输入插件"));
                       return;
                   }
                   const QString remote = QStringLiteral("/data/local/tmp/ime-assistant.apk");
                   adb->run({QStringLiteral("-s"), serial, QStringLiteral("push"), apk, remote},
                            [adb, serial, remote, cb](bool ok3, const QByteArray &,
                                                      const QByteArray &err) {
                                if (!ok3) {
                                    if (cb)
                                        cb(false, QStringLiteral("推送失败：%1")
                                                      .arg(QString::fromUtf8(err).trimmed()
                                                               .left(120)));
                                    return;
                                }
                                adb->shell(serial,
                                           QStringLiteral("pm install -r %1").arg(remote),
                                           [adb, serial, cb](bool ok4, const QByteArray &out4,
                                                             const QByteArray &err4) {
                                               const QString text = QString::fromUtf8(
                                                                        ok4 ? out4 : err4)
                                                                        .trimmed();
                                               if (!ok4
                                                   || !text.contains(
                                                       QStringLiteral("Success"))) {
                                                   if (cb)
                                                       cb(false, QStringLiteral("安装失败：%1")
                                                                     .arg(text.left(120)));
                                                   return;
                                               }
                                               grantAndSwitch(adb, serial, cb);
                                           },
                                           60000);
                            },
                            60000);
               },
               15000);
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
    adb->shell(serial, cmd, [cb, serial](bool ok, const QByteArray &, const QByteArray &err) {
        if (ok) {
            Settings::clearPendingIme();
            clearImeReady(serial);
        }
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
    if (ok) {
        Settings::clearPendingIme();
        clearImeReady(serial);
    }
    return ok;
}

} // namespace ImeHelper