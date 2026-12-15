#pragma once

#include <QString>
#include <functional>

class AdbManager;

// 输入法切换的公共实现：控制面板的按钮和主窗口的"自动安装/停止恢复"共用同一套 ADB 序列，
// 避免因为控制面板还没被创建（抽屉没打开过）而让自动流程静默失效。
namespace ImeHelper {

inline constexpr const char *kImeId = "com.scrcpy.imeassistant/.AdbIME";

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

} // namespace ImeHelper