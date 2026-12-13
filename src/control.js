/**
 * 手机控制 — 对齐 scrcpy control 协议
 * 触控、滚轮、键盘、系统键、通知栏、剪贴板、旋转、电源
 */
import {
  AndroidKeyCode,
  AndroidKeyEventAction,
  AndroidKeyEventMeta,
  AndroidMotionEventAction,
  AndroidMotionEventButton,
  AndroidScreenPowerMode,
  ScrcpyPointerId as PointerId,
} from "@yume-chan/scrcpy";

const FINGER = PointerId.Finger; // -2n
const MAX_TOUCH = 10;

export class DeviceController {
  /**
   * @param {import("@yume-chan/adb-scrcpy").AdbScrcpyClient} client
   * @param {{ width: () => number, height: () => number }} sizeSource
   */
  constructor(client, sizeSource, adb, hooks = {}) {
    this.client = client;
    this.adb = adb;
    this.sizeSource = sizeSource;
    /** Map<pointerId, { x, y, downAt }> */
    this.active = new Map();
    this._textBuf = "";
    this._textTimer = null;
    this._clipWaiters = [];
    this._clipDrained = false;
    /** 最近一次从手机剪贴板流收到的文本 */
    this._lastClipboard = null;
    /** 写入异常回调：(err, where) => void，供页面打日志/提示 */
    this.onError = typeof hooks.onError === "function" ? hooks.onError : () => {};
  }

  _report(err, where) {
    try {
      this.onError(err, where);
    } catch {
      /* 回调自身异常不阻断控制流程 */
    }
  }

  /** 控制通道是否还可用（client/controller 已被清理时为 false） */
  get alive() {
    return !!this.controller;
  }

  /**
   * 写入控制指令并加超时竞速：
   * 无线拥塞 / 连接半开时 writer.write 可能永久 pending，
   * 不超时会把后续所有触控排在同一个挂起 Promise 后面，表现为「点不动」。
   */
  async _write(fn, where) {
    const c = this.controller;
    if (!c) throw new Error("控制通道未连接");
    let timer;
    const timeout = new Promise((_, reject) => {
      timer = setTimeout(() => reject(new Error("控制指令发送超时")), 2000);
    });
    try {
      await Promise.race([fn(c), timeout]);
    } finally {
      clearTimeout(timer);
    }
  }

  /** 持续排空设备→电脑剪贴板流,记录最新值并唤醒等待者 */
  _ensureClipboardDrain() {
    if (this._clipDrained) return;
    const clip = this.client?.clipboard;
    if (!clip) return;
    this._clipDrained = true;
    (async () => {
      const reader = clip.getReader();
      for (;;) {
        const { done, value } = await reader.read();
        if (done) break;
        if (typeof value !== "string") continue;
        this._lastClipboard = value;
        const waiters = this._clipWaiters.splice(0);
        for (const w of waiters) w(value);
      }
    })().catch(() => {});
  }

  /** 等一条新的手机剪贴板值；超时返回 null（并从等待队列里摘掉自己） */
  _waitClipboard(timeoutMs) {
    return new Promise((resolve) => {
      const entry = (v) => {
        clearTimeout(timer);
        resolve(v);
      };
      const timer = setTimeout(() => {
        const i = this._clipWaiters.indexOf(entry);
        if (i >= 0) this._clipWaiters.splice(i, 1);
        resolve(null);
      }, timeoutMs);
      this._clipWaiters.push(entry);
    });
  }

  /**
   * 发送 GET_CLIPBOARD。协议为「1 字节消息类型 + 1 字节 copyKey」，
   * 两者缺一不可：少写 copyKey 会让服务端把下一条消息的类型字节当成 copyKey 吃掉，
   * 从此整条控制流错位，十几秒后抛「Unknown event type」并断开投屏。
   * copyKey: 0 = 不复制，1 = 让手机执行一次复制（KEYCODE_COPY），2 = 剪切。
   */
  async _requestClipboard(copyKey) {
    const c = this.controller;
    if (!c) throw new Error("控制通道未连接");
    await this._write(() => c.write(new Uint8Array([8, copyKey])), "getClipboard");
  }

  /** 主动读取手机剪贴板,返回文本;超时返回 null */
  async getDeviceClipboard(timeoutMs = 1500) {
    const c = this.client?.controller;
    if (!c) throw new Error("ADB 未连接");
    if (!this.client?.clipboard) throw new Error("剪贴板流不可用");
    this._ensureClipboardDrain();
    // 服务端默认开着剪贴板自动同步：内容一变就主动推过来，这里直接用最近一次收到的值
    if (this._lastClipboard != null) return this._lastClipboard;
    const wait = this._waitClipboard(timeoutMs);
    await this._requestClipboard(0);
    return await wait;
  }

  /**
   * 让手机执行一次「复制」，再把手机剪贴板读回来。
   * 复制交给服务端的 copyKey=1（等价于按一次 KEYCODE_COPY，Android 7+ 对输入框最直接），
   * 读不到再退回 Ctrl+C 组合键，兼容只认组合键、不认 KEYCODE_COPY 的应用。
   * 返回 null 表示没读到。
   */
  async copySelection() {
    const c = this.controller;
    if (!c) throw new Error("控制通道未连接");
    this._ensureClipboardDrain();
    const wait = this._waitClipboard(800);
    await this._requestClipboard(1);
    let text = await wait;
    if (text == null) {
      await this.tapKey(AndroidKeyCode.KeyC, AndroidKeyEventMeta.Ctrl);
      text = await this._waitClipboard(700);
    }
    return text;
  }

  get controller() {
    return this.client?.controller ?? null;
  }

  _dims() {
    const w = this.sizeSource?.width?.() || 0;
    const h = this.sizeSource?.height?.() || 0;
    return { w, h };
  }

  /** 画布坐标 → 设备像素坐标（支持旋转与镜像） */
  toDevice(clientX, clientY, el) {
    const { w, h } = this._dims();
    if (!w || !h) return { x: 0, y: 0 };
    const rect = el.getBoundingClientRect();
    if (!rect.width || !rect.height) return { x: 0, y: 0 };

    // 画布按帧比例精确排版（object-fit: fill），旋转/镜像都只是绕中心的 CSS transform。
    // 因此以「变换后外框的中心」为原点，先按屏幕空间逆变换回画布本地坐标：
    // 镜像 scaleX(-1) 在屏幕空间最后施加（transform 串里写在最左边），逆变换先把它抵消；
    // 再按旋转角逆时针转回；最后除以元素布局尺寸得到 0~1 归一化位置。
    // 变换不改中心，所以 rect 中心与未变换时的中心重合，旋转 90°/270° 外框宽高互换也不影响。
    const bw = el.offsetWidth || rect.width;
    const bh = el.offsetHeight || rect.height;
    const centerX = rect.left + rect.width / 2;
    const centerY = rect.top + rect.height / 2;
    let dx = clientX - centerX;
    let dy = clientY - centerY;
    if (el.dataset.flip === "1") {
      dx = -dx;
    }
    const rot = ((Number(el.dataset.rotate || 0) % 360) + 360) % 360;
    if (rot) {
      const rad = (rot * Math.PI) / 180;
      const cos = Math.cos(rad);
      const sin = Math.sin(rad);
      const lx = dx * cos + dy * sin;
      const ly = -dx * sin + dy * cos;
      dx = lx;
      dy = ly;
    }

    let nx = dx / bw + 0.5;
    let ny = dy / bh + 0.5;
    nx = Math.min(1, Math.max(0, nx));
    ny = Math.min(1, Math.max(0, ny));
    return { x: nx * w, y: ny * h };
  }

  async touch(action, pointerId, x, y, pressure = 1, buttons = AndroidMotionEventButton.Primary) {
    const { w, h } = this._dims();
    await this._write(
      (c) =>
        c.injectTouch({
          action,
          pointerId: BigInt(pointerId) & 0xffffffffffffffffn,
          pointerX: x,
          pointerY: y,
          videoWidth: w,
          videoHeight: h,
          pressure,
          buttons,
        }),
      "touch"
    );
  }

  async pointerDown(pointerId, x, y) {
    // 上一次按压没收到 up（窗口失焦 / 指针移出 / 写入异常残留）：
    // 先补发 Cancel 清掉设备端旧态，再重新 Down，否则会被降级成 Move，点不出点击。
    const stale = this.active.get(pointerId);
    if (stale) {
      this.active.delete(pointerId);
      try {
        await this.touch(AndroidMotionEventAction.Cancel, pointerId, stale.x, stale.y, 0);
      } catch (e) {
        this._report(e, "pointerDown-cancel-stale");
      }
    }
    if (this.active.size >= MAX_TOUCH) return;
    this.active.set(pointerId, { x, y, downAt: Date.now() });
    try {
      await this.touch(AndroidMotionEventAction.Down, pointerId, x, y);
    } catch (e) {
      // 写入失败必须清掉本地按压态，否则该指针会一直卡在「已按下」
      this.active.delete(pointerId);
      this._report(e, "pointerDown");
    }
  }

  async pointerMove(pointerId, x, y) {
    const last = this.active.get(pointerId);
    if (!last) return;
    this.active.set(pointerId, { x, y, downAt: last.downAt });
    try {
      await this.touch(AndroidMotionEventAction.Move, pointerId, x, y);
    } catch (e) {
      this._report(e, "pointerMove");
    }
  }

  async pointerUp(pointerId) {
    const last = this.active.get(pointerId);
    if (!last) return;
    this.active.delete(pointerId);
    try {
      await this.touch(AndroidMotionEventAction.Up, pointerId, last.x, last.y, 0);
    } catch (e) {
      this._report(e, "pointerUp");
    }
  }

  async pointerCancel(pointerId) {
    const last = this.active.get(pointerId);
    if (!last) return;
    this.active.delete(pointerId);
    try {
      await this.touch(AndroidMotionEventAction.Cancel, pointerId, last.x, last.y, 0);
    } catch (e) {
      this._report(e, "pointerCancel");
    }
  }

  /** 释放所有残留按压（窗口失焦 / 断线 / 重新绑定前调用） */
  async releaseAllPointers() {
    for (const id of [...this.active.keys()]) {
      await this.pointerCancel(id).catch(() => {});
    }
    this.active.clear();
  }

  async scroll(x, y, dx, dy) {
    const { w, h } = this._dims();
    try {
      await this._write((c) =>
        c.injectScroll({
          pointerX: x,
          pointerY: y,
          videoWidth: w,
          videoHeight: h,
          scrollX: dx,
          scrollY: dy,
          buttons: 0,
        })
      );
    } catch (e) {
      this._report(e, "scroll");
    }
  }

  async key(action, keyCode, metaState = 0) {
    try {
      await this._write((c) =>
        c.injectKeyCode({ action, keyCode, metaState, repeat: 0 })
      );
    } catch (e) {
      this._report(e, "key");
    }
  }

  async tapKey(keyCode, metaState = 0) {
    await this.key(AndroidKeyEventAction.Down, keyCode, metaState);
    await this.key(AndroidKeyEventAction.Up, keyCode, metaState);
  }

  async injectText(text) {
    const c = this.controller;
    const s = text == null ? "" : String(text);
    if (!c || !s) return;
    try {
      await c.injectText(s);
    } catch (e) {
      await this.setClipboardAndPaste(s);
    }
  }

  async back() {
    await this.tapKey(AndroidKeyCode.AndroidBack);
  }
  async home() {
    await this.tapKey(AndroidKeyCode.AndroidHome);
  }
  async recents() {
    await this.tapKey(AndroidKeyCode.AndroidAppSwitch);
  }
  async power() {
    await this.tapKey(AndroidKeyCode.Power);
  }
  async volumeUp() {
    await this.tapKey(AndroidKeyCode.VolumeUp);
  }
  async volumeDown() {
    await this.tapKey(AndroidKeyCode.VolumeDown);
  }
  async menu() {
    await this.tapKey(AndroidKeyCode.ContextMenu);
  }
  async search() {
    await this.tapKey(AndroidKeyCode.AndroidSearch);
  }

  async expandNotifications() {
    await this.controller?.expandNotificationPanel();
  }
  async expandSettings() {
    await this.controller?.expandSettingPanel();
  }
  async collapseNotifications() {
    await this.controller?.collapseNotificationPanel();
  }
  async rotate() {
    await this.controller?.rotateDevice();
  }

  async screenOn() {
    await this.controller?.setScreenPowerMode(AndroidScreenPowerMode.Normal);
  }
  async screenOff() {
    await this.controller?.setScreenPowerMode(AndroidScreenPowerMode.Off);
  }

  async setClipboard(text) {
    const c = this.controller;
    const content = text == null ? "" : String(text);
    if (!c) return;
    // scrcpy 字段名是 content，不是 text
    await c.setClipboard({ content, sequence: 0n, paste: false });
  }

  async setClipboardAndPaste(text) {
    const c = this.controller;
    const content = text == null ? "" : String(text);
    if (!c) return;
    await c.setClipboard({ content, sequence: 0n, paste: true });
  }


  async backspace() {
    await this.tapKey(AndroidKeyCode.Backspace);
  }
  async deleteKey() {
    await this.tapKey(AndroidKeyCode.Delete);
  }
  async enter() {
    await this.tapKey(AndroidKeyCode.Enter);
  }
  async tab() {
    await this.tapKey(AndroidKeyCode.Tab);
  }
  async escape() {
    await this.tapKey(AndroidKeyCode.Escape);
  }
  async pageUp() {
    await this.tapKey(AndroidKeyCode.PageUp);
  }
  async pageDown() {
    await this.tapKey(AndroidKeyCode.PageDown);
  }
  /** 关屏（继续镜像） */
  async screenOffKeepMirror() {
    await this.screenOff();
  }
  /** 亮屏 */
  async wakeUp() {
    await this.screenOn();
  }
  /** 手机快捷键截屏 → 拉到电脑「图片」目录 */
  /** 手机截屏 → 保存到电脑「图片」 */
  /** 手机快捷键截屏 → 拉取同一张图到电脑「图片」 */
  /** 手机快捷键截屏 → 拉取同一张到电脑「图片」 */
  /** 截取当前画面并保存到电脑「图片」 */
  /** 手机相册截屏 + 保存到电脑「图片」，返回路径/缩略图 */
  async phoneScreenshot() {
    const adb = this.adb;
    if (!adb?.subprocess?.noneProtocol) {
      throw new Error("ADB 未连接");
    }
    const run = (argv) =>
      adb.subprocess.noneProtocol.spawnWaitText(argv).then((s) => (s || "").trim());

    // A) 手机系统截屏（尽量进相册）
    try {
      await run(["input", "keyevent", "120"]);
    } catch {
      /* ignore */
    }
    try {
      await run(["input", "keyevent", "KEYCODE_SYSRQ"]);
    } catch {
      /* ignore */
    }
    await new Promise((r) => setTimeout(r, 700));

    // B) screencap 当前画面（保证能取到图）
    const fixed = "/sdcard/scrcpy-web-shot.png";
    try {
      await run(["screencap", "-p", fixed]);
    } catch {
      /* ignore */
    }
    // 让系统相册扫描这张图
    try {
      await run([
        "am",
        "broadcast",
        "-a",
        "android.intent.action.MEDIA_SCANNER_SCAN_FILE",
        "-d",
        "file://" + fixed,
      ]);
    } catch {
      /* ignore */
    }
    await new Promise((r) => setTimeout(r, 200));

    // C) 优先系统新截图，否则 screencap
    let remote = "";
    const dirs = [
      "/sdcard/Pictures/Screenshots",
      "/sdcard/DCIM/Screenshots",
      "/sdcard/Pictures",
    ];
    for (const dir of dirs) {
      try {
        const name = await run([
          "sh",
          "-c",
          "ls -1t " + dir + " 2>/dev/null | grep -E '\\.(png|jpg)$' | head -1",
        ]);
        const n = (name || "").split("\n").map((s) => s.trim()).filter(Boolean).pop();
        const full = n ? dir + "/" + n : "";
        if (full.startsWith("/sdcard/") && /\.(png|jpg|jpeg)$/i.test(full)) {
          remote = full;
          break;
        }
      } catch {
        /* next */
      }
    }
    if (!remote) remote = fixed;

    // D) 拉到电脑
    const sync = await adb.sync();
    let bytes;
    try {
      const stream = sync.read(remote);
      const chunks = [];
      const reader = stream.getReader();
      for (;;) {
        const { done, value } = await reader.read();
        if (done) break;
        if (value) chunks.push(value);
      }
      let total = 0;
      for (const c of chunks) total += c.length;
      bytes = new Uint8Array(total);
      let o = 0;
      for (const c of chunks) {
        bytes.set(c, o);
        o += c.length;
      }
    } finally {
      try {
        await sync.dispose();
      } catch {
        /* ignore */
      }
    }

    if (!bytes || bytes.length < 200) {
      throw new Error("截图数据为空");
    }

    let bin = "";
    for (let i = 0; i < bytes.length; i += 0x8000) {
      bin += String.fromCharCode.apply(null, bytes.subarray(i, i + 0x8000));
    }
    const resp = await fetch("/api/save-shot", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({
        name: "scrcpy-shot-" + Date.now() + ".png",
        data: btoa(bin),
        remote,
      }),
    });
    const data = await resp.json().catch(() => ({}));
    if (!resp.ok || !data.ok) {
      throw new Error(data.error || "保存到电脑失败");
    }
    return {
      path: data.path,
      name: data.name,
      thumb: data.thumb || "",
      remote,
    };
  }

  async dispose() {
    await this.releaseAllPointers();
    if (this._textTimer) clearTimeout(this._textTimer);
  }
}
