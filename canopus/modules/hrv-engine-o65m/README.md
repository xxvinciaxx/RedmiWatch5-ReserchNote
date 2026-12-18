# [已下线 / Deprecated] HRV Engine (`hrv_engine`) — Native Canopus Module for REDMI Watch 5 eSIM (`o65m`)

> **状态说明（已下线归档）**：`hrv_engine` Canopus 原生模块已正式**停止构建并从 Canopus 模块商店及 GitHub Releases 产物中下线**，本目录源码仅作历史技术归档保留。
>
> **统一方案**：HRV 后台采集引擎已统一收口至固件预装的独立 WAMR 守护进程 **`debug_bridge/hrv_daemon.wasm`**（配合 `com.hrv.o65m` 快应用前端）。
> - **需要 HRV 监测**：直接刷入文件名包含 **`_hrv_`** 的固件包（已预装 `hrv_daemon.wasm` 与「HRV监测」快应用；临时停用可放置 `/data/no_hrv` 或在快应用中设为关闭）。
> - **不需要 HRV 监测**：直接刷入文件名不含 `_hrv_` 的纯净/日常固件包，不再提供后装版 HRV 引擎。

---

## 为什么下线 Canopus 版 `hrv_engine`？（架构复盘）

经过多轮实机验证与稳定性排查，结论非常明确：**把 24 小时常驻的多传感器 HRV 采集与 DSP 引擎做成 Canopus 原生模块在工程上很不划算，弊远大于利。** 核心问题并非“完全做不了”，而是 Canopus 原生模块的运行时模型与 HRV 后台引擎存在天然错配：

1. **故障域无隔离，单点异常直接拖垮整机**
   - 预装 `hrv_daemon.wasm` 运行在独立的 `iwasm`（WAMR）线程和 64 KB 线性内存沙箱中；即使内部异常退出，也只会影响 HRV 本身，手表界面、通信和其它功能照常运行。
   - Canopus 模块是直接加载到手表主 UI 进程（LVGL 线程 / Canopus Supervisor）里的原生 ARM Thumb-2 代码，与系统表盘、桌面以及其他所有插件（如 `video_player`、`scrollbar`、`cpu_freq`）**共享同一个线程、同一块紧张的 LVGL 任务栈与内存池**。一旦出现栈帧叠加超限、timer 回调状态异常或并发内存竞争，后果不是“HRV 停止”，而是**整个手表死机或无限重启**。
2. **高频传感器 / VFS I/O 与 UI 主线程天然互斥**
   - HRV 引擎需要以 25 Hz 连续读取双路 PPG、加速度计、皮肤温度、睡眠/佩戴状态等多个 uORB 节点，并进行滤波、峰值检测与 JSON/JSONL 落盘。
   - 独立 daemon 可以自然使用有界 `usleep()`、批量读取 FIFO、标准浮点 DSP 乃至直接通过 socket 走 `bt-net` 后台同步；而塞进 Canopus 模块后，必须强行拆成非阻塞状态机并重写为零 libc / 零浮点的纯定点算法，且任何一次 VFS 读写抖动都可能阻塞 UI 渲染或触发看门狗。
3. **双引擎重复维护与资源竞争成本高**
   - 同时维护 `hrv_daemon.c`（Wasm 浮点版）与 `hrv_engine.c`（Canopus 纯定点版）两套引擎，意味着算法修复、状态机调整、QuickApp IPC 协议和历史记录格式都要双份同步，且还要额外维护互斥检测与文件镜像，极易引入隐性不一致或传感器争抢。
4. **“后装可选”的实际收益极低**
   - 使用定制固件的用户本身已具备刷机条件：想要 HRV 直接选择 `_hrv_` 固件，不想用直接选择无 `_hrv_` 固件（或用 `/data/no_hrv` 零功耗关闭）。为了“免刷机后装”而把最重、最容易引发整机重启的传感器引擎塞进 LVGL 主线程，投入产出比极低。

## 最终收口结论

- **唯一后台引擎**：统一使用预装的独立沙箱 **`debug_bridge/hrv_daemon.wasm`**（已移除旧版 6 路 uORB `poll()` 挂死隐患，改用有界 `usleep()` 与全静态 BSS 缓冲）。
- **未来扩展原则**：如后续需要与 Canopus Manager 或 CanopusConnect 联动（例如手机端遥测展示或远程控制），也**不再将传感器采集和 DSP 放入 Canopus 原生模块**，仅可考虑做极轻量的只读桥接/展示壳，通过既有文件接口与 `hrv_daemon.wasm` 通信。
