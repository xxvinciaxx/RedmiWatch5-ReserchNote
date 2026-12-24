# REDMI Watch 5 eSIM (`o65m`) 开发者文档

> 本文档面向固件逆向、Canopus 原生模块开发与 CI/CD 维护者。如果你只想下载固件并日常使用手表，请阅读 [普通用户指南](USER_GUIDE.md)。

## 一、目标硬件与运行环境概览

- **设备代号 / 固件基线**：`miwear.watch.o65m`（REDMI Watch 5 eSIM），目标固件 `3.110.078`（`vela_ap.bin` 基址 `0x605C0000`）。
- **核心硬件**：ARM Cortex-M55 r1p1（`CPUID = 0x411fd221`，ARMv8.1-M，Thumb-2 + `fpv5-d16` hard-float）、Vivante 2.5D GPU（`VG-Lite`）、Hantro G1/x170 VPU（`/dev/hx170dec` + `/dev/venc`）、GNSS `AG3335MN`（单频 L1）。
- **关键平台约束**：
  - **无 LuaLVGL 表盘运行时**：`o65m` 原生表盘仅支持静态/布局 `.bin`，Supervisor 通过 NuttX `insmod` + `u.sh` / `boot.sh` 拉起。
  - **无 WLAN / 仅 USB `adbd`**：联网走 `bt-net`（`tun0`）或 eSIM。
  - **NuttX FLAT 构建**：全系统共享地址空间，WAMR（`iwasm`）与 `/etc/ofonod.aot` 共享全局 BSS，必须使用多实例补丁（`--fix-wamr-multi-instance`）。

## 二、核心子系统与固件补丁架构

### 1. Rust 并行打包引擎与 Python 参考实现

- **CI 主力打包器**：[`tools/o65m-pack/`](../tools/o65m-pack/) 基于 `rayon` 并行修补 `vela_ap.bin` / `vela_sensor.bin` / `vela_quickapp.bin`，零拷贝重组全部 OTA `.zip` 变体，内建 `genromfs -a 512` 校验与两级防变砖 `u.sh` 脚本生成。
- **Python 参考补丁**：[`scripts/patch_o65m_3110078.py`](../scripts/patch_o65m_3110078.py) 与 [`scripts/patch_quickapp_romfs.py`](../scripts/patch_quickapp_romfs.py) 与 Rust 引擎保持字节级一致。
- **2 变体 HyperOS 4 杂交发布架构（原 `os4_lab` 已退役合入）**：`o65m-pack build-all` 与 [`scripts/build_hybrid_private.py`](../scripts/build_hybrid_private.py) 统一只产出 2 款内置 HRV + GNSS 完整修复 + Canopus + 精简预装 + **255 KB FreeType 字体缓存 + 829 枚全量零解压热图标 + 内置 2.97 MiB 精简 OS 4 `breath.res`** 的 HyperOS 4 杂交固件（`3.110.078_o65m_os4.zip` 公开主力版、`3.110.078_o65m_os4_private.zip` 极客满血版）及符合条件的 `< 25 MiB` 增量包（`*_code_slim.zip`），已退役全部纯 OS 3 固件及冗余 `*_slim.zip` / `*_ddelta.zip`；`build_hybrid_private.py` 无损保留 `vela_ap.bin` / `vela_sensor.bin` / `vela_quickapp.bin`，替换 4 个资源分区（含红米手表 7 `q65` 全量 46 个原生 `.res` 包共 1,130 项素材，其中血氧 `432×200` / 压力 `280×280` / 心率 `368×240` 测量动画采用原生尺寸无损 LZ4→RLE 转码 + 249 帧排水动画 + `grasslte` 49 枚 OS4 桌面图标与热图标零解压）；`egmi_res_tool.py` 在打包 `vela_app.bin` 时将高频迭代的健康 `.res` 包（`breath/sleep/heartrate/oxygen/pressure.res`）固定尾置，确保前置稳定资源偏移不变。底层 8 个开发运行时文件（4 个 WASM 守护进程 + `canopus_supervisor.elf` + `manager_icon.bin` + `canopus_i18n.bin` + `boot.sh.example`）统一打包为单个 `o65m_dev_runtime.zip` 分发。
- **发布与基线**　推送固件标签或从该标签运行发布流程。从分支手动发布时填写独立的 `release_tag`，例如 `v1.6.3`。工作流拒绝覆盖其他提交的标签。手动运行且未勾选 `publish_release` 时，仅构建和测试，不发布固件、Pages 或容器镜像。`python3 -m scripts.release_ota` 只使用历史中已有正式 Release 的同名档位全量包。构建报告与 ZIP 的 SHA-256 一同校验，Pages 和 Release 共享 `resource_base_tag` 与 `resource_mode`。四种状态为 `delta`（含差分）、`unchanged`（沿用基线资源）、`omitted`（超限省略）、`unverified`（未取得基线）。后两种情况请用全量包更新资源。
- **商店安装状态**　桥接器核对 `/data/canopus/inbox/` 内同一代的 `.ko` 和 `.cmi`（无后缀、`.b` 或 `.c`）。临时文件不计入安装记录。替换模块时先确认 INSTALL，再请求 REMOVE。若旧模块需要重启才能移除，则仅设置新模块的启用意图，返回重启提示。
- **OTA 首启覆盖自洁（`/quickapp/.rom_rev` + NSH `cmp`）**：打包器在 `/quickapp/.rom_rev` 写入本次内置 ELF/WASM/图标的 16 位 SHA-256 指纹。每次开机 `u.sh` 通过 NuttX NSH 内置 `cmp /quickapp/.rom_rev /data/.rom_rev` 检测固件版本变化：仅在刷入新固件的首次开机自动清除 `/data/canopus/{supervisor.elf,cpc_boot_init.wasm,canopus_store_bridge.wasm,manager_icon.bin,i18n.bin}` 与 `/data/quickapp/files/com.hrv.o65m/hrv_daemon.override.wasm` 并更新 `/data/.rom_rev`；同版本常规重启不动 `/data`，从而同时保证 OTA 更新不被旧残留遮蔽且保留开发期热覆盖调试能力。

| 补丁项 | 目标镜像与地址 | 核心改动 |
| :--- | :--- | :--- |
| 应用/表盘数量与空间门槛 | `vela_ap.bin` (`watchface/data.c` 等) | 数量上限 `20 → 256`；空间保留 `350 MiB (0x15e00000) → 32 MiB` |
| Canopus 代码执行放行 | `vela_ap.bin` (`xr_mpu_init @ 0x60f5e2d4`) | 清除 MPU Region 1 `XN + PXN`，允许 `insmod` 动态装载 `ET_REL` 模块 |
| WAMR 多实例防冲突 | `vela_ap.bin` (`0x607e2750` / `0x607d1898`) | `wasm_runtime_destroy` 打桩 `bx lr` + 幂等初始化跳板，保护 `/etc/ofonod.aot` 与 eSIM |
| 快应用 GPS 零值过滤修复 | `vela_ap.bin` (`sensor_gps_topic_cb @ 0x60D699A0`) | NOP 4 处 `< FLT_MIN` 分支（12 B），保留经纬度零值与 6 项 `NaN/Inf` 检查 |
| 海拔刷新 & EPO 修复 | `vela_ap.bin` (`0x60D69AE0`) / `vela_sensor.bin` | 解除静态海拔缓存锁死；修复 `gnss_epo_6h_aiding` 重复打开与 FD 泄漏 |
| `/quickapp` ROMFS 精简 | `vela_quickapp.bin` | 清理 17 个冗余轻应用与 3 个重复包（省约 `6.49 MB`），禁用 `onetrack` 遥测，预内置上游 `canopus_supervisor.elf` 与 `canopus_i18n.bin` |
| 离线日志与调频/RIL 日志静音 | `vela_ap.bin` (`rc.sysinit @ 0x616EE5E3`、`dvfs_cpufreq_notifier @ 0x60F6374A`、`rcS @ 0x616EEB61`) | 注释 `offline_log start &`（消除 `log_service` 每次 `/dev/kmsg` 唤醒调用 `fsync()` 及 5 MB `gzip`）、NOP 调频 `syslog()`（`00 bf 00 bf`）、全线 `OFONO_RIL_TRACE=0`；`os4` 与 `os4_private` 均保留 `power_log`（`/data/log/power/tdp*.log`）用于实测续航（仅传 `--disable-power-log` 时才禁用） |
| 低功耗休眠基线收口（`v2.1.2+`） | `vela_ap.bin` + `Canopus (feat/o65m)` | 实测 `pm_ap.c`（`0x60FF9D6A: cmp r0, #0x65`）存在 `10.1 ms`（101 ticks）AP 深睡门槛；Supervisor 已将 10 ms libuv 定时器改为事件驱动 + 250/1000 ms 低频，同时固件移除 `qapp_bg_keepalive` / `qapp_bg_timers` / `ui_poll_8ms` / `hr_broadcast_bg` |

#### 同档增量与 HRV 版本

- 发布入口为 `python3 -m scripts.release_ota`。先核对同档上一个正式全量包的 GitHub SHA-256，再比较七个分区。未变化的分区跳过。QuickApp 在压缩补丁较小时用 DDELTA50，AP、Sensor 有变化才整分区写入。四个资源分区用差分。无变化、缺少基线、达到 25 MiB 时都不发布 Slim。下载损坏、出现未支持的分区变化时停止构建。
- CI 按发布附件大小发送明确起止位置的 HTTP Range 请求，读取历史 ZIP 目录的长度和 CRC32。沿同档版本向前回溯，读取失败或指纹不连续就停止。`code_compatible_from_tags` 与 `resource_compatible_from_tags` 分别用于排查兼容性，只有交集 `compatible_from_tags` 可用于选包。完整版本的兼容性无法证明某块手表的实际分区状态。
- 下载站 `/ota/manifest.json` 中的 `base_partitions` 包含源镜像长度和 SHA-256。用下面的命令检查同档来源全量包或一份本机导出的分区文件目录。目录应含 `vela_ap.bin`、`vela_sensor.bin`、`vela_quickapp.bin`、`vela_app.bin`、`vela_font.bin`、`vela_misc.bin` 和 `vela_system.bin`。对分区快照仅校验有效镜像长度。此命令不连接手表，无法替代实际设备的基线确认。设备端按块写入，不提供跨分区回滚。
- HRV 的版本由 `hrv_quickapp/src/manifest.json` 独立管理。修改应用源码或依赖时更新 `versionName` 并递增 `versionCode`。相同版本且输入匹配时复用上一版已签名 RPK 并验证摘要。需要轮换签名或升级构建环境时也请提升应用版本。

```bash
python3 -m scripts.check_ota_base manifest.json 3.110.078_o65m_os4_code_slim.zip previous/3.110.078_o65m_os4.zip --from-tag v2.0.9 --variant os4
```

### 2. WAMR 原生守护进程与调试桥

利用固件内置 `iwasm` 导出的 691 个原生 C / POSIX / Socket / `posix_spawn` / `insmod` 符号（源码位于 [`debug_bridge/`](../debug_bridge/)）：

- `hrv_daemon.wasm`：独立沙箱 HRV 后台引擎（默认 `ch_mode=1` 单通道低功耗 PPG、可切 `ch:12` 双路融合；默认 `sched_mode=3` 节能策略：睡眠 `30 min` / 清醒 `60 min` 并保留 `10 min` DailyHR 整点搭便车对齐；息屏空闲态改用单路 `screen_status0` `poll()` 零唤醒等待，亮屏 `500 ms` 轮询，仅亮屏执行历史同步与每秒刷写 `live.json`，`ppg_open_err` 退避 `10 min`，息屏采样批读间隔 `400 ms`；仍严禁对多路传感器 latched uORB 使用 `poll()`）。
- `cpu_freq`（v2.0.0，Canopus 商店独立模块）：已将原 `ui_boost.wasm` 的亮屏持续升频与 1.8 s 唤醒预提频完整迁移至 Canopus 原生模块（直接调用内核 `cpufreq_qos` + `CANOPUS_BUS_TOPIC_SCREEN`，息屏零唤醒、100% eSIM 安全），两款固件均不再内置 `ui_boost.wasm`。
- `canopus_store_bridge.wasm`：监听快应用暂存目录并经 `/dev/canopus` CPC2 协议完成原生安装激活。
- `debug_agent.wasm` + [`debug_bridge/debug_server.py`](../debug_bridge/debug_server.py) + [`debug_quickapp/`](../debug_quickapp/)（v1.1.0）：经 `bt-net` 主动出站的按需唤醒反向 TCP `ap>` root 终端（开机默认待命休眠、零蓝牙唤醒，可通过快应用写入 `debug_cmd.txt` (`wake`/`sleep`) 一键切换并读取 `debug_status.json` 实时状态；可选 `auto_connect` 开启开机自连；活跃态息屏 `poll(-1)` 零唤醒挂起、亮屏 `5s×3 → 15s → 30s → 60s` 指数退避、连续 5 分钟不可达自动回休眠）。

## 三、Canopus `o65m` 原生模块开发

上游移植分支维护在 [xxvinciaxx/Canopus (`feat/o65m`)](https://github.com/xxvinciaxx/Canopus/tree/feat/o65m)，完整 API 与约束详见 [CANOPUS_O65M_MODULE_DEV_GUIDE.md](CANOPUS_O65M_MODULE_DEV_GUIDE.md)。

### 1. 关键 ABI 与构建约束

- **工具链与入口**：Cortex-M55 / Thumb-2 / `-mfloat-abi=hard` / `-ffreestanding`，`ET_REL` 通过 `scripts/canopus_supervisor_sections.ld` 与 `patch_et_rel_entry` 将 `e_entry` 指向 `module_initialize | 1`。
- **UI 与启动器**：
  - `s_ui_entry.label` 不得超过 `CANOPUS_UI_ENTRY_LABEL_MAX = 24` 字节（超长返回 `-20`）。
  - 通过 `ctx->launcher->register_app`（`pages = NULL, page_count = 0`）可直接将 Managed UI 模块注册到手表桌面启动器。
  - 原生资源文件统一采用 LVGL v9 `magic=0x19, cf=0x0a`（I8 调色板）或 `cf=0x10`（ARGB8888），通过 `Canopus.toml` 的 `[resources] files` 随 `.canopus` 打包至 `/data/canopus/m.<id>/`。
- **ABI 2 模块生命周期约定（`o65m`）**：
  - `o65m` Supervisor 激活模块时直接调用 `descriptor->activate(ctx)` 而不调用 `prepare(ctx)`；所有依赖非零默认状态（如 `ipc_timer_id = -1`、`ipc_enabled = 1`、`volume_pct = 80`）的模块必须在 `activate()` 入口做幂等 `if (!prepared) prepare(ctx)` 初始化（参考 `video_player v2.1.2+`）。
  - `mediad` (`movie_async@Video0`) 在网络流 `avformat_open_input` 探测时默认 `probesize=5,000,000`（5 MB），与 `vpu5m` 叠加会触发 `mm_heap/mm_malloc.c:330` OOM panic；网络流必须显式注入 `probesize=262144`、`analyzeduration=1000000`（参考 `video_player v2.1.3+`）。
  - 亮屏与电源锁 ABI（`o65m 3.110.078`）：亮屏必须调用公开封装 `screen_turn_on(const char *tag, uint32_t source)`（`0x60F0BB01`，`source = 26`），切勿直调内部 `0x60F0A5E0`（否则会无条件递增泄漏 `g_screen.refcount`，导致常亮且遮盖息屏失效）；`wakelock_create`（`0x60F0498D`）原型为 `void *wakelock_create(uint32_t level, const char *tag)`（保持亮屏 `level = 6u`）（参考 `video_player v2.1.4`）。
- **全模块功耗、异常唤醒与收益比审计基线**：详见 [CANOPUS-POWER-WAKEUP-AUDIT.md](../analysis/CANOPUS-POWER-WAKEUP-AUDIT.md)。`sleep_h4` / `rec_export` 已实现空闲零轮询；后续新模块严禁无条件常驻打开传感器 uORB 或设置 `< 300 ms` 空转轮询。
- **离线资源落盘机制（已移除 `ReFetch`）**：
  - `Canopus` 已移除慢速联网下载的 `ReFetch`，改由 `.canopus` `[resources]`（`STAGE_RES_*` 蓝牙 L2 直推）及支持 Lua 表盘机型的 `canopus package --installer` 8 KB 分块流式落盘承接。
- **HyperOS 4 四合一核心引擎（`o65m_core v1.4.10`，统一取代已下架的独立 `frosted_glass` / `motion_vg` / `notify_bridge`）**：位于 [`canopus/modules/o65m-core-o65m/`](../canopus/modules/o65m-core-o65m/)，将三大核心基础能力与只读 HRV 状态合并为单个 Canopus ABI v2 模块，共享**单一 `500 ms` 亮屏定时器**并通过 C 内部函数直接调用（消除跨模块 `/tmp/motion_vg.abi` 跳转），同时保留导出 `/tmp/frosted_glass.abi` 与 `/tmp/motion_vg.abi` 向后兼容 `sleep_h4`。商店安装时由 `canopus_store_bridge` 自动经 CPC2（`CMD_DISABLE=4` / `CMD_REMOVE=5`）清理旧版独立模块，且模块内建运行时冲突退让保护（原三独立模块已从商店下架，源码目录仅保留归档）：
  1. **Q12 实时液态玻璃子系统**（`core_frosted_glass.inc.c` + `o65m_frosted_glass.h`）：LVGL `S:` 白名单拦截 `gaussian_blur_1/2.bin` 与 `S:/frosted/{screen,card,light,heavy}.bin`（支持 `/data/no_frosted_sys` 开关）+ `/tmp/frosted_req.txt` → PNG 快应用桥接。详见 [O65M-FROSTED-GLASS-PIPELINE.md](../analysis/O65M-FROSTED-GLASS-PIPELINE.md)。
  2. **VelaMotion 60 FPS 硬件矢量与灵动胶囊子系统**（`core_motion_vg.inc.c` + `o65m_motion_vg.h`）：Vivante VG-Lite 矢量形变、可打断阻尼弹簧、`show_pill` / `show_pill_ex` / `update_pill_text` / `dismiss_pill`、`show_breath_viz` / `show_gauge_viz`；系统 uORB 充电/高心率监听默认关闭以保续航（可在面板开启）。**反馈 #1 修复说明（仅更新 `o65m_core` 模块与文档，无固件改动，无需重刷）**：
     - 媒体活态岛文本刷新：提取共用 `mvg_format_media_buffers()` 与 `mvg_refresh_media_island_text()`（展开态标题统一按 `9u` 截断，避开右上 `×` 按钮）；`mvg_poll_media_live_island()` 中 `track_changed` 同时比对 `media_last_title` 与 `media_last_artist`，切歌及 `MVG_MEDIA_STATE_PAUSED` 状态切换均同步刷新 `pill_sub_buf` / `pill_sub_label`（` · 正在播放` / ` · 已暂停` 与 `♪ ` / `‖ `）及 `pill_body_scroll` 可见性。
     - 超级岛动画流畅度与可打断性：`pill_sp_h` 由 `O65M_SPRING_BOUNCY` 调整为与宽/纵坐标一致的 `O65M_SPRING_LIQUID`，抑制纵向过冲抖动；`mvg_island_on_body_click()` 在 `pill_closing` 期间不再丢弃点击，而是保留当前弹簧速度平滑反向 retarget 至 `MVG_ISLAND_COMPACT` / `MVG_ISLAND_BANNER`；`mvg_state_t` 新增整型布局缓存（`pill_last_w` / `pill_last_h` / `pill_last_y` / `pill_last_prog` / `pill_last_exp` / `pill_last_show_prog`，于 `mvg_close_pill()` 重置），在 `mvg_island_apply_layout()` 跳过参数未变的重复 LVGL 样式与布局调用，并通过 `child_align_changed`（仅在 `h`、`expanded` 或 `show_prog` 变化时）门控 `pill_badge` / `pill_label` 重新对齐。
     - 反馈 #2 收尾抖动修复（`o65m_core v1.4.4`）：新增 `mvg_round_i32()` 替代 `mvg_pill_tick()` 中的 `(int32_t)` 截断；仅针对超级岛像素空间弹簧微调阻尼与收敛阈值（`pill_sp_w.damping = 24.0f`，`pill_sp_h/y.damping = 26.0f`，`epsilon = 0.40f` px），不改动 `o65m_motion_vg.h` 与归一化 `[0, 1]` 弹簧调用方。
     - 媒体超级岛缺字方块修复（`o65m_core v1.4.5`）：移除 `mvg_format_media_buffers()` 中手表 MiSans 字体缺失的 `♪`（`U+266A`）与 `‖`（`U+2016`）前缀，直接配合左侧紫色圆点展示歌名（单行截断上限提升至 `10` 字符）。
     - 零遍历快应用 IPC 快路径（`o65m_core v1.4.6`，`version_code = 15`）：保持全目录 `opendir` 发现扫描为 `4.0 s`（`NB_SCAN_DIV = 8`）不变，同时在其余 `500 ms` 亮屏拍中仅对已追踪包（`g_nb.pkgs`）与内置 SDK 包（`com.canopus.store` / `com.hrv.o65m` / `com.dbg.o65m`）执行单次直查 `open("notify_cmd.json")`，消除 4 秒冷等且不增加 `opendir` 扫盘或息屏唤醒；配套 `o65m_core_sdk.js` 新增 `findCachedGlass()` 缓存预显与 `ACK_POLL_MS = 80 ms`，`canopus_store v1.2.2` 首帧即显示液态玻璃并无闪烁切换 ping-pong 槽位。
     - 超级岛圆角毛玻璃裁切修复（`o65m_core v1.4.10`，`version_code = 19`）：修复 `pill_blur_img`（原全幅 `384×300` 不透明矩形）在部分渲染路径下未被父容器 `clip_corner` 裁切、导致超级岛呈现直角正方形并遮盖圆角描边的问题；新增纯整数 `mvg_render_pill_blur_rounded()`，按实时 `iw × ih` 与圆角 `ir` 从 `108×128` 缓存直接采样并写入 1 px 抗锯齿圆角 Alpha 掩膜，图像在 `inner` 内固定 `(0, 0)` 对齐，彻底杜绝溢出。同步在 `scripts/port_q65_assets.py` 为天气背景引入 `MEDIANCUT` + Floyd-Steinberg 抖动量化（消除天空色块断层）及分天气云层 Alpha 柔化/对比系数（`clear`: `0.65/r=1.6`，`cloudy`/`native`: `1.18/r=1.8`，其余: `1.0/r=1.4`，需下一版固件重打包生效）。
     - 零轮询系统版本追踪（`o65m_core v1.4.9`，`version_code = 18`）：新增 `core_fw_version.inc.c`，在激活及打开面板时按需只读 `/quickapp/.fw_version`（由 `o65m-pack --fw-tag/--fw-variant` 与 `scripts/release_ota.py` 写入，`tag=<tag>\nvariant=<variant>\n`，不计入 `/quickapp/.rom_rev` 哈希；当某档位的 7 个受控分区与上一已发布版本字节一致时，`release_ota.py` 保持上一版 `fw_tag` 以避免产生冗余 `*_code_slim.zip`）。旧版未标记固件回退扫描 `/etc/init.d/rcS`（`com.dbg.o65m/boot.sh` → `os4_private`、`/quickapp/u.sh` → `os4`）或 `/quickapp/.rom_rev`。
     - 静音状态轮询 4 字节栈对齐修复（`o65m_core v1.4.8`，`version_code = 17`）：`mvg_poll_system_status_island()` 中的 `mute_buf[8]` 增加 `__attribute__((aligned(4)))`，避免 `FW_SYS_STATE_GET`（`0x60b52d4c`）执行 `stm.w r4, {r0, r1}` 时在 Cortex-M55 上触发 `UNALIGNED UsageFault`。
     - 超级岛 2.0 全面进化与社区反馈 #1 / #5 闭环（`o65m_core v1.4.7`，`version_code = 16`）：
       1. **实时毛玻璃胶囊背景**：在 `mvg_show_island_ex()` 创建 `pill_box` 前先直调 `fg_api_capture_and_blur()` 截取并模糊底层画面，经 4× 双线性升采样与黑曜石半透明着色写入临时 `384×300` VG-Lite PSRAM 缓冲（`pill_blur_buf`，于 `mvg_close_pill()` 立即释放），挂载于 `pill_inner` 底层并开启 `MVG_STYLE_CLIP_CORNER = 1` 随每帧弹簧坐标精准对齐。
       2. **直觉手势与更顺滑可打断弹簧**：接入 `3.110.078` 实测 LVGL v9 输入接口（`0x60a0a921` / `0x60a0a961`），支持下滑展开、上滑收起、收起态再上滑关闭，并微调 `stiffness = 280.0f` / `damping = 26.0f` / `epsilon = 0.25f`。
       3. **静音 / 音量 / 亮度系统状态弹岛**：复用现有 `500 ms` 亮屏拍直读 RAM 状态（`0x60f0b38d` / `0x609f9b15` / `0x60b52d4d` key=4），零新增定时器、息屏零唤醒，可通过 `/data/no_status_island` 或面板开关关闭。
       4. **双击媒体岛直达系统音乐 & 快应用媒体协议**：双击媒体岛（`<= 420 ms`）通过 `0x61a7cb30+4` 打开 `com.xiaomi.wear.media`（`0x00150000`）或拉起快应用播放器；`core_notify_bridge.inc.c` 新增 `op: "media"` 协议，`o65m_core_sdk.js` 新增 `updateMediaIsland()` / `clearMediaIsland()` 支持 `0..100` 实时音乐进度条（注：原厂蓝牙音乐结构体 `0x61b8a1c8` 无播放时长/进度字段，故系统蓝牙音乐不显示假进度条）。
       5. **音乐图标视觉尺寸修复（固件资源侧）**：`scripts/port_q65_assets.py` 新增 `DIFF_DIM_GLYPH_MATCH` 与 `transcode_q65_match_o65m_glyph_box()`，按原版 `o65m` `media.res` 非透明字形边界框等比缩放 `q65` 播放/暂停/切歌/音量加减图标（修正 ~1.45× 视觉偏大问题），随下一版固件构建生效。
  5. **隐藏原生截屏与可选三连击触发子系统**（`core_screenshot.inc.c` + `scripts/shot_raw_to_png.py`）：复用 `o65m_core` 单一 `500 ms` 亮屏定时器与 `fg_get_active_fb()`，按 8 KB 分块导出原生 `432×514` `/tmp/shot.raw`（16 字节 `O65S` 头 + 原始像素，无缩放无模糊），支持 `/tmp/o65m_shot.cmd`（`1` / `delay=N` / `burst=N`）及默认关闭、由 `/data/enable_shot_tap` 启用的 `/dev/uorb/sensor_accel0`（25 Hz 有界非阻塞读取，重力无关增量 `|Δx|+|Δy|+|Δz| > 12.0 m/s²`、`160 ms` 防抖、`1500 ms` 三击窗口、`2500 ms` 冷却）；宿主机用零依赖 `scripts/shot_raw_to_png.py` 无损转 PNG。
  3. **快应用托管通知桥子系统**（`core_notify_bridge.inc.c` + `notify_client.js`）：详见 [NOTIFY_BRIDGE_O65M_PROTOCOL.md](NOTIFY_BRIDGE_O65M_PROTOCOL.md)。File IPC 托管定时通知与实时倒计时胶囊，直接 C 内联调用 `mvg_api_show_pill_ex`，点击胶囊调用 `quickapp_launch_app`（`0x60A49E85`，`fp=NULL`）唤醒快应用路由直达。
  4. **内置 HRV 只读状态摘要**（`core_hrv_reader.inc.c`）：后台零轮询，仅在打开 `o65m_core` 面板时按需读取固件内置 `hrv_daemon.wasm` 落盘的 `/data/quickapp/files/com.hrv.o65m/hrv_history.jsonl` 最近一条完整 RMSSD 记录。读取器按守护进程的 384 字节行缓冲区处理跨块记录，忽略未写完的末行，并兼容 `bpm` 和旧版 `hr` 字段。
- **HyperOS 4 风格原生前端参考模块**（位于 `Canopus/modules/`）：
  - `sleep-h4-o65m`（`sleep_h4`，v2.0.1）：睡眠 + HRV 一体化原生前端；解析原厂 `view_sleep_v1` + `<YYYYMMDD>_stage_for_ui`（含睡眠效率），流式切片 `hrv_history.jsonl` 聚合昨夜睡眠 HRV，并内置 `hrv_daemon.wasm` 60s 手动测量、后台策略切换与本地 Docker (`POST /hrv-export/daemon-sync`) 局域网导出，空闲零轮询，仅测量/同步活跃态启 1s LVGL 局部刷新。
- **`bt-net` 明文 HTTP 高速传输与 TLS 卸载（`rec_export v1.2.2` + `rec_server.py`）**：
  - `rec_export v1.3.0`（`canopus/modules/rec-export-o65m/`）通过 `task_create`（`0x605c8811`）+ `waitpid`（`0x605c569d`）+ `curl_main`（`0x60769255`）以 `prio = 60` 后台拉起明文 HTTP `curl -T` 上传：采用 `--limit-rate 100k` 稳态限速 + `-H "Expect:"` 跳过 `Expect: 100-continue` RTT 停顿 + `500 ms` 文件间冷却间隔 + `20 KB` 栈（防止 `bt-net` / NuttX IOB 耗尽重启；所有 `argv_curl` 字符串字面量严格保留在 `SHF_STRINGS` `.rodata.str1.1` 以通过 Canopus `elf-verifier`），并在表端提供「修改电脑接收 IP」编辑子页与基于 `failed_list.txt` 持久化的「仅导出失败的录音」重试能力（同步支持 `PUSH_FAILED` / `LIST_FAILED` 蓝牙命令），并在 `v1.3.0` 中配合 `rec_server.py` `/upload_status/<name>?size=<N>` 与 `.part` + `Content-Range`（`curl -C <offset> -T`）实现大文件断点续传、已传秒过与动态 `--max-time`（300–7200 s）。
  - 宿主机/Termux 零依赖中转 [`rec_export_server/rec_server.py`](../rec_export_server/rec_server.py) 除 `/upload/<name>` 与 `/files/<name>` 外，新增 `/videos/<name>`（`GET`/`HEAD` + `Accept-Ranges: bytes` / `206 Partial Content`）、`/videos.json` 与 `/proxy?url=<http_or_https_url>` TLS 卸载流式转发（默认仅允许 `127.0.0.1`/`::1` 回环访问以适配 Termux `bt-net`，局域网需显式传 `--allow-lan-proxy`）。

### 2. 硬件视频播放器（`video_player v2.1.8+`）跨应用调用、码流规范与在线视频客户端架构

完整 IPC 协议与 JS SDK 参见 [`canopus/modules/video-player-o65m/README.md`](../canopus/modules/video-player-o65m/README.md) 与实战样例 [`iptv_quickapp/`](../iptv_quickapp/)。

#### 2.1 跨应用调用方式（File IPC，无需改固件）

任意快应用或原生模块都可通过读写约定的 JSON 文件调用 `video_player` 硬解服务（模块激活后以 `150 ms` 间隔监听当前调用方目录的 `vp_cmd.json`，每 `450 ms` 扫描 `/data/quickapp/files/<包名>/vp_cmd.json` 与全局 `/data/canopus/vp_cmd.json`，消费后立即 `unlink` 并原子写回 `vp_status.json`）：

- **快应用接入**：直接复用 `iptv_quickapp/src/common/vp_client.js`，向 `internal://files/vp_cmd.json` 发送指令并轮询 `internal://files/vp_status.json`：
  - `ping`：探活并续期 `ttl_sec` 租约（验证 `st.service === "video_player"` 与 `st.version`）；
  - `play`：支持 `internal://files/...`、`internal://cache/...`、`/data/...` 本地文件，以及 `http://` / `https://` / `rtsp://` / `rtmp://` 网络流（URL 最长 `1535` 字节，支持可选点播时长 `duration`）；支持全屏（默认 `0,0,432,514`）或内嵌窗口 `(x, y, w, h)`、`hud`（`0/1`）、`touch_pass`（`1` 时触控穿透给底层快应用手势层）、`loop`、`volume`（`0..100`）、`ttl_sec`（防僵尸浮层看门狗）、以及 `referer` / `user_agent` / `cookie` / `headers` / `reconnect` / `options`；
  - 播控指令：`pause`、`resume`、`seek`（`sec` / `delta`）、`volume`、`rect`（播放中动态缩放/移动浮层，不重启 VPU）、`hud`、`toast`（顶层半透明药丸提示）、`stop`。
- **原生模块 / WAMR 守护进程接入**：直接向 `/data/canopus/vp_cmd.json` 写入同类 JSON 指令即可复用，无需自行操作 `lvx_video_*` 或 MPU 切分。

#### 2.2 合理使用与稳定性红线

1. **模块升级后必须重启手表**：Canopus Supervisor（`CAN-P0-005`）不支持对已常驻内存的模块做热替换。通过商店或 `canopus-push` 升级 `video_player` 后，必须重启一次手表才会加载新版 ELF（可通过 `vp_status.json` 的 `version` 字段核对）。
2. **严格遵守内存预算（`vpu5m` 5 MB 堆）**：播放期间 `video_player` 会动态切出 5 MB Non-Cacheable MPU 堆给 Hantro VPU。前台快应用应保持轻量（避免缓存大图/超大列表），并在 `onBackPress` / `onHide` / `onDestroy` 中**务必调用 `stop` / `destroy()`** 释放浮层与 VPU 堆，同时开启 `ttl_sec`（建议 `10–20 s`）防快应用异常退出后残留僵尸浮层。
3. **网络流探测内存限制（`v2.1.3+` 已内置）**：`mediad`（`movie_async@Video0`）对网络流默认 `probesize = 5 MB`，与 `vpu5m` 叠加会触发 `mm_malloc` OOM panic。`v2.1.3+` 已自动为所有网络流注入 `probesize=262144` 与 `analyzeduration=1000000`，业务侧无需重复配置，但升级后切记重启生效。
4. **退场、二次起播与亮屏锁保护（`v2.1.5+`）**：停止播放前先同步 `flush` 再 `lvx_video_stop`，`v2.1.5+` 在停播后自动等待 `600 ms` 冷却期再拉起下一条 `play`（避免 0 ms 撞上 `mediad` 异步释放导致二次起播卡加载），并实时校验硬件 MPU R15 防止休眠唤醒后失配；`vp_client.js` 已内置串行发送队列防 `vp_cmd.json` 覆写丢指令；`v2.1.4+` 修复了 `screen_turn_on` / `wakelock_create` 签名并在 `pause` / `eof` / `stop` 时释放亮屏锁。

#### 2.3 推荐编码格式与码流规格（Hantro x170 VPU + `o65m`）

| 维度 | 推荐规格（最稳） | 兼容上限 / 避坑提醒 |
| :--- | :--- | :--- |
| **视频编码** | **H.264 (AVC)**，`Baseline` 或 `Main Profile`，8-bit `yuv420p`，`refs=2..3`，GOP `1–2 s` | **不支持** H.265 (HEVC)、AV1、VP9、10-bit；高 Profile + 多参考帧易撑爆 5 MB VPU DPB |
| **音频编码** | **AAC-LC**（44.1 / 48 kHz，单声道或立体声，`48–96 kbps`） | 避开 AC-3 / EAC-3 / Opus-in-MP4；固件仅内置 `libfdk_aac` |
| **分辨率与帧率** | 像素总数 `≤ 307,200`（如 **`640×360`** / `480×480` / `432×512` @ `24–30 fps`）；**超 480 需传 `outputWidth`/`outputHeight`** | 反汇编确认 `h264_mcvdec`（`0x617e2610`）默认输出 **`480×480`**，且 `PPCheckConfig`（`0x60fa6522`）禁止一轴放大另一轴缩小；对 B 站 360P（`640×360`）传 `outputWidth: 432, outputHeight: 240`（纯硬件下采样，且省 55% PP 缓冲），对竖屏 `432×512` 传 `outputWidth: 432, outputHeight: 480`，即可零固件改字节直出 |
| **码率（`bt-net` 在线流）** | **总码率 `300–600 kbps`**（视频 `250–500 kbps` + 音频 `48–64 kbps`） | `bt-net` 稳态带宽约 `100–150 KB/s`（`800–1200 kbps`），超过易卡顿或缓冲积压 |
| **码率（本地 Flash MP4）** | **`800 kbps – 2 Mbps`**（强烈建议 `-movflags +faststart` 把 `moov` 放文件头） | 避免把 `moov` 放文件尾导致首帧慢或网络点播反复 seek |
| **封装容器** | `.mp4`（单文件音视频合流）、MPEG-TS（`.ts`）、HLS（`.m3u8` + H.264/AAC `.ts`）、HTTP-FLV | `Video0` 为单输入管线，**不支持 DASH 音视频分离双流（`.m4s`）直接播放** |

#### 2.4 开发在线视频客户端（如 B 站 / 网盘播放器）的 HTTPS 协议栈方案

面向 B 站这类需要 **HTTPS + 防盗链 Header（`Referer` / `User-Agent` / `Cookie`）** 的在线视频站点，在 `o65m` 上完全可行，建议按场景在三种架构中选择：

1. **方案 A：内置 `curl` 拉取缓存 + `video_player` 本地播放（纯手表独立、免外部服务器）**
   - 固件已内置带完整 TLS/HTTPS 能力的 `curl`（`0x60769255`），原生模块或 WAMR 守护进程可直接用 `curl` 带 `-H "Referer: ..."` / `-b "SESSDATA=..."` / `--limit-rate 100k` 将低码率单文件 MP4（例如 B 站 `playurl` 接口传 `fnval=1&qn=16` 获取 360P H.264+AAC 单文件）下载到 `/data/quickapp/cache/<包名>/`，再交由 `video_player` 本地零 TLS 硬解播放。
   - **优势**：把 **TLS 内存峰值** 与 **VPU 5 MB 堆** 完全错峰隔离，彻底避免并发 OOM，且支持断点续传与离线回看。
2. **方案 B：手机 Termux `rec_server.py /proxy` 做 HTTPS TLS 卸载（推荐在线流式播放）**
   - 快应用用 `@system.fetch` 调站点 API 拿到 `https://` MP4/HLS 直链后，将其拼成 `http://127.0.0.1:8768/proxy?url=<urlencoded>` 交给 `video_player`（同时照常传 `referer` / `user_agent` / `cookie`，`/proxy` 会自动透传 `Range` 与请求头）。
   - **优势**：由手机侧完成 TLS 1.3 握手与加解密，手表端走纯明文 `bt-net` 硬解，**零 TLS 内存/CPU 负担、无需电脑/公网服务器**。
3. **方案 C：手表直连 `https://` 或局域网转码（按片源形态抉择）**
   - **手表直连 `https://`**：`video_player v2.1.3+` 支持直接传 `https://` URL 与 `referer`/`user_agent`/`cookie`，但仅建议用于低码率 360P H.264+AAC 单流（Cortex-M55 并发跑 TLS + VPU 堆余量较紧）。
   - **局域网轻量转码**（如自宅服务器 / PC 跑 FFmpeg）：当片源是 **DASH 音视频分离（`m4s`）**、**H.265/AV1** 或 **1080p 高码率直播源** 时，由服务端实时转封装/转码为 `480×270`~`640×360` H.264+AAC（`400–600 kbps`）明文 HTTP/HLS 流喂给手表，是 IPTV 与高清站点的最佳体验方案。

### 3. 本地编译、测试与调试命令

```bash
cd tools/o65m-pack && cargo test && cargo build --release && cd ../..
python3 -m unittest discover -s scripts -p "test_*.py" -v
python3 -m unittest rec_export_server/test_rec_server.py -v
cd hrv_quickapp && npm test && cd ../canopus_store && npm test && cd ../debug_quickapp && npm test && cd ..
python3 scripts/build_docs_site.py --repo-root . --out-dir docs_site_dist
python3 debug_bridge/debug_server.py --host 0.0.0.0 --port 9999 --stage-port 9998 --keepalive 5
```

在 `Canopus` 仓库（`feat/o65m`）构建与打包原生模块：

```bash
cargo test -p canopus-cli
cargo run -p canopus-cli -- build --manifest modules/sleep-h4-o65m/Canopus.toml --target redmi-watch-5-esim-3.110.078
cargo run -p canopus-cli -- package --manifest modules/sleep-h4-o65m/Canopus.toml
```

### 4. NuttX 真机调试禁忌

- `ls` 仅支持 `ls -l`（不支持 `ls -la`）。
- 严禁通过 `debug_agent` 执行 `uorb_listener -l`。
- NSH `mw` 会先读后写，**严禁**对 Cortex-M55 Write-Only 缓存寄存器（`0xe000ef70` / `0xe000ef50`）调用 `mw`（会直接触发 BusFault）。

## 四、仓库目录与逆向分析索引

- [`tools/o65m-pack/`](../tools/o65m-pack/)：Rust 并行固件修补与 ROMFS 打包引擎
- [`canopus/`](../canopus/)：实机验证版 Supervisor、在役原生模块与 Rust 模板
- [`canopus_store/`](../canopus_store/) / [`hrv_quickapp/`](../hrv_quickapp/) / [`debug_quickapp/`](../debug_quickapp/) / [`iptv_quickapp/`](../iptv_quickapp/)：表端快应用源码与单测
- [`debug_bridge/`](../debug_bridge/)：WAMR 原生守护进程、宿主机调试控制台与 `boot.sh.example`
- [`scripts/`](../scripts/)：Python 补丁参考实现、表盘生成、商店清单与文档站生成器（`build_docs_site.py`）
- [`docs/CODING_AGENT_GUIDE.md`](CODING_AGENT_GUIDE.md)：面向 Claude Code / Cursor / Codex / Antigravity 等 Coding Agent 的全仓上下文与协作指南
- [`docs/CANOPUS_O65M_MODULE_DEV_GUIDE.md`](CANOPUS_O65M_MODULE_DEV_GUIDE.md) & [`AGENTS.md`](../AGENTS.md)：Canopus 模块开发规范与机器级 ABI 约束
- 逆向分析与排障档案（[`analysis/`](../analysis/)）：
  - [CANOPUS-O65M-BRINGUP.md](../analysis/CANOPUS-O65M-BRINGUP.md)
  - [VIDEO-PLAYER-O65M.md](../analysis/VIDEO-PLAYER-O65M.md)
  - [O65M-FROSTED-GLASS-PIPELINE.md](../analysis/O65M-FROSTED-GLASS-PIPELINE.md)
  - [QUICKAPP-ROMFS-DEBLOAT.md](../analysis/QUICKAPP-ROMFS-DEBLOAT.md)
  - [NATIVE-DEBUG-AND-WAMR.md](../analysis/NATIVE-DEBUG-AND-WAMR.md)
  - [RECOVERY-AND-BOOT-ARCHITECTURE.md](../analysis/RECOVERY-AND-BOOT-ARCHITECTURE.md)
  - [HYPEROS4-GRASSLTE-MCU-PORTABILITY.md](../analysis/HYPEROS4-GRASSLTE-MCU-PORTABILITY.md)
  - [CURRENT-FIRMWARE-SENSOR-ACCESS.md](../analysis/CURRENT-FIRMWARE-SENSOR-ACCESS.md) / [HEALTH-SENSOR-INTERFACES.md](../analysis/HEALTH-SENSOR-INTERFACES.md)
  - [QUICKAPP-BRIDGE.md](../analysis/QUICKAPP-BRIDGE.md) / [AP-PATCH-ACCEPTANCE-RECOVERY.md](../analysis/AP-PATCH-ACCEPTANCE-RECOVERY.md) / [LOADING-OPTIONS.md](../analysis/LOADING-OPTIONS.md)


## o65m 动效和健康前端验证

- 从本仓库根目录运行 `python3 -m unittest scripts.test_h4_frontend scripts.test_svg2vmot scripts.test_build_docs_site -v`。需要宿主机 C 编译器，血氧转码用例需要 Pillow。内置演示源见 [build_vmot_demos.py](../scripts/build_vmot_demos.py)。通过 `python3 -m scripts.build_vmot_demos` 再生成当前发布模块 `o65m-core-o65m/vmot_demos.h`。
- 在 Canopus 仓库根目录运行 `sh scripts/test_o65m_health_pages.sh`。测试用合成数据调用实际 UI 树构建器，检查空记录、睡眠分期和 HRV、压力四档、呼吸阶段与结束页。保留共享头文件 `modules/h4_health_ui.h`。未修改数据解析器、呼吸计时引擎、健康上传协议或原厂入口。
- [port_q65_assets.py](../scripts/port_q65_assets.py) 的 `--patch-egmi` 为 `oxygen.res` 显式映射测量与提醒资源。按循环相位从 50 帧中选择 26 帧，等比缩放至 240×240 黑色画布，保留原有文件键和压缩方式。两张提醒图按原尺寸转码。缺少所需资源或尺寸不符时整组跳过，检查返回的 `spo2_replaced` 是否为 28。动画节奏、读数及上传由原厂应用负责。
- 设备验收需检查测量页文字是否遮挡波形、循环衔接、压力卡片裁切、呼吸阶段切换、胶囊快速反向与退出重开。绘制统计只包含 GPU 清屏、路径提交和等待完成的时间。屏幕呈现帧率、功耗和稳定性需在手表上另测。

## QuickApp 接入 `o65m_core` 统一 SDK（`v1.4.0+` 参考样例）

自 `o65m_core v1.4.0` 起，快应用可通过单一沙箱通道（`internal://files/notify_cmd.json` → `notify_status.json`）直接调用全部三大原生引擎，无需申请额外权限或触碰 `/tmp`：

- **统一 SDK 源文件**：`canopus/modules/o65m-core-o65m/quickapp_sdk/o65m_core_sdk.js`（直接复制到快应用 `src/common/` 即可；未安装 `o65m_core` 时所有接口自动优雅降级为 `{ ok: false }`，不抛异常）。
- **新增原生 IPC 指令**：
  - `op: "glass_capture"`：将实时模糊液态玻璃 PNG 渲染至调用方自己的 `internal://files/<out>`（严格限制单层文件名，防路径穿越）；SDK 交替使用 `*_0.png` / `*_1.png` 双槽位无查询串 URI 并经 `file.get` 校验文件存在且大小 `>= 68` 字节（异常时优雅回退纯黑背景），页面侧必须将 `<image class="glass-bg">` 置于常驻 `<div class="glass-layer">` 内作为 `<stack>` 第 0 个子节点，避免异步 `if` 挂载置顶遮挡触控（`canopus_store v1.2.1`、`debug_quickapp v1.3.1` 及 `hrv_quickapp` 均已同步修复，并修正商店卡片右侧与调试桥左上角圆角安全边距）。
  - `op: "motion_demo"`：触发原生 60 FPS VelaMotion VG-Lite 矢量形变演示（`mode`: `pill` | `morph` | `breath` | `gauge`）。
  - 超级岛 2.0 & 通知：`showIsland()`、`scheduleNotify()`、`startLiveCountdown()`、`startLiveStopwatch()`、`updateLive()`、`endLive()`、`updateMediaIsland()`、`clearMediaIsland()`、`consumePendingAction(router)`。
- **三个官方参考样例**：
  - **模块商店**（`canopus_store`）：实时液态玻璃底图 + 安装完成/失败超级岛通知跳回 + 设置页「液态玻璃 / VG 动效 / 超级岛」三合一开发者交互演示。
  - **调试桥**（`debug_quickapp`）：实时液态玻璃底图 + 调试连接使用 `lease` 展示状态，断开或休眠时撤销+ 更新完成超级岛通知。
  - **HRV 监测**（`hrv_quickapp`）：实时液态玻璃底图 + 手动静息采集确认启动后申请 `hosted` 倒计时胶囊 + 测量完成 RMSSD/心率超级岛通知直达 `pages/history`。
- **超时传输包自动回收（`core_mass_gc.inc.c`）**：累计 60 秒前台计时后，按 `CLOCK_REALTIME` 检查至少 6 小时未更新的文件。仅处理 `/data/mass/tmp/` 内普通文件、`/data/mass/` 根目录的 `.tmp` 和 `.part`、无待处理安装指令的商店 `stage/*.canopus`。跳过子目录、隐藏文件和 2026 年前的无效时间戳，删除前复核大小和修改时间。每个 tick 最多扫描一个目录，动效播放期间延后清理。`/data/no_mass_gc` 可禁用清理。

#### 超级岛 2.0 交互浮窗与分层后台资源申请指南（`o65m_core >= 1.4.0`）

快应用接入 `o65m_core_sdk.js` 时，应按业务场景选择对应的后台资源模式，避免无节制常驻唤醒 AP 核耗电：

| 业务场景 | 推荐模式 / SDK 接口 | 功耗与策略 | 参考样例 |
| --- | --- | --- | --- |
| 保留浏览进度、退后台零耗电 | **软墓碑** `saveTombstone()` + `restoreTombstone()`（可选 `pinIsland: true`） | 快照存盘，恢复入口按 TTL 撤销 | `canopus_store`（`pages/index/index.ux`） |
| 倒计时、提醒、进度追踪 | **托管后台** `requestBackground({ mode: 'hosted', ttlSec })` | 由 `o65m_core` 统一托管（全局 16 槽位 / 单包 4 槽位），快应用可立即退出 | `hrv_quickapp`（60 秒静息测量） |
| 短时会话、调试桥、传输同步 | **限时租约** `requestBackground({ mode: 'lease', ttlSec: 30..1800 })` | 计时到期仅回收展示槽，视频播放器包名限制（`err=6`） | `debug_quickapp`（10 分钟状态展示） |
| 不打断当前前台的快捷状态与操作 | **交互浮窗** `showMiniWindow({ progress, primaryLabel, secondaryLabel })` | 渲染于 `lv_layer_top()`，支持进度条、双操作键与右上 `×`，点击回调通过 `notify_action.json` 精准路由 | 三款快应用及商店设置页演示按钮 |
| 第三方快应用音乐播放器联动超级岛 | **快应用媒体岛** `updateMediaIsland({ title, artist, playing, progress, uri, params })` / `clearMediaIsland()` | 复用超级岛 2.0 媒体卡片（毛玻璃背景 + `0..100` 实时进度条 + 上下曲/暂停键），双击胶囊直接拉起快应用指定页面；活跃期间保护不被系统蓝牙音乐覆盖，10 分钟无更新自动让出 | `o65m_core_sdk.js` (`v1.4.7+`) |

#### 快应用与 `o65m_core` 交互协议速查（`v1.4.6 ~ v1.4.7` 新增）

1. **沙箱文件通道与响应延迟**：
   - 快应用只需向自身沙箱目录写入 `internal://files/notify_cmd.json`，并轮询 `internal://files/notify_status.json` 等待同 `seq` 的 ACK（`o65m_core_sdk.js` 已内置 `80 ms` 轮询与串行队列）。
   - `o65m_core v1.4.6+` 保持全目录 `opendir` 首次发现为 `4.0 s`（每 8 拍一次），但对**已追踪过的包名**及三款内置快应用在其余 `500 ms` 亮屏拍直查 `open("notify_cmd.json")`，常规交互延迟为 `~0.5 s`（息屏零唤醒）。

2. **液态玻璃首帧缓存预显（`findCachedGlass()` + `captureGlass()`）**：
   ```js
   import { o65mCore } from '../../common/o65m_core_sdk'

   // onShow()：先读上次生成的 ping-pong 缓存图，首帧零黑屏
   const cached = await o65mCore.findCachedGlass({ out: 'glass_bg.png' })
   if (cached) this.glassBgUri = cached

   // 后台抓屏重算，写入另一槽位后无闪烁切换
   const res = await o65mCore.captureGlass({ out: 'glass_bg.png', w: 108, h: 128, r: 6 })
   if (res.ok && res.uri) this.glassBgUri = res.uri
   ```

3. **快应用音乐超级岛协议（`op: "media"`，`o65m_core >= 1.4.7`）**：
   - **JS SDK 调用**（切歌、暂停、进度变化时重复调用，核心引擎原位刷新文本与进度条，不重建 LVGL 树、零闪烁）：
     ```js
     // 展示或刷新音乐超级岛（含 0..100 实时进度条）
     await o65mCore.updateMediaIsland({
       id: 'qa_music',
       title: '晴天',
       artist: '周杰伦',
       playing: true,
       progress: 42,              // 0..100；省略或 -1 表示不显示进度条
       accentRgb: 0xA78BFA,
       uri: 'pages/player',       // 用户双击媒体岛时拉起的快应用页面
       params: { trackId: 101 }
     })

     // 停止播放或退出时关闭
     await o65mCore.clearMediaIsland('qa_music')
     ```
   - **底层 `notify_cmd.json` 原始报文格式**（不使用 JS SDK 时亦可直接按此格式写入）：
     ```json
     {
       "seq": 1001,
       "op": "media",
       "id": "qa_music",
       "active": true,
       "title": "晴天",
       "artist": "周杰伦",
       "playing": true,
       "progress": 42,
       "accentRgb": 10980346,
       "uri": "pages/player",
       "params": { "trackId": 101 },
       "validUntil": 1766500000
     }
     ```
   - **手势与双击回跳**：用户下滑展开媒体卡片、上滑收起、收起态再上滑关闭；双击媒体岛（`<= 420 ms`）时，`o65m_core` 写入 `internal://files/notify_action.json` 并调用 `quickapp_launch_app` 拉起快应用，入口页 `onShow()` 调用 `await o65mCore.consumePendingAction(router)` 即可自动跳转至 `pages/player`。

### 交互回归检查

- 单文件 IPC 全目录发现每 8 个 `500 ms` 前台 tick 扫描一次，已追踪包名与三款内置快应用在每个 `500 ms` 亮屏拍直查 `notify_cmd.json`。SDK 按序等 ACK（`80 ms` 轮询），短时展示命令（含 `media`）携带过期时间 `validUntil`。页面隐藏时调用 `cancelPageEffects()` 取消排队中的玻璃、动效和探测请求，保留托管任务。所有应用的 SDK 副本需与模块目录源文件同步。
- `bg_lease` 不申请系统保活，也无法强制结束进程。仅 `hosted` 倒计时跨重启恢复，`lease` 随模块退出释放。副按钮取消计时后写入动作文件，由应用处理业务命令。计时结束不能证明业务已完成。
- 在手表上交叉检查来电、系统通知、媒体切歌替换浮窗，检查 × 与副按钮命中区域、返回栈、熄屏后再次抬腕、安装途中切后台、手动采集冷启动停止与调试桥休眠确认。主机测试不覆盖固件触摸事件与真实功耗。
- 仅在合并 `breath.res` 动画时启用 `deduplicate=True`。对其他应用全局去重会改变 ROMFS 中后续文件的偏移，放大按位置计算的 OTA 差分。新版 Lab 的 `breath.res` 随 ROM 分发。Pages 仍向旧设备提供同一份资源的兼容下载，不要从新版 ROM 删除该文件。
