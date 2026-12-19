# REDMI Watch 5 eSIM (`o65m`) Coding Agent 上下文与协作指南

> 本文档专为使用 **Coding Agent**（Claude Code、Cursor、Codex、Google Antigravity、Gemini CLI、GitHub Copilot 等）参与本仓库开发的贡献者编写，帮助你在 **10 秒内** 为 Agent 建立准确、无幻觉的全仓库上下文。
>
> 如需 Canopus ABI 2 原生 C 模块的逐条机器级约束与代码模板，请配合根目录 [`AGENTS.md`](../AGENTS.md) 一起提供给 Agent。

## 一、10 秒快速投喂（推荐 Prompt 模板）

克隆仓库后，直接将下面这段提示词发给你的 Coding Agent，让它先建立基线认知再动代码：

```text
请先阅读仓库中的 docs/CODING_AGENT_GUIDE.md。如果本次任务涉及 Canopus 原生 C 模块，请同时阅读 AGENTS.md。
严格遵守文档中的 o65m (3.110.078) 硬件约束、NuttX 禁忌、地址核验规则与本地测试门槛；
严禁凭空猜测或从其他小米穿戴机型外推固件函数地址。
阅读完成后，告诉我本次任务需要改动的文件清单与验证计划，再开始修改。
```

### 专项 Prompt：开发直接出现在手表主屏幕的 Canopus 原生应用

如果要让 Coding Agent 直接帮你写一个**带桌面图标、可在手表主屏幕（应用列表）直接打开**的 Canopus 原生应用，把下面这段提示词发给它（替换最后一行需求即可）：

```text
请先阅读 docs/CODING_AGENT_GUIDE.md、AGENTS.md 和 docs/CANOPUS_O65M_MODULE_DEV_GUIDE.md。
目标平台是 REDMI Watch 5 eSIM（o65m，固件 3.110.078，target_id = redmi-watch-5-esim-3.110.078），基于 Canopus ABI 2。

我要开发一个直接出现在手表主屏幕（桌面启动器）的 Canopus 原生应用：
1. 参考 $CANOPUS_ROOT/modules/breath-h4-o65m/（以及 pressure-h4-o65m / sleep-h4-o65m）的结构实现。
2. 默认采用 Managed UI 模式：先在 activate() 中调用 ctx->ui->set_entry(ctx, &s_ui_entry) 注册声明式 UI，再检查 canopus_services_has(ctx, CANOPUS_SVC_LAUNCHER, 1) 与 ctx->launcher->register_app，传入 canopus_app_entry_v1（pages = NULL, page_count = 0）将其注册到手表主屏幕。
3. 图标路径使用 [resources].files 打包 LVGL v9 .bin 资源（解包后路径为 /data/canopus/m.<module_id>/<icon>.bin，总长 <= 95 字节），或先传 NULL 使用默认 Canopus 图标。
4. 严格遵守 AGENTS.md 的全部红线：
   - module.id 仅允许 ^[a-z][a-z0-9_]{0,15}$（<= 16 字符）；
   - label UTF-8 <= 23 字节（含 NUL <= 24 字节）；
   - 所有初始化放 activate()（Supervisor 不调用 prepare()）；on_back() 返回 1 关闭页面；
   - NuttX O_CREAT=0x0004（禁止 0x0008），LV_EVENT_VALUE_CHANGED=29u；
   - 通过 CAN-P1-011 静态校验（检查 .data 定长字符串是否撞进 [0x605C0000, 0x61AB6000)），严禁凭空猜测固件地址。
5. 完成后使用 canopus build 与 canopus package 构建并校验 .canopus 包，并输出实际执行的验证命令与结果。

【我的应用需求】：<在这里写你想做的应用功能、交互页面和图标名称>
```

## 二、核心硬件与运行环境速查（Ground Truth）

| 维度 | 已验证基线 |
| :--- | :--- |
| **目标机型 / 固件** | REDMI Watch 5 eSIM（`miwear.watch.o65m`），固件 `3.110.078` |
| **AP 镜像范围** | `vela_ap.bin` 基址 `0x605C0000`，大小 `0x014F6000`，区间 `[0x605C0000, 0x61AB6000)` |
| **AP SHA-256** | `5854008a0df5e2d2a04e0dc1187403bcbf56c7b0254d6c5d589cbb311457f400` |
| **SoC / CPU** | XRING T1 / ARM Cortex-M55 r1p1（`CPUID=0x411fd221`，ARMv8.1-M，Thumb-2 + `fpv5-d16` hard-float） |
| **图形与多媒体** | 屏幕 `432 × 514`、LVGL v9、Vivante `VG-Lite` 2.5D GPU、Hantro x170 VPU（仅硬解 H.264 + AAC-LC） |
| **操作系统与网络** | NuttX FLAT 构建（全系统共享地址空间）；**无 WLAN**，联网走蓝牙网络共享 `bt-net`（`tun0`）或 eSIM |
| **表盘运行时** | **无 LuaLVGL 表盘运行时**；原生常驻扩展通过 NuttX `insmod` + Canopus Supervisor 装载 |
| **上游 Canopus 分支** | `xxvinciaxx/Canopus`（`feat/o65m` 分支，`target_id = redmi-watch-5-esim-3.110.078`） |

## 三、按任务类型路由上下文（Task → Files）

不要让 Agent 一上来全仓扫文件，按你的开发目标直接投喂对应最小文件集：

| 任务类型 | 必读上下文文件 | 核心代码目录 / 参考样本 |
| :--- | :--- | :--- |
| **开发 / 修改 Canopus 原生 C 模块** | `AGENTS.md`、`docs/CANOPUS_O65M_MODULE_DEV_GUIDE.md` | `canopus/modules/cpu-freq-o65m/`（声明式 UI）、`canopus/modules/rec-export-o65m/`（后台 `curl` + BLE L2）、`canopus/modules/video-player-o65m/`（VPU/Socket/IPC） |
| **开发主屏幕独立 Canopus 原生应用（桌面图标）** | `AGENTS.md`、`docs/CANOPUS_O65M_MODULE_DEV_GUIDE.md`、`$CANOPUS_ROOT/docs/canopus-services-specification.md`（§2.13） | `$CANOPUS_ROOT/modules/breath-h4-o65m/`、`$CANOPUS_ROOT/modules/pressure-h4-o65m/`、`$CANOPUS_ROOT/modules/sleep-h4-o65m/` |
| **修改固件二进制补丁 / OTA 打包器** | `docs/DEVELOPER_GUIDE.md`、`analysis/AP-PATCH-ACCEPTANCE-RECOVERY.md` | `tools/o65m-pack/`（Rust 主力引擎）、`scripts/patch_o65m_3110078.py`（Python 参考实现，需与 Rust 保持字节一致）、`scripts/patch_quickapp_romfs.py`、`scripts/build_incremental_ota.py` |
| **开发表端 Vela 快应用（`.rpk`）** | `canopus/modules/video-player-o65m/README.md`（若需硬解播放） | `canopus_store/`、`hrv_quickapp/`、`debug_quickapp/`、`iptv_quickapp/` |
| **开发 WAMR 原生守护进程（`.wasm`）** | `analysis/NATIVE-DEBUG-AND-WAMR.md` | `debug_bridge/`（利用固件内置 `iwasm` 导出的 691 个原生 C/POSIX/Socket 符号） |
| **修改宿主机 / Termux 配套服务** | `rec_export_server/README.md` | `rec_export_server/rec_server.py`、`rec_export_server/test_rec_server.py` |
| **复用 HyperOS 4 LVGL v9 视觉资源** | `assets/h4_reusable/README.md`、`assets/h4_reusable/MANIFEST.json` | `assets/h4_reusable/`（已按分辨率与格式分类提取） |
| **更新用户/开发者文档与文档站** | `docs/USER_GUIDE.md`、`docs/DEVELOPER_GUIDE.md`、`docs/ROADMAP.md` | `scripts/build_docs_site.py`、`scripts/test_build_docs_site.py` |

## 四、铁律与高频踩坑清单（必告知 Agent）

在开始改代码前，务必确保 Agent 遵守以下高危红线：

1. **绝不猜测固件地址**：所有固件函数地址必须来自 `$CANOPUS_ROOT/targets/redmi-watch-5-esim-3.110.078/symbols/*.json`、`canopus/modules/video-player-o65m/symbols/*.json` 或对 `3.110.078` `vela_ap.bin` 的直接反汇编；Thumb-2 可调用函数地址必须置位 bit 0（奇数），数据指针保持偶对齐。
2. **通过 Canopus `elf-verifier`（`CAN-P1-011`）**：校验器会扫描可执行段以及所有非 `SHF_STRINGS` 的 `.data` / `.rodata` 段是否包含 `[0x605C0000, 0x61AB6000)` 范围内的 4 字节字。传递给函数或 `argv` 的纯字符串字面量应保持在 `SHF_STRINGS`（`.rodata.str1.1`），结构体内的定长 `char[]` 若意外拼出该区间 ASCII 字，需在 `Canopus.toml` 的 `[build].allowed_constants` 中显式注明来源或改为运行时填充。
3. **NuttX 与 LVGL `o65m` 实机差异**：
   - `open()` 标志：`O_RDONLY=0x0001`、`O_WRONLY=0x0002`、`O_CREAT=0x0004`（**严禁写 `0x0008`**，那是 `O_EXCL`）、`O_TRUNC=0x0020`。
   - Supervisor **不会**调用 `descriptor->prepare()`，初始化与配置加载一律放在 `activate()`；`on_back()` 必须返回 `1` 才能让 Manager 关闭页面；`LV_EVENT_VALUE_CHANGED` 为 `29u`；UI 标签长度上限 `CANOPUS_UI_ENTRY_LABEL_MAX = 24` 字节。
   - 所有 LVGL 调用只能在 `miwear` UI 线程执行；单函数栈帧控制在 `< 512 B`，大缓冲区放 `static` / `.bss`。
   - **主屏幕应用注册（`CANOPUS_SVC_LAUNCHER`）**：托管 UI 模式必须先调用 `ctx->ui->set_entry()`，再调用 `ctx->launcher->register_app(ctx, &entry)`（`pages=NULL, page_count=0`）；`label` 限 1–23 字节 UTF-8，`icon` 限 `<= 95` 字节绝对路径（通过 `Canopus.toml` `[resources].files` 打包后落在 `/data/canopus/m.<module_id>/`）或传 `NULL` 使用默认图标。系统共 8 个启动器槽位，注册分 2 个 UI tick 异步完成且不支持同步注销（修改定义会返回 `ERR_BUSY`，需重启生效）。
4. **防卡死与 eSIM 稳定红线**：
   - **DVFS / eSIM**：严禁在 eSIM 可能开启时注册 `max < 500000` 的 `xr_dvfs_qos` 请求，也严禁直接写 `/proc/dvfs/clk_ap_main` 降压降频。
   - **视频管线退出**：调用 `lvx_video_stop` 前，必须先同步执行 `media_graph_send_command("devsink@display", "flush", "eos", NULL, 0)`（`0x60d8f39d`，`res` 必须传 `NULL, 0`），否则会触发 `mediad` 单线程自死锁。
   - **WAMR 多实例**：固件内 `iwasm` 与 `/etc/ofonod.aot` 共享全局 BSS，任何涉及 `iwasm` 的补丁不得破坏 `--fix-wamr-multi-instance`。
   - **NuttX NSH 调试禁忌**：脚本 `if` 嵌套不得超过 2 层（`CONFIG_NSH_NESTDEPTH=3`）；仅用 `ls -l`（无 `ls -la`）；严禁通过调试桥执行 `uorb_listener -l`；严禁对 Write-Only 缓存寄存器（`0xe000ef70` / `0xe000ef50`）执行 `mw`。
5. **静态分发单文件 `< 25 MiB` 体积门禁**：
   - 所有随站点托管的静态产物（包括 `pages_dist/ota/` 下的 `*_slim.zip` / `*_ddelta.zip` 增量 OTA 包与外置资源）单文件必须严格小于 **25 MiB（`26,214,400` 字节）**，由 `scripts/stage_pages_ota.py` 自动校验。
   - 若未来多分区 `slim` 包体积逼近或超过 25 MiB，应按分区拆分为两个顺序刷入的 OTA 包（例如 `part1` 刷 `ap`/`sensor`，`part2` 刷 `quickapp`/`app`），单分区本身超 25 MiB 的 `*-hybrid-*` 包则仅走 GitHub Releases。
6. **文档与受众边界**：
   - 任何功能新增、参数变更或模块发版，必须同步更新 `docs/USER_GUIDE.md`、`docs/DEVELOPER_GUIDE.md` 与 `docs/ROADMAP.md`。
   - `docs/USER_GUIDE.md` 面向普通玩家，**禁止出现十六进制地址、汇编或底层逆向细节**；公开文档中不要写入个人部署凭据或私有运维配置。

## 五、本地验证门槛（提交前必跑）

让 Coding Agent 在宣布完成前，按改动范围执行对应检查：

```bash
# 1. Rust 固件打包引擎（改动 tools/o65m-pack/ 时必跑）
cd tools/o65m-pack && cargo test && cd ../..

# 2. Python 补丁、文档站与中转服务单测
PYTHONPATH=. python3 -m unittest discover -s scripts -p "test_*.py" -v
python3 -m unittest rec_export_server/test_rec_server.py -v

# 3. 表端快应用单元测试（按改动目录执行）
cd canopus_store && npm test && cd ..
cd hrv_quickapp && npm test && cd ..
cd debug_quickapp && npm test && cd ..
cd iptv_quickapp && npm test && cd ..

# 4. Canopus 原生 C 模块构建与打包（需已配置 CANOPUS_ROOT）
"$CANOPUS_ROOT/target/release/canopus" build --manifest canopus/modules/<mod>-o65m/Canopus.toml
"$CANOPUS_ROOT/target/release/canopus" package --manifest canopus/modules/<mod>-o65m/Canopus.toml

# 5. 格式与空白检查
git diff --check
```

## 六、高效提问与拆分建议

- **先给边界再写代码**：告诉 Agent 目标受众（表端 C / 快应用 JS / 宿主机 Python / Rust 打包器）与明确的非目标，避免它顺手重构无关文件。
- **跨仓库改动分步做**：Canopus SDK / 符号表在 `xxvinciaxx/Canopus`（`feat/o65m`），本仓库只放模块、固件补丁、快应用与文档；涉及新增符号时先在 Canopus 侧生成并校验，再同步到本仓库。
- **要求先跑验证再给结论**：在 Prompt 里明确要求 Agent 输出实际运行过的命令与测试结果，不要只靠静态阅读宣称“编译通过”。
