# REDMI Watch 5 eSIM (`o65m`) 开发计划与进度

> 本页同步记录固件补丁、Canopus 原生生态与健康/影音套件的当前开发状态。如果你有功能想法或遇到 Bug，欢迎直接去 [反馈与许愿池](/feedback/) 提交（无需 GitHub 账号）。实机回归测试请参考 `docs/TESTER_GUIDE_O65M.md`。

## 一、已完成（代码 / CI / 工具链全部收尾）

| 领域 | 项目 / 模块 | 当前状态 | 核心成果 |
| :--- | :--- | :---: | :--- |
| 固件基础补丁 | `o65m-pack` Rust 打包引擎 + Python 补丁 | 已发布 | 应用/表盘上限 `20 → 256`、空间保留 `350 MB → 32 MB`、精简 17 个冗余轻应用（省约 6.49 MB）、禁用 `onetrack` |
| 通信与稳定性 | WAMR 多实例 eSIM 修复 | 已发布 | 修复二次启动 `iwasm` 破坏 `/etc/ofonod.aot` 导致的 eSIM/通话/飞行模式异常 |
| 定位与导航 | GNSS 全套修复（GPS 零值过滤 + 海拔 + EPO） | 已发布 | 实机窗边 14 秒定位成功，修复快应用 `system.geolocation` 静止/无 GST 时丢帧与海拔锁死 |
| 防变砖与崩溃隔离 | 两级安全模式 + 单模块崩溃面包屑隔离 (`-28`) | 已完成 | +30s 错峰启动、`/data/canopus/load.<id>.dirty` 单模块崩溃隔离（`CANOPUS_SUP_ERR_LOAD_CRASH = -28`），453 项宿主 Supervisor 单测通过，Store 支持可视化隔离提示与恢复；MPU 深睡重载审计完成（`analysis/O65M-MPU-DEEPSLEEP-AUDIT.md`） |
| Canopus 生态与商店 | Supervisor + Native Manager + Store (`disable`/`remove`/`mass_install`) | 已完成 | 目标配置升级 `cortex-m55` / `armv8.1-m.main`，193 项符号 100% 通过 Draft7 Schema 校验（含 9 项实机回填与 `CANOPUS_SUP_VIBRATOR_CANCEL = 0x60F1D11D`），L2 15s 深度休眠门控，Store 新增禁用/卸载/`uninstall_app.db` 保护与 USTAR `mass_install` 离线大包消费 |
| 影音与导出 | `video_player` + `rec_export v1.3.0` + `iptv_quickapp` | 已发布 | Hantro x170 硬解 + VG-Lite 渲染 + File IPC 嵌入式硬解；`100 KB/s` 稳态限速 + 断点续传 + `/videos/` Range 206 与 `/proxy` TLS 卸载代理 |
| 性能与体验 | `cpu_freq v2.0.0` + `scrollbar` + `ui_boost.wasm` | 已完成 | 亮屏持续/动态调频迁入原生模块；`ui_boost.wasm` 接入 CI 构建并新增宿主 C 单测；优化 `ui_boost`/`scrollbar`/`o65m_core`/`video_player` 轮询开销 |
| 健康监测套件 | `sleep_h4 v2.1.0` + `pressure_h4 v1.1.0` + `breath_h4 v1.1.0` + HRV 开放导出与看板 | 已完成 | `sleep_h4 v2.1.0` 支持 7 天睡眠趋势与 V6 JSONL 快照导出；`scripts/hrv_open_export.py` 与 `scripts/hrv_dashboard.py`（及 `hrv_export_server.py`）完整解析并可视化 `sleepSnapshots`（7 天时长趋势、睡眠分期、效率、睡眠动物徽章、夜间 HRV）；同步移植 `pressure_h4 v1.1.0` 与 `breath_h4 v1.1.0` |
| 资产与动效工具链 | `port_q65_assets.py` + `port_hyperos4_assets.py` + `svg2vmot.py` | 已完成 | 纯 Python LZ4→RLE 表盘转码与 `q65` RPK 移植；`grasslte` 可选 `os40anim`/音效/科学计算器 RPK 开关；`svg2vmot.py` 支持三次贝塞尔缓动、变换时间轴与 `--inspect` 二进制校验 |
| 离线传输与调试 | `pack_mass_module.py` + `push_mass_module.py` + `rfcomm_console.py` | 已完成 | 零依赖 USTAR `.mass` 打包与一键推送/触发 `mass_install`/轮询 `store_status.json`（含 `-28` 隔离诊断）CLI；标准库 RFCOMM SPP (`UUID 0x1101`, `SCN 5`) 交互控制台 |
| CI/CD 与质量门禁 | 全量 Node 24 工作流 + `preflight_o65m.py` + 模块 100% 一致性 | 已完成 | `Canopus` CI 接入 `test-supervisor` 与 `validate_o65m_target.py`；`o65m-hyperos4-hybrid` CI 接入全部 21+ Python 单测套件与 3 项 C 宿主单测；新增单命令发布前体检工具 `scripts/preflight_o65m.py`；`Canopus/modules/` 与 `canopus/modules/` 14 个模块 100% 字节一致 |

## 二、仅剩实机硬件验证项（Hardware-Only Verification）

以下事项在软件代码、单测与 CI 层面均已全部闭环，仅需持有 **REDMI Watch 5 eSIM (`o65m`, FW `3.110.078`)** 实机的社区测试者按 `docs/TESTER_GUIDE_O65M.md` 完成真机验收：

1. **多模块并发启动与 `-28` 崩溃隔离实测**：同时启用 `o65m_core` + `sleep_h4` + `pressure_h4` + `breath_h4` + `cpu_freq` + `scrollbar`，模拟异常模块验证 `/data/canopus/load.<id>.dirty` 隔离与 Store 恢复流程。
2. **深度休眠后 MPU 持久化与 L2 15s 门控功耗**：验证锁屏深睡唤醒后 `RLAR.PXN=0` 持久化、模块执行不触发 MemManage，以及夜间待机功耗曲线。
3. **`mass_install` 与 RFCOMM SPP 实机链路**：使用 `scripts/push_mass_module.py` + `scripts/rfcomm_console.py` 验证真机 `/data/mass/` 落盘、USTAR 解包安装与重启生效。
4. **`sleep_h4 v2.1.0` V6 JSONL 实机导出**：佩戴过夜采集 7 天趋势与夜间 HRV，确认导出的 V6 JSONL 在 `hrv_open_export.py` 与 `hrv_dashboard.py` 中端到端展示无误。
5. **原厂资源增量热更与表盘转码验收**：首次刷入尾置布局全量包后实测 `code_slim` 增量更新，并检查 `port_q65_assets.py` LZ4→RLE 表盘与天气/媒体图标在表盘上的实机显示效果。
6. **`notify_bridge` 胶囊与 `o65m_core` 超级岛实测**：验证定时提醒、倒计时胶囊、点击跳转快应用路由与超级岛手势交互。

## 三、已明确 `wontfix` 项

- **反馈 #6（移植 S5E 支付宝「碰一下」贴板）**：经逆向核验 `vela_ap.bin`，`o65m` 原厂支付宝静态编译在固件内，且 NFC 栈仅实现 POS 刷卡端卡模拟（CE/eSE）模式，缺少无源贴板所需的主动 NFC NDEF 读卡器（PCD）链路；S5E 原生支付宝亦跨 SoC / ABI / NFC-HAL / TEE 安全芯片边界，无法移植。
