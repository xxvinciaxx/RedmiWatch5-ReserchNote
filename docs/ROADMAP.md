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
| 影音与导出 | `video_player v2.1.7` + `iptv_quickapp` | 已发布 | Hantro x170 硬解 + VG-Lite 渲染 + File IPC 嵌入式硬解播放服务（`v2.1.7` 放开本地与网络流 `options` 并新增 `outputWidth`/`outputHeight`/`extBufNum`，通过硬件下采样零固件 Patch 解锁 B 站 360P `640×360`） |
| 影音与导出 | `rec_export v1.3.0` + Termux 明文 HTTP 影音中转站 | 已完成 (`v1.3.0`) | `100 KB/s` 稳态限速 + `500 ms` 批次冷却防 `bt-net` IOB 溢出，跳过 `Expect: 100-continue`，新增手表端直改电脑 IP 子页、大文件断点续传（`curl -C` + `.part` + 已传秒过）、「仅导出失败的录音」持久化重试（`PUSH_FAILED`/`LIST_FAILED`）、`/videos/`（Range 206）明文视频托管与 `/proxy` TLS 卸载代理 |
| 性能与体验 | `cpu_freq v1.3.1` + `ui_boost v2.4` + `scrollbar` | 已发布 | eSIM 安全 `500 MHz` 动态升频（息屏零唤醒）、原生 LVGL 滚动条解锁 |
| 健康监测 | `hrv_daemon.wasm` + `com.hrv.o65m` + 趋势看板 | 已发布 | 独立沙箱 HRV 后台引擎（息屏自适应 `5s/15s` 低功耗轮询）+ 零后台薄 UI 快应用 + Docker 一键趋势看板 |
| 待机续航 | `debug_agent.wasm` + `com.dbg.o65m v1.1.0` 按需唤醒 & `hrv_daemon` 低功耗 | 已完成 | 修复调试桥常驻 5s 重连导致夜间/摘表 `m1_pm_bt` 占锁与 `1.8%–4.9%/h` 异常掉电：改为开机默认待命休眠（息屏 `poll(-1)` 零唤醒）、快应用一键唤醒/休眠 + 可选开机自连 + `5s→60s` 退避与 5 分钟自动休眠兜底，并拉长 `hrv_daemon` 息屏轮询周期 |
| 安装器架构 | Canopus 安装器通用 `[resources]` 流式落盘 | 已合入 `feat/o65m` | 8 KB 分块流式拷贝与回读校验，移除慢速联网 `ReFetch` |
| 协作与文档 | 双端文档站 + Coding Agent 全仓上下文指南 | 已完成 | 提供 `/user/`、`/dev/`、`/agent/`、`/roadmap/` 与免登录反馈墙，方便外部开发者直接用 Coding Agent 上手 |
| 增量分发 | `slim` / `ddelta` 增量 OTA 镜像与 25 MiB 门禁 | 已完成 | 常规 `*_slim.zip` 与 `*_ddelta.zip` 随站托管（`/ota/manifest.json`），构建期自动校验单文件 `< 25 MiB` |
| OTA 一致性 | `/quickapp/.rom_rev` 首启热覆盖自动清理 | 已完成 | 开机通过 NSH `cmp` 检测新固件，首启自动清理旧 `/data` 热覆盖与图标缓存，避免旧版遮蔽 OTA 更新，同时保留同版本开发热调试 |
| 固件变体与资产收口 | 3 变体 HyperOS 4 杂交统一命名 + `o65m_dev_runtime.zip` | 已完成 | 退役全部纯 OS 3 固件及冗余 `*_slim` / `*_ddelta`，统一收口为 `os4` / `os4_private` / `os4_lab`（全量 + `*_code_slim.zip` 共 6 包，全线内置 HRV + GNSS 修复 + Canopus + 全量 `q65` 46 个原生 `.res` 资源替换）；8 个底层运行时文件合并为 `o65m_dev_runtime.zip`；下架 `vglite_demo` |
| CI/CD 基础设施 | GitHub Actions 原生 Node 24 迁移与商店门禁 | 已完成 | 全仓工作流动作全面升级至原生 Node 24 主版本（`checkout@v5` / `setup-python@v6` / `setup-node@v6` / `cache@v5` / `upload-artifact@v6` / `download-artifact@v7` / `wrangler-action@v4` / Docker Actions v4/v6/v7），新增商店清单与模块资源完整性单测 |

## 二、进行中 / 待真机实测（In Progress）

| 优先级 | 项目 / 任务 | 当前进度 | 下一步计划 |
| :---: | :--- | :--- | :--- |
| **P0** | 全线固件默认内置 HRV（停止非 HRV 打包）+ 商店统一收口为 `o65m_core v1.0.0` | 已完成：`o65m-pack` 与 CI 正式停止打包非 HRV 变体；商店下架旧版独立 `frosted_glass` / `motion_vg`，统一提供四合一 `o65m_core v1.0.0`（安装时自动卸载旧模块 + 运行时退让保护） | 真机复测 `o65m_core` 一键替换升级与续航，推进 `sleep_h4` 接入底层 HRV 数据 |
| **P0** | 多模块组合重启触发安全模式排查 | 定位中 | 复现并隔离多模块并存时的启动/内存竞争，确保全套模块同时启用稳定不回退 |
| **P1** | HyperOS 4 实时 Q12 液态玻璃引擎（`frosted_glass v1.1.0` + `o65m_frosted_glass.h`） | 已默认启用精确白名单系统浮层拦截（`gaussian_blur_1/2.bin`）与零拷贝预览标记 | 真机复测系统级模糊浮层效果与小部件滑动稳定性 |
| **P1** | 快应用托管通知与灵动胶囊桥（`notify_bridge v0.1.0` + `notify_client.js`） | 初版代码与开发者协议已合入（含 `quickapp_launch_app` `0x60A49E85` 路由唤醒与 `motion_vg v0.5.0` `show_pill_ex`） | 真机验证定时提醒、实时倒计时胶囊与点击唤醒快应用路由 |
| **P1** | VelaMotion 硬件矢量 + 弹簧物理动效引擎（`motion_vg v0.5.0` + `svg2vmot.py`） | 真机 60 FPS，已接入 H4 共享动效与 uORB 系统事件灵动药丸（充电/高心率） | 已合入 `o65m_core v1.3.0`：全局 LVGL 弹簧曲线 RAM Hook（`0x61b8da6c`）+ 超级岛 2.0 媒体活态常驻岛（`0x609f9a6d` / `0x609fc239`）+ `list_bg.bin` 系统液态玻璃扩展，待真机终验 |
| **P1** | HyperOS 4 风格原生睡眠（`sleep_h4 v1.2.2`） | 已接入 60 FPS 液态睡眠动效卡与灵动药丸提示 | 真机实测动效卡交互与 `/data/fitness/view/sleep/` 字段排版微调 |
| **P1** | HyperOS 4 风格原生压力（`pressure_h4 v1.2.2`） | 已接入 60 FPS 液态压力动效卡与灵动药丸提示 | 真机实测四档分布弹簧动效与趋势卡片显示 |
| **P1** | HyperOS 4 风格原生呼吸（`breath_h4 v1.2.2`） | 已接入 60 FPS 液态呼吸光环与节律灵动药丸 | 真机实测呼吸光环节奏、可打断暂停与震动引导同步 |
| **P1** | 全量原厂 App HyperOS 4 纯资源替换（`q65` → `o65m`）+ 资源 `DDELTA50` 增量热更 | 已完成：血氧 `432×200` / 压力 `280×280` / 心率 `368×240` 升级为原生尺寸无损 LZ4→RLE（彻底消除缩放窄条与色带摩尔纹）；`vela_app.bin` 易变 `.res` 固定尾置，打通 `< 25 MiB` 的 `vPrev → vCurr` 代码+资源混合 `code_slim` 热更 | 首次刷入全量包落地新尾置布局后，后续小版本迭代实测 `code_slim` 一键连带更新资源 |
| **P2** | `os4_lab` 实验项长期观察 | 仅作者自测 | 验证激进遥测裁剪与 `breath.res` 内置精简动画稳定性，成熟后再决定是否合入常规固件 |

## 三、后续规划（Planned / Backlog）

- **HyperOS 4 原生健康套件 Stage 2（桌面原厂入口接管）**：在 `sleep_h4` / `pressure_h4` / `breath_h4` 真机稳定后，评估通过 Canopus 接管 `com.xiaomi.miwear.{sleep,pressure,breath}` 桌面入口，彻底消除双图标且不改动 `vela_ap.bin` 代码段。
- **HRV 数据开放导出与生态对接（已完成基础导出引擎）**：已落地零依赖 `scripts/hrv_open_export.py` 与看板 `/api/export` 一键导出，支持标准 CSV / JSON、Intervals.icu Wellness CSV、Apple Health XML 与 Android Health Connect JSON（含离线直转手表 `hrv_history.jsonl`）；后续继续推进 CanopusConnect 手机端直连同步。
- **`o65m` 原生表盘 `MASS` 大资源离线通道**：探索利用原生表盘 `MASS` 高速通道下发大体积资源包，由常驻 Supervisor / Manager 在本地搬运至 `/data/canopus/m.<id>/`。
- **社区反馈闭环**：通过本站 [反馈与许愿池](/feedback/) 持续收集普通用户的 Bug 报告与高票功能建议，按优先级排入迭代。
