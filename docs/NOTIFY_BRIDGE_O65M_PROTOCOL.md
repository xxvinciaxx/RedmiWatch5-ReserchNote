# `o65m_core` 快应用通知与灵动胶囊协议规范

适用于 REDMI Watch 5 eSIM（`o65m` 固件 `3.110.078` + Canopus ABI v2 + VelaMotion `motion_vg`）。

## 1. 设计目标与架构定位

`o65m` 原厂快应用运行时（`vela_quickapp.bin`）未暴露 `@system.notification`，且普通快应用退到后台后会被系统回收，无法常驻执行定时或推送逻辑。

`o65m_core` 内置通知桥采用 **Canopus 托管模式**，为所有快应用补齐三项原生能力：

1. **托管定时通知（Scheduled Notification）**：快应用在前台登记定时任务后即可退出；前台计时器在到点后首次轮询时显示提醒。息屏期间的触发时机仍需实机验证。

2. **自驱动实时胶囊（Live Countdown / Stopwatch Pill）**：快应用提交起止时间戳后退出，Canopus 在顶部 `lv_layer_top()` 自动按实时时钟刷新倒计时/正计时胶囊。

3. **点击唤醒与路由直达（Launch Intent Handoff）**：用户点击胶囊时，Canopus 先向目标快应用沙盒写入 `notify_action.json`，再调用固件原生 `quickapp_launch_app(pkg, NULL)` 拉起目标快应用；快应用在 `onShow()` 中自动消费并执行 `router.push({ uri, params })` 跳到指定子页面。

## 2. 固件底层符号基准（`o65m` `3.110.078` 静态核验）

| 符号名 | Thumb-2 地址 | C 原型 | 用途与约束 | 
| ----- | ----- | ----- | ----- | 
| `quickapp_launch_app` | `0x60A49E85` | `int(const char *pkg_name, const uint8_t *fp_20b)` | 按包名拉起快应用；第二参数传 `NULL` 跳过 20 字节指纹校验，内部调用 `navigate_app` (`0x60EA6541`)，须在 UI 主线程执行 | 
| `screen_turn_on` | `0x60F0BB01` | `int(const char *tag, uint32_t source)` | 公开亮屏封装（传 `"notify_bridge", 26`；切勿直调内部 `0x60F0A5E0` 以免 `g_screen.refcount` 泄漏） | 
| `clock_gettime` | `0x605C0475` | `int(uint32_t clk_id, void *ts)` | 读取 `CLOCK_REALTIME` (`0`) 墙钟时间；NuttX ARMv8-M `timespec` 为 12 字节（`int64_t tv_sec` + `int32_t tv_nsec`） | 
| `lvx_notification_insert_message` | `0x60F01CF9` | `int(const void *)` | 宿主 `ctx->notify->post(ctx, title, body)` 底层依赖，作为无 `motion_vg` 时的系统通知降级通道 | 

## 3. File IPC 通道与目录约定

统一模块 `o65m_core` 1.3.1 的共享前台定时器每 500 ms 运行一次，每 8 次扫描快应用目录一次（约 4 秒）。调试通道在模块自己的目录 `/data/canopus/m.o65m_core/`。快应用继续使用以下三个文件。

| 沙盒 URI（快应用侧） | 实际路径（Canopus 侧） | 方向 | 说明 | 
| ----- | ----- | ----- | ----- | 
| `internal://files/notify_cmd.json` | `/data/quickapp/files/<pkg>/notify_cmd.json` | 快应用 -> Canopus | 提交指令（`send` / `schedule` / `live_start` / `live_update` / `live_end` / `cancel` / `probe`） | 
| `internal://files/notify_status.json` | `/data/quickapp/files/<pkg>/notify_status.json` | Canopus -> 快应用 | 回写最近一次 `seq` 处理结果、错误码与当前活跃任务数 | 
| `internal://files/notify_action.json` | `/data/quickapp/files/<pkg>/notify_action.json` | Canopus -> 快应用 | 用户点击胶囊后写入，供快应用唤醒时路由直达 | 

定时与实时任务写入模块私有文件 `notify_schedules.json`。写入临时文件并关闭成功后再替换上一份快照。重启后会恢复任务表并读取各包最后的确认序号，避免再次执行已经确认的命令。

## 4. `notify_cmd.json` 指令协议

### 4.1 公共字段

| 字段 | 类型 | 必填 | 说明 | 
| ----- | ----- | ----- | ----- | 
| `seq` | integer | 是 | 每个包单调递增的正整数，最大 4294967295。重启快应用时接续上一次命令与确认序号中的较大值。 |
| `op` | string | 是 | 操作类型：`probe`、`send`、`schedule`、`live_start`、`live_update`、`live_end`、`cancel` | 
| `id` | string | 除 `probe` 外必填 | 任务唯一标识（1–32 字节 ASCII，作用域限定在当前 `<pkg>` 内；同 `id` 重复提交即覆盖） | 

### 4.2 指令示例

#### 即时弹出胶囊通知（`send`）

```
{
  "seq": 100,
  "op": "send",
  "id": "dl_done",
  "title": "缓存完成",
  "body": "离线视频已就绪",
  "wake": true,
  "vibrate": true,
  "durationMs": 5000,
  "accentRgb": 5818623,
  "action": {
    "uri": "pages/player",
    "params": { "bvid": "BV1xx411c7mD" }
  }
}

```

#### 注册托管定时通知（`schedule`）

```
{
  "seq": 101,
  "op": "schedule",
  "id": "pomodoro_1",
  "delaySec": 1500,
  "title": "专注完成",
  "body": "休息 5 分钟吧",
  "wake": true,
  "vibrate": true,
  "durationMs": 8000,
  "action": {
    "uri": "pages/timer/done",
    "params": { "sessionId": "p_01", "mode": "break" }
  }
}

```

> `delaySec`（相对当前时间的秒数）与 `fireAt`（Unix 秒级时间戳）二选一；同时提供时优先使用 `fireAt`。`durationMs` 为 `0` 表示常驻胶囊直到用户点击或划掉。

#### 开启托管实时倒计时/正计时胶囊（`live_start`）

```
{
  "seq": 102,
  "op": "live_start",
  "id": "noodle_timer",
  "title": "泡面",
  "mode": "countdown",
  "startAt": 1797749500,
  "endAt": 1797749680,
  "wake": true,
  "vibrate": true,
  "finishTitle": "泡面好了",
  "finishBody": "点击关闭计时器",
  "action": {
    "uri": "pages/countdown",
    "params": { "id": "noodle_timer" }
  }
}

```

> `mode` 支持 `"countdown"`（自动计算 `endAt - now` 渲染 `MM:SS` 或 `HH:MM:SS`，归零后自动切为到点提醒并按 `wake`/`vibrate` 提醒）、`"stopwatch"`（渲染 `now - startAt`）和 `"text"`（常驻自定义文本胶囊，可通过 `live_update` 更新 `title`/`body`）。

#### 更新 / 结束实时胶囊与取消任务

```
{ "seq": 103, "op": "live_update", "id": "noodle_timer", "title": "泡面（加蛋）", "body": "剩余 01:20" }
{ "seq": 104, "op": "live_end",    "id": "noodle_timer" }
{ "seq": 105, "op": "cancel",      "id": "pomodoro_1" }
{ "seq": 106, "op": "cancel",      "id": "*" }
{ "seq": 107, "op": "probe" }

```

### 4.3 `notify_status.json` 回执格式

```
{
  "ok": true,
  "seq": 101,
  "code": 0,
  "op": "schedule",
  "activeCount": 2,
  "pillEx": true,
  "version": "0.1.2"
}

```

| `code` | 含义 | 
| ----- | ----- | 
| `0` | 成功 | 
| `1` | JSON 解析失败或缺少必填字段 | 
| `2` | 触发单包名冷却限流（最小间隔 1500 ms） | 
| `3` | 任务槽位已满（全局上限 16 个，单包名上限 4 个） | 
| `4` | 未找到指定 `id` |
| `5` | 已更新内存中的任务，快照未保存。请检查剩余空间并重试，重启会恢复上次成功保存的快照。 |

## 5. 点击胶囊跳回指定路由协议（`notify_action.json`）

当用户点击灵动胶囊时，Canopus 在 UI 线程按固定顺序执行：

1. 将跳转意图写入目标快应用目录 `/data/quickapp/files/<pkg>/notify_action.json`：

   ```
   {
     "actionSeq": 17,
     "id": "pomodoro_1",
     "uri": "pages/timer/done",
     "params": { "sessionId": "p_01", "mode": "break" },
     "clickedAt": 1797751000
   }
   
   ```

2. 调用 `quickapp_launch_app(pkg, NULL)` 拉起目标快应用。

3. 快应用启动或恢复到前台时，`notify_client.js` 自动读取 `internal://files/notify_action.json`：

   * 若 `now - clickedAt <= 15` 秒且 `uri` 非空，先删除该文件（防重复跳转），再调用 `router.push({ uri, params })`。

   * 若已超时（超过 15 秒），静默清理文件，不干扰用户正常打开应用。

## 6. 快应用 JS SDK 规范（`notify_client.js`）

使用 [统一模块的 SDK](../canopus/modules/o65m-core-o65m/quickapp_sdk/notify_client.js)。同一运行环境内各实例共用一个写入队列，上一条确认或超时后才会发送下一条。仅接受序号相等的确认，单条最长等待约 9 秒。超时表示结果未知，熄屏暂停或多个应用同时通知时可能延迟。

### 6.1 方法列表

| 方法 | 说明 | 
| ----- | ----- | 
| `probe()` | 检测 `notify_bridge` 模块是否在线及是否支持 `show_pill_ex` | 
| `sendNow({ id, title, body, wake, vibrate, durationMs, accentRgb, action })` | 立即弹出灵动胶囊通知 | 
| `schedule({ id, delaySec, fireAt, title, body, wake, vibrate, durationMs, accentRgb, action })` | 注册托管定时通知（退出快应用依然生效） | 
| `startLiveCountdown({ id, title, durationSec, endAt, wake, vibrate, finishTitle, finishBody, action })` | 开启托管倒计时灵动胶囊 | 
| `startLiveStopwatch({ id, title, startAt, action })` | 开启托管正计时灵动胶囊 | 
| `updateLive({ id, title, body })` | 更新实时胶囊文案 | 
| `endLive(id)` | 关闭指定实时胶囊 | 
| `cancel(id)` | 取消定时任务或胶囊（传 `'*'` 清空当前包名下全部任务） | 
| `consumePendingAction(router, { maxAgeSec = 15 })` | 在 `app.ux` 或首页 `onShow()` 中调用，自动消费点击胶囊产生的路由跳转 | 

### 6.2 快应用页面接入示例

```
import router from '@system.router'
import NotifyClient from '../common/notify_client.js'

const notify = new NotifyClient()

export default {
  onShow() {
    // 必须放在首页或 app.ux 的 onShow 中，支持冷启动和热恢复路由直达
    notify.consumePendingAction(router)
  },

  async onStartPomodoro() {
    await notify.startLiveCountdown({
      id: 'pomodoro_1',
      title: '专注中',
      durationSec: 1500,
      wake: true,
      vibrate: true,
      finishTitle: '专注完成',
      finishBody: '点击进入休息页',
      action: {
        uri: 'pages/timer/done',
        params: { round: 1 }
      }
    })
  },

  async onCancelPomodoro() {
    await notify.cancel('pomodoro_1')
  }
}

```

## 7. `motion_vg` 灵动胶囊 ABI 扩展规范（v1.1）

在 `o65m_motion_vg.h` 的 `o65m_mvg_api_v1_t` 结构体末尾向后兼容地追加 3 个函数指针，调用方通过 `o65m_mvg_has_pill_ex(api)` 检查 `struct_size` 后再调用（若当前手表安装的 `motion_vg` 尚未升级，`notify_bridge` 会自动降级到旧版 `show_pill(text, duration_ms)` 或 `ctx->notify->post`）：

```
enum {
    O65M_MVG_PILL_EV_TAP     = 1u,
    O65M_MVG_PILL_EV_DISMISS = 2u,
    O65M_MVG_PILL_EV_EXPIRED = 3u,
};

typedef void (*o65m_mvg_pill_cb_t)(uint32_t pill_id, uint32_t event, void *user_data);

typedef struct {
    const char        *title;       /* 必填，UTF-8 */
    const char        *subtitle;    /* 可为 NULL */
    uint32_t           duration_ms; /* 0 = 常驻灵动岛态；>0 = 自动收起毫秒数 */
    uint32_t           accent_rgb;  /* 0 = 默认液态蓝 0x58C8FF */
    o65m_mvg_pill_cb_t cb;          /* 点击/关闭/过期回调（在 LVGL UI 线程执行） */
    void              *user_data;
} o65m_mvg_pill_opts_t;

/* 追加至 o65m_mvg_api_v1_t 末尾 */
int32_t (*show_pill_ex)(const o65m_mvg_pill_opts_t *opts); /* 返回 >0 为 pill_id，<0 失败 */
int32_t (*update_pill_text)(uint32_t pill_id, const char *title, const char *subtitle);
int32_t (*dismiss_pill)(uint32_t pill_id);

```

## 8. 限流、资源预算与边界约束

* **文本上限**：`title` 截断至 47 字节 UTF-8，`body` 截断至 95 字节 UTF-8，`uri` 截断至 95 字节，`params` 原始 JSON 截断至 255 字节。

* **冷却限流**：同一包名连续提交 `send` 最小间隔 `1500 ms`（`schedule` / `cancel` / `live_update` 不受此冷却阻塞，但单包名最多同时持有 4 个活跃任务，全局最多 16 个）。

* **深度休眠说明**：当前 v0.1.0 通过 `CLOCK_REALTIME` 在 Canopus 定时心跳中校时触发；若手表处于深度息屏休眠状态，提醒会在下一次系统唤醒/亮屏周期补发。需要强准点硬件唤醒的场景可在 v0.2.0 叠加 NuttX RTC Alarm。
