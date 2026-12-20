# REDMI Watch 5 eSIM (`o65m`) Canopus 全模块功耗、异常唤醒与收益比审计报告

> **审计基线**：`RedmiWatch5-ReserchNote` `da79b8e`（`v1.4.19+`，firmware `3.110.078`），覆盖 `canopus/modules/` 下全部 13 个原生 C 模块。
> **审计重点**：(1) 是否存在息屏异常唤醒或阻止系统正常休眠；(2) 是否存在高频常驻轮询/扫盘/占着传感器节点；(3) 哪些属于「自造轮子但功耗/稳定性代价高于实际收益」。

> **架构演进更新（`v1.4.21`）**：自本版本起全线固件默认内置低功耗 `hrv_daemon.wasm`，正式停止打包非 HRV 变体；同时 Canopus 商店正式下架旧版独立 `frosted_glass` 与 `motion_vg`，统一提供四合一核心模块 **`o65m_core v1.0.0`**（单 `500 ms` 定时器合并液态玻璃/灵动胶囊/通知桥/HRV 状态，商店安装自动清理旧模块并自带运行时退让保护）。

## 一、核心结论速览

1. **未发现会直接导致「永不息屏」的亮屏/电源锁硬伤**：
   - 全仓仅 `video_player`（`video_player.c:80,660,667`）调用了 `screen_turn_on` 与 `wakelock_create`。已核验其调用的是公开安全封装 `0x60F0BB01`（`source = 26`），**没有**直调会泄漏 `g_screen.refcount` 的内部 `0x60F0A5E0`；`wakelock` 在 `close_video_overlay()` 中成对释放（仅需防范播放器异常退出路径的兜底释放）。
   - `ctx->time->timer_create` 运行在 `miwear` LVGL 前景定时器泵上，息屏深睡期间会自动挂起，**不会主动把休眠中的 AP 从睡眠拉醒**。
2. **真正的耗电与卡顿隐患在于「亮屏/浅睡期 6 个常驻轮询叠加」与「常驻 uORB 订阅」**：
   - 当用户同时安装多个模块时，有 **6 个模块在激活后全天常驻轮询**（`frosted_glass` 150 ms、`motion_vg` 150 ms、`video_player` 250 ms + 每 1.5 s `opendir` 扫 Flash、`cpu_freq` 250 ms、`scrollbar` 300 ms + 每 3 s 全树 DFS、`hrv_engine` 1000 ms），亮屏状态下合计每秒产生 **~25 次以上定时回调与 VFS/uORB 系统调用**，既增加亮屏功耗，也是多模块组合触发安全模式（P0）的重要竞争源。
3. **3 个最典型的「高常驻成本 / 可大幅瘦身」点**：
   - **`scrollbar`（低收益比，优先治理）**：每 300 ms 检查一次，且每 3 秒强制完整 DFS 遍历整棵 LVGL 对象树，只为给原厂页面强行显示滚动条。
   - **`motion_vg` 系统事件灵动药丸（与原厂功能重叠）**：60 FPS 动效卡本身收益极高，但新增的「充电/高心率灵动药丸」每 150 ms 轮询并**长期持有着 `algo_heartrate5`、`battery_state0`、`screen_status0` 三个 uORB 文件描述符**，且功能与原厂充电动画和高心率提醒高度重叠。
   - **`video_player` 常驻扫盘（高价值但策略过重）**：播放本身是核心刚需，但模块常驻期间每 1.5 秒执行 `opendir("/data/quickapp/files")` 遍历全部快应用目录并逐个 `open("vp_cmd.json")`，在完全不看视频的 99% 时间里持续产生 Flash VFS 开销。

## 二、全部 13 个模块逐项静态审计明细

| 模块（版本） | 常驻定时器与周期 | 电源锁 / 亮屏 | 传感器 uORB / 扫盘 / 子进程 | 收益比与功耗评级 |
| :--- | :--- | :--- | :--- | :--- |
| **`sleep_h4`** (`v1.2.2`) | **无**（零后台定时器） | 无 | 仅打开页面时按需读 `/data/fitness/view/sleep/` | **优秀（零待机开销）** |
| **`pressure_h4`** (`v1.2.2`) | **无**（零后台定时器） | 无 | 仅打开页面时按需读 `/data/fitness/view/stress/` | **优秀（零待机开销）** |
| **`breath_h4`** (`v1.2.2`) | 仅开始呼吸引导时 200 ms（`breath_h4.c:460`），停止即销毁 | 无 | 无后台 uORB/扫盘 | **优秀（纯按需运行）** |
| **`vglite_demo`** (`v1.0.3`) | 仅打开演示页时启帧定时器（`vglite_demo.c:620`），退出销毁 | 无 | 仅演示页内调用 VG-Lite | **优秀（纯按需运行）** |
| **`rec_export`** (`v1.3.0`) | 仅手动点击导出时启 `curl_poll`/`rec_pump`（`rec_export.c:917,1380`） | 无 | 空闲时零 `opendir`、零 `curl` 子进程 | **优秀（纯按需运行）** |
| **`ext_res`** (`v1.0.3`) | 仅缺失 `breath.res` 时启重试定时器（`ext_res.c:766,801`），挂载后全停 | 无 | 挂载后仅保留零定时器的 `S:` 文件钩子 | **优秀（挂载后零轮询）** |
| **`cpu_freq`** (`v1.3.1`) | 常驻前景 250 ms（`cpu_freq.c:37,360`） | 无 | 仅 1 次 `monotonic_ms` 跳变检测写 `/tmp/cpu_freq_wake`（无扫盘/无 uORB） | **良好（极轻，可接受）** |
| **`frosted_glass`** (`v1.1.0`) | 常驻 150 ms（`frosted_glass.c:124,1288`） | 无 | 每 150 ms `open("/tmp/frosted_req.txt")`；`S:` 驱动白名单拦截无定时器 | **中风险（150 ms IPC 过频）** |
| **`video_player`** (`v2.1.7`) | 常驻 250 ms（`video_player.c:269,2439`）；播放期 33 ms 帧泵 + 500 ms 诊断 | `wakelock` (`level=6`) + `screen_turn_on` (`0x60F0BB01`, `source=26`) | 每 1.5 s `opendir("/data/quickapp/files")` 遍历全部快应用目录 | **中高风险（高价值，扫盘过频）** |
| **`notify_bridge`** (`v0.1.0`) | 常驻 300 ms（`notify_bridge.c`）；每 1.5 s `opendir` 扫描 `/data/quickapp/files` | 仅到点唤醒时调 `screen_turn_on` (`0x60F0BB01`, `source=26`)，无 `wakelock` | 无传感器 uORB；按 `CLOCK_REALTIME` 托管定时通知与倒计时胶囊 | **中风险（可与 `video_player` 一同放宽扫盘周期至 3–5 s）** |
| **`motion_vg`** (`v0.5.0`) | 常驻 150 ms（`motion_vg.c:103,1761`）；动画/药丸期 16 ms（60 Hz） | 无 | 常驻 `open` 3 个 uORB（`screen_status0` / `battery_state0` / `algo_heartrate5`），每 150 ms 各读至多 4 次 + `open("/tmp/motion_req.txt")` | **中高风险（uORB 常驻 + 6.7 Hz 轮询）** |
| **`hrv_engine`** (`v2.1.2`) | 常驻 1000 ms（`hrv_engine.c:2720`）；采样期 200 ms `lv_timer` | 无 | 采样期同时打开 `PPG1/2`、`ACC`、`GYRO`、`TEMP`、`BARO`、`OFFBODY` 等多路 uORB | **中风险（已归档，仅限按需手测）** |
| **`scrollbar`** (`v7.0.1`) | 常驻 300 ms（`scrollbar_all.c:100,469`） | 无 | 每 3 秒（`SB_FORCE_SCAN_EVERY=10`）强制完整 DFS 遍历整棵 LVGL 控件树 | **高风险 / 低收益比（建议默认不装）** |

## 三、优先治理建议（按收益/风险排序）

1. **P0 · `motion_vg` 默认关闭 uORB 系统事件药丸，并降频 IPC 轮询**：
   - 将 `sys_events_enabled` 默认值改为 `0`（仅当用户主动开启时才 `open` `battery_state0` / `algo_heartrate5`），避免长期持有心率算法 uORB 描述符干扰原厂休眠，也消除与原厂充电/高心率提醒的功能重复。
   - `MVG_IPC_POLL_MS` 从 `150 ms` 放宽至 `500 ms`（快应用发请求对 300 ms 延迟完全无感，但常驻回调次数直接降低 70%）。
2. **P0 · `video_player` 降低空闲期 Flash 目录扫描频率 + 加固 `wakelock` 兜底**：
   - 将全目录 `opendir("/data/quickapp/files")` 扫描间隔从 `1.5 s`（`VP_IPC_SCAN_DIV=6`）放宽至 `4–5 s`，并优先只查最近活跃过的包名目录；在 `deactivate()` / `stop()` 中无条件检查并释放残留 `wakelock`。
3. **P1 · `frosted_glass` 降频快应用模糊桥**：
   - `FG_IPC_POLL_MS` 从 `150 ms` 放宽至 `500 ms`（或面板提供开关，默认仅启用零定时器的 `S:` 白名单拦截与 `/tmp/frosted_glass.abi` 原生接口）。
4. **P1 · `scrollbar` 移除 3 秒强制全树 DFS**：
   - 保留脏屏指纹跳过逻辑，将 `SB_FORCE_SCAN_EVERY` 取消或放宽至仅在页面切换时扫描，避免周期性抢占 LVGL 主线程；同时在用户指南中明确标注为「可选进阶插件，追求续航不建议安装」。
5. **P2 · 后续新模块（如 `notify_bridge`）开发红线**：
   - **禁止**在未开启对应功能时常驻打开传感器/算法 uORB 节点。
   - **禁止** 低于 `300 ms` 的常驻空转轮询；纯 UI 类模块必须向 `sleep_h4` / `pressure_h4` / `rec_export` 看齐，做到**「打开才干活，退出零定时器」**。

## 四、已落地治理记录（本轮补丁）

- **`motion_vg v0.5.1`**：`sys_events_enabled` 默认改为 `0`（零常驻 uORB 打开，需充电/高心率药丸可在面板手动开启），`MVG_IPC_POLL_MS` 从 `150 ms` 降频至 `500 ms`。
- **`video_player v2.1.8`**：`VP_IPC_SCAN_DIV` 从 `6`（~1.5 s）放宽至 `18`（~4.5 s），并在 `vp_deactivate()` 增加 `vp_force_release_wakelock()` 无条件兜底释放。
- **`frosted_glass v1.1.1`**：`FG_IPC_POLL_MS` 从 `150 ms` 降频至 `500 ms`（`S:` 白名单拦截与 `/tmp/frosted_glass.abi` 保持零定时器即时响应）。
- **`notify_bridge v0.1.1`**：`NB_POLL_MS` 调至 `500 ms`、`NB_SCAN_DIV` 放宽至 `8`（~4.0 s 扫盘），倒计时刷新保持 `1.0 s` 精度。
- **`scrollbar`**：按分工保持原状，交由对应维护者独立处理。
