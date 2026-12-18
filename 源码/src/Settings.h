#pragma once

#include <QSettings>
#include <QString>

// 轻量配置：全部落在 HKCU\Software\ScrcpyNative
class Settings
{
public:
    static QSettings &store()
    {
        static QSettings s(QStringLiteral("ScrcpyNative"), QStringLiteral("ScrcpyNative"));
        return s;
    }

    static QString theme() { return store().value("ui/theme", "warm").toString(); }
    static void setTheme(const QString &v) { store().setValue("ui/theme", v); }

    // 自定义强调色 / 背景色（空 = 用皮肤预设）
    static QString customAccent() { return store().value("ui/accent").toString(); }
    static void setCustomAccent(const QString &v) { store().setValue("ui/accent", v); }
    static QString customBg() { return store().value("ui/bg").toString(); }
    static void setCustomBg(const QString &v) { store().setValue("ui/bg", v); }

    // 工具轨在左还是右
    static bool sidebarRight() { return store().value("ui/sidebarRight", false).toBool(); }
    static void setSidebarRight(bool v) { store().setValue("ui/sidebarRight", v); }

    // 窗口位置与尺寸：下次启动直接回到原处，不用每次都拖
    static QByteArray windowGeometry() { return store().value("ui/geometry").toByteArray(); }
    static void setWindowGeometry(const QByteArray &v) { store().setValue("ui/geometry", v); }

    // 用系统标题栏（拖动/吸附全交给 Windows），默认开启：
    // 标题栏跟界面同色后不再割裂，换来原生的拖动、双击最大化、贴边吸附和任务栏菜单
    static bool useSystemFrame() { return store().value("ui/systemFrame", true).toBool(); }
    static void setUseSystemFrame(bool v) { store().setValue("ui/systemFrame", v); }

    static int maxSize() { return store().value("video/maxSize", 1280).toInt(); }
    static void setMaxSize(int v) { store().setValue("video/maxSize", v); }

    static int bitRate() { return store().value("video/bitRate", 8000000).toInt(); }
    static void setBitRate(int v) { store().setValue("video/bitRate", v); }

    static int maxFps() { return store().value("video/maxFps", 60).toInt(); }
    static void setMaxFps(int v) { store().setValue("video/maxFps", v); }

    // display / camera_front / camera_back
    static QString videoSource() { return store().value("video/source", "display").toString(); }
    static void setVideoSource(const QString &v) { store().setValue("video/source", v); }

    // 声音输出三态：both=手机+电脑 / pc=仅电脑（手机静音） / phone=仅手机（电脑不转发）
    static QString audioMode() { return store().value("video/audioMode", "both").toString(); }
    static void setAudioMode(const QString &v) { store().setValue("video/audioMode", v); }

    // 投屏时把手机静音（旧版遗留字段，保留兼容）
    static bool phoneMute() { return store().value("video/phoneMute", false).toBool(); }
    static void setPhoneMute(bool v) { store().setValue("video/phoneMute", v); }

    // 被 ADB 输入法顶掉的原输入法：写入 <serial>|<imeId>，正常停止或下次启动时恢复
    static QString pendingIme() { return store().value("ime/pending").toString(); }
    static void setPendingIme(const QString &v) { store().setValue("ime/pending", v); }
    static void clearPendingIme() { store().remove("ime/pending"); }

    // 被 scrcpy-server（stay_awake）改大的原息屏时间：写入 <serial>|<毫秒>，停止/断线/关窗时写回
    static QString pendingScreenTimeout() { return store().value("screen/pending").toString(); }
    static void setPendingScreenTimeout(const QString &v) { store().setValue("screen/pending", v); }
    static void clearPendingScreenTimeout() { store().remove("screen/pending"); }

    // 被 scrcpy-server（stay_awake）改掉的「充电时保持唤醒」原值：<serial>|<0..7>，-1 表示无记录
    static QString pendingStayOn() { return store().value("stay/pending").toString(); }
    static void setPendingStayOn(const QString &v) { store().setValue("stay/pending", v); }
    static void clearPendingStayOn() { store().remove("stay/pending"); }

    // 已通过电脑端安装/升级过的插件 APK 版本号（versionName）；与内置 APK 不一致时自动重装一次
    static QString installedImeVersion() { return store().value("ime/apkVersion").toString(); }
    static void setInstalledImeVersion(const QString &v) { store().setValue("ime/apkVersion", v); }

    static bool stayAwake() { return store().value("video/stayAwake", true).toBool(); }
    static void setStayAwake(bool v) { store().setValue("video/stayAwake", v); }

    static bool showTouches() { return store().value("video/showTouches", false).toBool(); }
    static void setShowTouches(bool v) { store().setValue("video/showTouches", v); }

    // 启动时关闭屏幕（连上就熄屏，画面照投）
    static bool turnScreenOff() { return store().value("video/turnScreenOff", false).toBool(); }
    static void setTurnScreenOff(bool v) { store().setValue("video/turnScreenOff", v); }

    // 关闭投屏时熄屏（停止时顺手锁屏）
    static bool screenOffOnClose() { return store().value("video/screenOffOnClose", false).toBool(); }
    static void setScreenOffOnClose(bool v) { store().setValue("video/screenOffOnClose", v); }

    // 中文输入插件：连接时自动安装并启用
    static bool imeAuto() { return store().value("ime/auto", true).toBool(); }
    static void setImeAuto(bool v) { store().setValue("ime/auto", v); }

    static QString lastSerial() { return store().value("device/lastSerial").toString(); }
    static void setLastSerial(const QString &v) { store().setValue("device/lastSerial", v); }

    static QString lastWirelessHost() { return store().value("device/wirelessHost").toString(); }
    static void setLastWirelessHost(const QString &v) { store().setValue("device/wirelessHost", v); }

    static bool logVisible() { return store().value("ui/logVisible", true).toBool(); }
    static void setLogVisible(bool v) { store().setValue("ui/logVisible", v); }

    // 六个可自定义快捷键（Alt+P / Alt+O / Alt+M / Alt+I / Alt+U / Alt+X 为默认）
    static QString hotkey(const QString &id, const QString &def)
    {
        return store().value(QStringLiteral("ui/hotkey_") + id, def).toString();
    }
    static void setHotkey(const QString &id, const QString &v)
    {
        store().setValue(QStringLiteral("ui/hotkey_") + id, v);
    }
    static void resetHotkeys()
    {
        for (const QString &id : {QStringLiteral("fullscreen"), QStringLiteral("mute"),
                                  QStringLiteral("flip"), QStringLiteral("focus"),
                                  QStringLiteral("rail"), QStringLiteral("stop")})
            store().remove(QStringLiteral("ui/hotkey_") + id);
    }

    static QString lastDownloadDir()
    {
        return store().value("file/lastDir", QString()).toString();
    }
    static void setLastDownloadDir(const QString &v) { store().setValue("file/lastDir", v); }

    // 一次性修正历史默认值：早期版本把画质默认写成「原始分辨率 + 32 Mbps」，
    // 在原生版上等于同时把解码、像素转换、USB 带宽顶满，表现就是
    // 「明明是同一个手机，延迟却是网页版的好几倍」。只要当前值还等于那组旧默认，
    // 就认为用户没主动挑过，改回网页版验证过的 1280 / 60 / 8 Mbps。
    static void migrateQualityOnce()
    {
        if (store().value("ui/migratedQualityV3", false).toBool())
            return;
        if (maxSize() == 0 && bitRate() >= 32000000) {
            setMaxSize(1280);
            setBitRate(8000000);
        }
        if (maxFps() <= 0)
            setMaxFps(60);
        store().setValue("ui/migratedQualityV3", true);
    }
};
