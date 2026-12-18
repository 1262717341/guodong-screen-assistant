#pragma once

#include <QString>
#include <functional>

class AdbManager;

// 手机端「会话保护」：两件事都不是输入法本身，但都依赖同一条 adb 通道与同一套快照机制，
// 放在一起由主窗口在投屏开始 / 停止 / 失败 / 重连 / 关窗时统一调用：
//   1) 投屏前记下手机原始息屏时间（scrcpy-server 的 stay_awake=true 会把 SCREEN_OFF_TIMEOUT
//      改到最大值，服务端被强杀时它自己不会恢复），停止/断线后写回；
//   2) 投屏期间每 2 秒给手机插件「果冻投屏输入助手」发一次心跳（并带上原输入法、原息屏时间），
//      电脑端异常断开时由手机端看门狗（5 秒无心跳）自动恢复输入法与息屏时间。
namespace DeviceGuard {

// 投屏前同步读取 `settings get system screen_off_timeout` 并记录 <serial>|<ms>。
// 已有同一台设备的快照时不覆盖（那才是最初的原值）；enabled=false 或读取失败直接跳过。
void snapshotScreenTimeoutBlocking(const QString &serial, bool enabled);

// 记录里属于这台机器的原息屏时间（毫秒）；没有记录返回 -1
int pendingTimeoutFor(const QString &serial);

// 把息屏时间写回手机，成功后清掉记录。cb 可为空
void restoreScreenTimeout(AdbManager *adb, const QString &serial,
                          std::function<void(bool, const QString &)> cb = nullptr);

// 关窗时用：同步写回，成功返回 true
bool restoreScreenTimeoutBlocking(const QString &serial);

// 开始 / 停止每 2 秒一次的心跳。disarm=true 时额外通知手机端看门狗解除布防（正常停止已由
// 电脑端恢复，不再让它 5 秒后重复写一遍）；异常断开不要 disarm，交给看门狗兜底。
void startHeartbeat(AdbManager *adb, const QString &serial, const QString &session);
void stopHeartbeat(AdbManager *adb, const QString &serial, bool disarm);

} // namespace DeviceGuard