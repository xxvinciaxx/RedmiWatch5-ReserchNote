# REDMI Watch 5 eSIM (`o65m`) 强化固件与原生插件生态

> 基于 [sensen1234/RedmiWatch5-ReserchNote](https://github.com/sensen1234/RedmiWatch5-ReserchNote) 持续演进（Apache-2.0），当前主线版本 **`v2.1.3`**。
>
> [!WARNING]
> **仅限 REDMI Watch 5 eSIM（`miwear.watch.o65m`，固件 `3.110.078`）**，蓝牙版或其他型号切勿刷入。

## 在线文档与下载站（国内直连）

- **文档首页**：[`https://canopus-store-o65m.pages.dev/`](https://canopus-store-o65m.pages.dev/)
- **普通用户指南（推荐先看）**：[`https://canopus-store-o65m.pages.dev/user/`](https://canopus-store-o65m.pages.dev/user/)（源文件：[docs/USER_GUIDE.md](docs/USER_GUIDE.md)）
- **在线固件下载页（轻量增量包）**：[`https://canopus-store-o65m.pages.dev/releases/`](https://canopus-store-o65m.pages.dev/releases/)
- **开发计划与进度**：[`https://canopus-store-o65m.pages.dev/roadmap/`](https://canopus-store-o65m.pages.dev/roadmap/)
- **报 Bug / 提建议（免登录）**：[`https://canopus-store-o65m.pages.dev/feedback/`](https://canopus-store-o65m.pages.dev/feedback/)

## 核心亮点一览（`v2.1.3`）

- **解除限制 + GPS 彻底可用**：应用/表盘安装上限从 20 提升到 256，释放额外可用空间；彻底修复第三方快应用 GPS 搜不到星、海拔不刷新及 eSIM 异常掉线问题。
- **表端模块商店，一键装原生插件**：刷机后无需电脑，在手表打开「模块商店」即可在线安装和更新各类原生扩展。
- **全线收口为 2 款 HyperOS 4 杂交固件（原 `os4_lab` 已验证合并）**：仅保留 **`os4`（公开主力版）** 与 **`os4_private`（极客满血版）** 两款，全线标配全量 HyperOS 4 视听与原生 App 资源（含 **829 枚全量零解压热图标 + 255 KB 字体缓存 + 内置 2.97 MiB 精简 OS 4 呼吸动画**）、上游 Canopus Supervisor + 多语言包（`canopus_i18n.bin`）、低功耗 24h HRV 后台与完整 GNSS 修复，并提供 `< 25 MiB` 的 `*_code_slim.zip` 同档增量包。
- **超越原厂的 `o65m_core v1.4.9` 核心引擎与快应用 SDK**：四合一原生引擎集齐 **Q12 实时液态玻璃、VelaMotion 60 FPS VG-Lite 矢量动效、超级岛 2.0 声明式交互浮窗（支持进度条、双快捷按钮与媒体活态岛）、软墓碑/分层后台租约（取代固件级快应用后台保活）、当前固件发布标签/变体识别、隐藏原生截屏与 6 小时传输残留自动 GC**，并配套官方 `o65m_core_sdk.js` 及三款自研快应用分层参考样例。
- **全链路深度续航治理（`v2.1.2 ~ v2.1.3`）**：Canopus Supervisor 升级事件驱动低功耗定时器，彻底解除原 10 ms 定时器锁死 XRing AP `10.1 ms` 深睡门槛的问题；固件全线关闭 `offline_log`（消除 `log_service` 每次 kmsg `fsync()` 与 5 MB `gzip`）、静音 `dvfs_cpufreq_notifier` 调频日志、设置 `OFONO_RIL_TRACE=0`，移除固件级快应用后台保活/8 ms 触控轮询，并由独立模块 `cpu_freq v2.0.0`（原生 `cpufreq_qos`，100% eSIM 安全）承接按需亮屏调频。
- **手表看视频 & 录音高速导出**：内置硬件视频播放服务（支持本地 MP4、IPTV 与在线直播流畅播放）；录音机支持直连安卓手机 Termux 高速导出（提速 5–8 倍，支持断点续传）。
- **防变砖安全模式**：内置开机错峰启动与三连异常重启自动熔断，遇到插件冲突会自动退回纯净原厂系统开机，不会变砖；`cpc_boot_init` 开机自动清理 `/data/app/system/uninstall_app.db` 防止商店/管理器图标被误删。

### 近期突破（Sprints 1–3）

- **HyperOS 4 原生健康前端矩阵**：Canopus Store 新增 **`pressure_h4 v1.1.0`**（压力/情绪原生前端，四档状态视觉）、**`breath_h4 v1.1.0`**（呼吸训练原生前端，三种节奏与 Canopus ABI 2 触觉引导），并升级 **`sleep_h4 v2.1.0`**（新增近 7 日睡眠趋势与 V6 JSONL 快照导出至 `/data/canopus/m.sleep_h4/sleep_hrv_v6_snapshot.jsonl`）。
- **模块商店自管理**：商店内建「禁用 / 卸载」功能（`disable` / `remove` 桥接命令），无需电脑即可管理已装模块。
- **功耗与深睡验证**：`ui_boost.wasm` 接入 CI 构建与单测，息屏通过 `/dev/uorb/screen_status0` 阻塞等待实现零唤醒；完成 MPU 深睡唤醒 `RLAR.PXN=0` 持久化静态审计（`xr_mpu_init` 在冷启与深睡唤醒路径均会执行，Region 1 持续解锁，无需 `pmconfig stay normal`，详见 [analysis/O65M-MPU-DEEPSLEEP-AUDIT.md](analysis/O65M-MPU-DEEPSLEEP-AUDIT.md)）。
- **开发者工具链**：新增 **`MASS`** 高速离线模块打包与表端 `mass_install`（`scripts/pack_mass_module.py`）、蓝牙 RFCOMM SPP 控制台探测客户端（`scripts/rfcomm_console.py`，`UUID 0x1101` / `SCN 5`，详见 [analysis/O65M-RFCOMM-SPP-CONSOLE.md](analysis/O65M-RFCOMM-SPP-CONSOLE.md)）、`q65` 表盘 LZ4→RLE 转码（`scripts/port_q65_assets.py --port-watchfaces`）以及 `grasslte` 科学计算器 RPK 移植（`scripts/port_hyperos4_assets.py --include-calculator-rpk`）。


## 相较于原厂 HyperOS 3 与原厂 HyperOS 4 的核心优化

| 维度 | 原厂 HyperOS 3 (`3.110.078`) | 原厂 HyperOS 4 (`q65` / `grasslte`) | 本项目强化版（`o65m` 杂交 + `o65m_core v1.4.9`） |
| :--- | :--- | :--- | :--- |
| **交互与动效** | 仅基础通知弹窗，无系统级液态玻璃 | 全新图标/字体/音效，无第三方超级岛浮窗开放能力 | **超越原厂 OS 4**：实时 Q12 液态玻璃 + **60 FPS VG-Lite 超级岛 2.0 声明式交互浮窗**（不打断前台、支持进度条与双操作键）+ 全局 LVGL 弹簧物理曲线 + 媒体活态常驻岛 |
| **流畅度与续航** | 全量图标 RLE 实时解压，默认小字体缓存；`offline_log` 频繁 `fsync` + `OFONO_RIL_TRACE=1` | 依赖新一代芯片算力 | **全线标配 829 枚零解压热图标 + 255 KB 字体缓存 + AP 深睡解锁 + `offline_log`/DVFS/RIL 冗余日志静音**；保留原厂 16 ms 低功耗触控，亮屏 `200/250/500 MHz` 由商店独立 `cpu_freq v2.0.0`（原生 `cpufreq_qos`）按需控制，极客版叠加 Tileview 零透明混合与遥测裁剪 |
| **空间与资源效率** | 应用/表盘上限 20 个，预留 350 MB，`breath.res` 臃肿占 19.25 MiB | 资源分区独立 | 上限扩至 **256 个**、释放预留至 32 MB；通过 EGMI 索引去重与无损裁剪将 OS 4 `breath.res` 压至 **2.97 MiB**（狂省 16.28 MiB），并内置 **6 小时传输残留自动 GC** |
| **快应用后台与生态** | 仅原厂音乐有 60s 后台槽位，普通快应用退后台即死，无 `@system.notification` | 同样对第三方快应用严格封闭 | **超越原厂 OS 4**：Canopus 原生 C/Rust 插件生态 + 官方 `o65m_core_sdk.js` **软墓碑 / 16 槽零功耗托管后台 / 限时租约（屏蔽视频播放器偷电）**，兼顾多任务与续航 |
| **健康与专业数据** | 仅基础心率/压力，无开放 HRV 原始记录 | 封闭生态，不支持导出至专业训练平台 | 内置低功耗独立沙箱 **`hrv_daemon.wasm`**（默认节能单路 PPG / 睡眠 30m · 清醒 60m + 息屏 `screen_status0` `poll()` 零唤醒，可切双路融合）与 HyperOS 4 健康前端三件套（`sleep_h4 v2.1.0` / `pressure_h4 v1.1.0` / `breath_h4 v1.1.0`），配套 Docker 趋势看板一键导出 **Intervals.icu / Apple Health / Health Connect** |
| **定位、影音与实用性** | 第三方快应用 GPS 丢帧/海拔锁死；蓝牙导录音极慢；无硬件视频播放 | 同平台受限，无第三方硬件视频服务 | 彻底修复 GNSS 静止/海拔/EPO；内置 **Hantro x170 硬件视频播放服务**（本地 MP4 / IPTV / B 站流媒体）与 **`rec_export` 高速录音导出**（提速 5–8 倍，支持断点续传） |

## 按身份选择入口

| 你的需求 | 直达入口 |
| :--- | :--- |
| **我是普通表友，想选包、刷机、装插件** | 👉 **[普通用户指南 (`docs/USER_GUIDE.md`)](docs/USER_GUIDE.md)** |
| **我是开发者，想看固件地址、写模块或做二次开发** | 👉 **[开发者文档 (`docs/DEVELOPER_GUIDE.md`)](docs/DEVELOPER_GUIDE.md)** |
| **我用 AI / Coding Agent 协作开发** | 👉 **[Coding Agent 指南 (`docs/CODING_AGENT_GUIDE.md`)](docs/CODING_AGENT_GUIDE.md)** |

<details>
<summary>展开查看开发者与架构档案直达链接</summary>

- [最新 GitHub Releases 下载](https://github.com/xxvinciaxx/o65m-hyperos4-hybrid/releases/latest)
- [录音机高速导出与手机视频中转教程](rec_export_server/README.md)
- [Canopus `o65m` 模块开发规范](docs/CANOPUS_O65M_MODULE_DEV_GUIDE.md)
- [Canopus 全模块功耗、唤醒与收益比审计报告](analysis/CANOPUS-POWER-WAKEUP-AUDIT.md)
- [MPU 深睡唤醒 `RLAR.PXN=0` 持久化审计报告](analysis/O65M-MPU-DEEPSLEEP-AUDIT.md)
- [蓝牙 RFCOMM SPP 控制台分析](analysis/O65M-RFCOMM-SPP-CONSOLE.md)
- [全部逆向分析与排障档案 (`analysis/`)](analysis/)

</details>
