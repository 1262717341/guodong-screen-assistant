#pragma once

#include <QString>
#include <functional>

class AdbManager;
class ScrcpySession;

// 输入法切换的公共实现：控制面板的按钮和主窗口的"自动安装/停止恢复"共用同一套 ADB 序列，
// 避免因为控制面板还没被创建（抽屉没打开过）而让自动流程静默失效。
namespace ImeHelper {

inline constexpr const char *kImeId = "com.scrcpy.imeassistant/.AdbIME";
// 与 ime-app/app/build.gradle 的 versionName 保持一致；不一致时连接会自动重装一次
inline constexpr const char *kImeApkVersion = "5.2.2";

// 记录里属于这台机器的原输入法；没有记录返回空
QString pendingFor(const QString &serial);

// 推送并安装插件、记下原输入法、切到插件。cb(ok, 面向用户的文案)
void install(AdbManager *adb, const QString &serial,
             std::function<void(bool, const QString &)> cb);

// 按记录恢复原输入法（没有记录时 ime reset）。cb(ok, 面向用户的文案)
void restore(AdbManager *adb, const QString &serial,
             std::function<void(bool, const QString &)> cb);

// 关窗时用：同步 adb 恢复，成功返回 true
bool restoreBlocking(const QString &serial);

// 是否含非 ASCII 字符（中文、emoji 等）
bool hasNonAscii(const QString &text);

// 把一段文字送进手机当前输入框——沿用旧版 5.0 的规则：
//   纯 ASCII → scrcpy 文本注入（TYPE_INJECT_TEXT，不破坏手机侧按键）；
//   含中文 / emoji → 「果冻投屏输入助手」广播 ADB_INPUT_B64（commitText，不走剪贴板）；
//   插件没装 / 没启用会先自动安装、启用并切过去；
//   广播失败且允许回退时，再用 scrcpy 剪贴板粘贴兜底。
// 多个请求按调用顺序排队，逐字输入不会乱序。cb(ok, 面向用户的文案；纯 ASCII 直接成功时文案为空)
void sendTextSmart(AdbManager *adb, ScrcpySession *session, const QString &serial,
                   const QString &text,
                   std::function<void(bool ok, const QString &message)> cb = nullptr,
                   bool allowClipboardFallback = true);

} // namespace ImeHelper