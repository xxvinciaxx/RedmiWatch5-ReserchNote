# REDMI Watch 5 eSIM (`o65m`) 开发计划与进度

> 本页同步记录固件补丁、Canopus 原生生态与健康/影音套件的当前开发状态。如果你有功能想法或遇到 Bug，欢迎直接去 [反馈与许愿池](/feedback/) 提交（无需 GitHub 账号）。

## 一、已完成并实机验证（Done）

| 领域 | 项目 / 模块 | 当前状态 | 核心成果 |
| :--- | :--- | :---: | :--- |
| 固件基础补丁 | `o65m-pack` Rust 打包引擎 + Python 补丁 | 已发布 (`v1.2.13`) | 应用/表盘上限 `20 → 256`、空间保留 `350 MB → 32 MB`、精简 17 个冗余轻应用（省约 6.49 MB）、禁用 `onetrack` |
| 通信与稳定性 | WAMR 多实例 eSIM 修复 | 已发布 | 修复二次启动 `iwasm` 破坏 `/etc/ofonod.aot` 导致的 eSIM/通话/飞行模式异常 |
| 定位与导航 | GNSS 全套修复（GPS 零值过滤 + 海拔 + EPO） | 已发布 (`v1.2.13`) | 实机窗边 14 秒定位成功，修复快应用 `system.geolocation` 静止/无 GST 时丢帧与海拔锁死 |
| 防变砖保护 | 两级安全模式 + 错峰启动 | 已发布 (`v1.2.0+`) | +30s 错峰启动、单组件 `.loading` 自愈、90 秒内连续 2 次异常重启自动熔断至纯净原厂状态 |
| Canopus 生态 | Supervisor + Native Manager + 模块商店 | 已发布 | 完整移植 Canopus 至 `o65m`，支持表端 `com.canopus.store` 一键校验安装与 Cloudflare Pages 主源分发 |
| 影音与导出 | `video_player v2.1.8` + `iptv_quickapp` | 已发布 | Hantro x170 硬解 + VG-Lite 渲染 + File IPC 嵌入式硬解播放服务（`v2.1.7` 放开本地与网络流 `options` 并新增 `outputWidth`/`outputHeight`/`extBufNum`，通过硬件下采样零固件 Patch 解锁 B 站 360P `640×360`） |
| 影音与导出 | `rec_export v1.3.0` + Termux 明文 HTTP 影音中转站 | 已完成 (`v1.3.0`) | `100 KB/s` 稳态限速 + `500 ms` 批次冷却防 `bt-net` IOB 溢出，跳过 `Expect: 100-continue`，新增手表端直改电脑 IP 子页、大文件断点续传（`curl -C` + `.part` + 已传秒过）、「仅导出失败的录音」持久化重试（`PUSH_FAILED`/`LIST_FAILED`）、`/videos/`（Range 206）明文视频托管与 `/proxy` TLS 卸载代理 |
| 性能与体验 | `cpu_freq v2.0.0`（独立原生调频）+ `scrollbar` | 已发布 | 亮屏持续/动态 `200/250/500 MHz` 全部迁入 Canopus 原生模块（直接调用 `cpufreq_qos`，固件不再内置 `ui_boost.wasm`）、原生 LVGL 滚动条解锁 |
| 健康监测 | `hrv_daemon.wasm` + `com.hrv.o65m` + 趋势看板 | 已发布 | 独立沙箱 HRV 后台引擎（息屏 `screen_status0` `poll()` 零唤醒 + 默认单路 PPG / 睡眠 `30m` · 清醒 `60m` 整点搭便车对齐）+ 零后台薄 UI 快应用 + Docker 一键趋势看板 |
| 深度续航治理 | AP 深睡解锁 + 原厂日志/轮询裁剪 + 上游 Canopus (`v2.1.2 ~ v2.1.3`) | 已发布 (`v2.1.3`) | 上游 Canopus Supervisor + `canopus_i18n.bin` 接入并改用事件驱动低功耗定时器（解除原 10 ms 定时器触发 XRing AP `10.1 ms` 深睡门槛锁死）；全线固件关闭 `offline_log`（消除 `fsync` 写盘与 5 MB `gzip`）、静音 `dvfs_cpufreq_notifier` 调频日志、全线 `OFONO_RIL_TRACE=0`，移除固件级快应用后台保活/8 ms 触控轮询/后台心率广播 |
| 待机续航 | `debug_agent.wasm` + `com.dbg.o65m v1.1.0` 按需唤醒 & `hrv_daemon` 低功耗 | 已完成 | 修复调试桥常驻 5s 重连导致夜间/摘表 `m1_pm_bt` 占锁与 `1.8%–4.9%/h` 异常掉电：改为开机默认待命休眠（息屏 `poll(-1)` 零唤醒）、快应用一键唤醒/休眠 + 可选开机自连 + `5s→60s` 退避与 5 分钟自动休眠兜底，并拉长 `hrv_daemon` 息屏轮询周期 |
| 安装器架构 | Canopus 安装器通用 `[resources]` 流式落盘 | 已合入 `feat/o65m` | 8 KB 分块流式拷贝与回读校验，移除慢速联网 `ReFetch` |
| 协作与文档 | 双端文档站 + Coding Agent 全仓上下文指南 | 已完成 | 提供 `/user/`、`/dev/`、`/agent/`、`/roadmap/` 与免登录反馈墙，方便外部开发者直接用 Coding Agent 上手 |
| 增量分发 | 同档代码与资源差分 | 已完成 | 按分区跳过未变化内容，QuickApp 压缩择小，按代码和资源的共同来源版本发布，完整增量达到 25 MiB 时仅提供全量包 |
| OTA 一致性 | `/quickapp/.rom_rev` 首启热覆盖自动清理 | 已完成 | 开机通过 NSH `cmp` 检测新固件，首启自动清理旧 `/data` 热覆盖与图标缓存，避免旧版遮蔽 OTA 更新，同时保留同版本开发热调试 |
| 固件变体与资产收口 | 2 变体 HyperOS 4 杂交架构 + OS 4 `breath.res` 合并收口 | 已完成 | 退役纯 OS 3 与独立 `os4_lab`，收口为 `os4`（公开主力版，标配 829 枚零解压热图标 + 255 KB 字体缓存）与 `os4_private`（极客满血版，吸收全部原 Lab 高阶优化）；通过 EGMI 去重与无损裁剪将 `breath.res` 从 `19.25 MiB` 压至 `2.97 MiB` 内置入包，告别 `ext_res` 联网拉取 |
| 核心引擎与快应用 SDK | `o65m_core v1.4.10` + `o65m_core_sdk.js` + 三款自研快应用分层适配 | 已完成 | `o65m_core v1.4.10` 修复超级岛毛玻璃圆角裁切（反馈 #8，非固件更新，商店直接升级）；`scripts/port_q65_assets.py` 新增天气背景抖动量化与云层柔化（反馈 #7，随下版固件重打包生效）；`v1.4.9` 新增系统发布标签/变体只读追踪（配合 `o65m-pack` / `release_ota.py` 写入 `/quickapp/.fw_version`）；`v1.4.8` 修复静音状态轮询的 4 字节栈对齐隐患；`v1.4.7` 已全面闭环社区反馈 #1（超级岛实时毛玻璃背景、下滑展开/上滑收起与关闭手势、静音/音量/亮度状态弹岛、双击媒体岛直达音乐 App 与快应用 `op: "media"` 音乐进度条适配，非固件更新，商店直接升级即可）；同步修复 `port_q65_assets.py` 音乐图标偏大问题（反馈 #5，随下版固件生效） |
| CI/CD 基础设施 | GitHub Actions 原生 Node 24 迁移与商店门禁 | 已完成 | 全仓工作流动作全面升级至原生 Node 24 主版本（`checkout@v5` / `setup-python@v6` / `setup-node@v6` / `cache@v5` / `upload-artifact@v6` / `download-artifact@v7` / `wrangler-action@v4` / Docker Actions v4/v6/v7），新增商店清单与模块资源完整性单测 |

## 二、进行中 / 待真机实测（In Progress）

| 优先级 | 项目 / 任务 | 当前进度 | 下一步计划 |
| :---: | :--- | :--- | :--- |
| **P0** | 全线固件默认内置 HRV（停止非 HRV 打包）+ 商店统一收口为 `o65m_core v1.0.0` | 已完成：`o65m-pack` 与 CI 正式停止打包非 HRV 变体；商店下架旧版独立 `frosted_glass` / `motion_vg`，统一提供四合一 `o65m_core v1.0.0`（安装时自动卸载旧模块 + 运行时退让保护） | 真机复测 `o65m_core` 一键替换升级与续航，推进 `sleep_h4` 接入底层 HRV 数据 |
| **P0** | 多模块组合重启触发安全模式排查 | 定位中 | 复现并隔离多模块并存时的启动/内存竞争，确保全套模块同时启用稳定不回退 |
| **P1** | HyperOS 4 实时 Q12 液态玻璃引擎（`frosted_glass v1.1.0` + `o65m_frosted_glass.h`） | 已默认启用精确白名单系统浮层拦截（`gaussian_blur_1/2.bin`）与零拷贝预览标记 | 真机复测系统级模糊浮层效果与小部件滑动稳定性 |
| **P1** | 快应用托管通知与灵动胶囊桥（`notify_bridge v0.1.0` + `notify_client.js`） | 初版代码与开发者协议已合入（含 `quickapp_launch_app` `0x60A49E85` 路由唤醒与 `motion_vg v0.5.0` `show_pill_ex`） | 真机验证定时提醒、实时倒计时胶囊与点击唤醒快应用路由 |
| **P1** | VelaMotion 硬件矢量 + 弹簧物理动效引擎（`motion_vg v0.5.0` + `svg2vmot.py`） | 真机 60 FPS，已接入 H4 共享动效与 uORB 系统事件灵动药丸（充电/高心率） | 已合入 `o65m_core v1.4.5`（`version_code = 14`，非固件更新、无需重刷固件）：在 v1.4.4（媒体岛切歌刷新、超级岛弹簧收尾抖动修复、三连击截屏）基础上移除媒体超级岛歌名前手表字体缺失的 `♪`/`‖` 符号，消除标题开头缺字方块 `□` |
| **P1** | HyperOS 4 睡眠 + HRV 一体化原生应用（`sleep_h4 v2.0.1`） | 已完成阶段一：睡眠分期/效率 + 夜间 HRV 窗口切片 + 60s 手动测 HRV + 本地 Docker 局域网导出 | 真机验证后推进阶段二：探索原厂同步 V6 协议拼接，逐步退役独立 `hrv_quickapp` |
| **P1** | 全量原厂 App HyperOS 4 纯资源替换（`q65` → `o65m`）+ 资源 `DDELTA50` 增量热更 | 已完成：血氧 `432×200` / 压力 `280×280` / 心率 `368×240` 升级为原生尺寸无损 LZ4→RLE（彻底消除缩放窄条与色带摩尔纹）；`vela_app.bin` 易变 `.res` 固定尾置，打通 `< 25 MiB` 的 `vPrev → vCurr` 代码+资源混合 `code_slim` 热更 | 首次刷入全量包落地新尾置布局后，后续小版本迭代实测 `code_slim` 一键连带更新资源 |

## 三、后续规划（Planned / Backlog）

- **HyperOS 4 原生健康套件 Stage 2（桌面原厂入口接管）**：在 `sleep_h4` 真机稳定后，评估通过 Canopus 接管 `com.xiaomi.miwear.sleep` 桌面入口（压力/呼吸已由固件内置 OS 4 原生资源直接替代，对应独立模块与 `ext_res` 已下架清理），彻底消除双图标且不改动 `vela_ap.bin` 代码段。
- **HRV 数据开放导出与生态对接（已完成基础导出引擎）**：已落地零依赖 `scripts/hrv_open_export.py` 与看板 `/api/export` 一键导出，支持标准 CSV / JSON、Intervals.icu Wellness CSV、Apple Health XML 与 Android Health Connect JSON（含离线直转手表 `hrv_history.jsonl`）；后续继续推进 CanopusConnect 手机端直连同步。
- **`o65m` 原生表盘 `MASS` 大资源离线通道**：探索利用原生表盘 `MASS` 高速通道下发大体积资源包，由常驻 Supervisor / Manager 在本地搬运至 `/data/canopus/m.<id>/`。
- **社区反馈闭环（反馈 #1 / #5 已完成，#6 已给出硬件可行性结论）**：
  - **反馈 #1 & #5（全部 7 项已完成）**：`o65m_core v1.4.7` 落地超级岛实时毛玻璃背景、下滑展开 / 上滑收起及关闭手势、静音 / 音量 / 亮度状态弹岛、双击媒体岛直达系统音乐 App（`0x00150000`）及快应用 `op: "media"` 音乐进度条协议（`o65m_core_sdk.js` `updateMediaIsland()` / `clearMediaIsland()`，非固件更新，商店直接升级即可）；`scripts/port_q65_assets.py` 修复 `media.res` 播放 / 切歌 / 音量图标按原版字形框等比缩放（随下一版固件生效）。
  - **反馈 #6（移植 S5E 支付宝「碰一下」贴板 — `wontfix`）**：经逆向核验 `vela_ap.bin`，`o65m` 原厂支付宝静态编译在固件内，且 NFC 栈仅实现 POS 刷卡端卡模拟（CE/eSE）模式，缺少「碰一下」无源贴板所需的主动 NFC NDEF 读卡器（PCD）链路；S5E 原生支付宝亦跨 SoC / ABI / NFC-HAL / TEE 安全芯片边界，无法移植。
- **持续收集反馈**：通过本站 [反馈与许愿池](/feedback/) 持续收集普通用户的 Bug 报告与高票功能建议，按优先级排入迭代。
