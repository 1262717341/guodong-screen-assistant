## 果冻投屏助手 v5.2.5（2026-12-16）

### 本次更新

- 安装向导按 5.0 网页版规则补上安装前清理与「先卸载再安装」：
  - 安装前枚举并结束 `ScrcpyNative.exe`、`adb.exe`（每轮间隔 700 ms，最多 3 轮），仍有残留弹「重试 / 取消」，避免覆盖安装时文件被占用卡住
  - 自动静默卸载旧版本后再全新安装
- 托盘右键「关闭程序」退出时同步执行 `adb kill-server`，不再残留后台 `adb.exe` 进程

### 下载

- `guodong-5.2.5-portable.zip`
- `guodong-5.2.5-setup-x64.exe`
- `v5.2.5-SHA256.txt`
- `v5.2.5-test-report.md`