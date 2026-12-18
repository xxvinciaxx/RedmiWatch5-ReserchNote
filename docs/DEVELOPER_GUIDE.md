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

| 补丁项 | 目标镜像与地址 | 核心改动 |
| :--- | :--- | :--- |
| 应用/表盘数量与空间门槛 | `vela_ap.bin` (`watchface/data.c` 等) | 数量上限 `20 → 256`；空间保留 `350 MiB (0x15e00000) → 32 MiB` |
| Canopus 代码执行放行 | `vela_ap.bin` (`xr_mpu_init @ 0x60f5e2d4`) | 清除 MPU Region 1 `XN + PXN`，允许 `insmod` 动态装载 `ET_REL` 模块 |
| WAMR 多实例防冲突 | `vela_ap.bin` (`0x607e2750` / `0x607d1898`) | `wasm_runtime_destroy` 打桩 `bx lr` + 幂等初始化跳板，保护 `/etc/ofonod.aot` 与 eSIM |
| 快应用 GPS 零值过滤修复 | `vela_ap.bin` (`sensor_gps_topic_cb @ 0x60D699A0`) | NOP 4 处 `< FLT_MIN` 分支（12 B），保留经纬度零值与 6 项 `NaN/Inf` 检查 |
| 海拔刷新 & EPO 修复 | `vela_ap.bin` (`0x60D69AE0`) / `vela_sensor.bin` | 解除静态海拔缓存锁死；修复 `gnss_epo_6h_aiding` 重复打开与 FD 泄漏 |
| `/quickapp` ROMFS 精简 | `vela_quickapp.bin` | 清理 17 个冗余轻应用与 3 个重复包（省约 `6.49 MB`），禁用 `onetrack` 遥测 |

### 2. WAMR 原生守护进程与调试桥

利用固件内置 `iwasm` 导出的 691 个原生 C / POSIX / Socket / `posix_spawn` / `insmod` 符号（源码位于 [`debug_bridge/`](../debug_bridge/)）：

- `hrv_daemon.wasm`：独立沙箱 HRV 后台引擎（双通道 PPG 相干融合 + 腕温/睡眠分期 + 运动退避 + 静态 BSS + 有界 `usleep` 轮询，严禁 `poll()` 阻塞 latched uORB）。
- `ui_boost.wasm`（v2.4）：基于 `/dev/uorb/screen_status0` 的息屏零唤醒动态调频守护（通过 `xr_dvfs_qos` 投票，避免直接写 `/proc/dvfs/clk_ap_main` 引发 eSIM 欠压）。
- `canopus_store_bridge.wasm`：监听快应用暂存目录并经 `/dev/canopus` CPC2 协议完成原生安装激活。
- `debug_agent.wasm` + [`debug_bridge/debug_server.py`](../debug_bridge/debug_server.py) + [`debug_quickapp/`](../debug_quickapp/)：经 `bt-net` 主动出站的反向 TCP `ap>` root 终端（开机钩子执行 `/data/quickapp/files/com.dbg.o65m/boot.sh`）。

## 三、Canopus `o65m` 原生模块开发

上游移植分支维护在 [xxvinciaxx/Canopus (`feat/o65m`)](https://github.com/xxvinciaxx/Canopus/tree/feat/o65m)，完整 API 与约束详见 [CANOPUS_O65M_MODULE_DEV_GUIDE.md](CANOPUS_O65M_MODULE_DEV_GUIDE.md)。

### 1. 关键 ABI 与构建约束

- **工具链与入口**：Cortex-M55 / Thumb-2 / `-mfloat-abi=hard` / `-ffreestanding`，`ET_REL` 通过 `scripts/canopus_supervisor_sections.ld` 与 `patch_et_rel_entry` 将 `e_entry` 指向 `module_initialize | 1`。
- **UI 与启动器**：
  - `s_ui_entry.label` 不得超过 `CANOPUS_UI_ENTRY_LABEL_MAX = 24` 字节（超长返回 `-20`）。
  - 通过 `ctx->launcher->register_app`（`pages = NULL, page_count = 0`）可直接将 Managed UI 模块注册到手表桌面启动器。
  - 原生资源文件统一采用 LVGL v9 `magic=0x19, cf=0x0a`（I8 调色板）或 `cf=0x10`（ARGB8888），通过 `Canopus.toml` 的 `[resources] files` 随 `.canopus` 打包至 `/data/canopus/m.<id>/`。
- **离线资源落盘机制（已移除 `ReFetch`）**：
  - `Canopus` 已移除慢速联网下载的 `ReFetch`，改由 `.canopus` `[resources]`（`STAGE_RES_*` 蓝牙 L2 直推）及支持 Lua 表盘机型的 `canopus package --installer` 8 KB 分块流式落盘承接。
- **HyperOS 4 风格原生前端参考模块**（位于 `Canopus/modules/`）：
  - `sleep-h4-o65m`（`sleep_h4`，13.9 KB 常驻）：直接解析原厂 `/data/fitness/view/sleep/view_sleep_v1` 与 `<YYYYMMDD>_stage_for_ui` 二进制记录。
  - `pressure-h4-o65m`（`pressure_h4`，9.1 KB 常驻）：直接解析 `/data/fitness/view/stress/pr_today_{detail,distribute}_v1.algo`。
  - `breath-h4-o65m`（`breath_h4`）：基于 `ctx->time->timer_create`（200 ms）+ `ctx->haptics->vibrate_preset` 实现独立呼吸引导，22 KB 资源全外置 `/data`，不修改原厂 `com.xiaomi.miwear.breath` 代码段。
- **`bt-net` 明文 HTTP 高速传输与 TLS 卸载（`rec_export v1.2.1` + `rec_server.py`）**：
  - `rec_export v1.2.1`（`canopus/modules/rec-export-o65m/`）通过 `task_create`（`0x605c8811`）+ `waitpid`（`0x605c569d`）+ `curl_main`（`0x60769255`）以 `prio = 60` 后台拉起明文 HTTP `curl -T` 上传：移除旧版 `--limit-rate 120k` 人工限速（只读 Flash I/O 不持有 LittleFS 写锁），改传 `-H "Expect:"` 跳过 `Expect: 100-continue` RTT 停顿（所有 `argv_curl` 字符串字面量严格保留在 `SHF_STRINGS` `.rodata.str1.1` 以通过 Canopus `elf-verifier`），并将 `CURL_POLL_MS` 从 `1000 ms` 缩短至 `200 ms`。
  - 宿主机/Termux 零依赖中转 [`rec_export_server/rec_server.py`](../rec_export_server/rec_server.py) 除 `/upload/<name>` 与 `/files/<name>` 外，新增 `/videos/<name>`（`GET`/`HEAD` + `Accept-Ranges: bytes` / `206 Partial Content`）、`/videos.json` 与 `/proxy?url=<http_or_https_url>` TLS 卸载流式转发（默认仅允许 `127.0.0.1`/`::1` 回环访问以适配 Termux `bt-net`，局域网需显式传 `--allow-lan-proxy`）。

### 2. 本地编译、测试与调试命令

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

### 3. NuttX 真机调试禁忌

- `ls` 仅支持 `ls -l`（不支持 `ls -la`）。
- 严禁通过 `debug_agent` 执行 `uorb_listener -l`。
- NSH `mw` 会先读后写，**严禁**对 Cortex-M55 Write-Only 缓存寄存器（`0xe000ef70` / `0xe000ef50`）调用 `mw`（会直接触发 BusFault）。

## 四、CI/CD 与 Cloudflare Pages 文档站同步规范

本项目通过 GitHub Actions 实现**固件 + 模块商店 + 双端文档站**一体化发布：

1. **发版联动部署（[`.github/workflows/build-release.yml`](../.github/workflows/build-release.yml)）**：
   - 打 `v*` 标签或手动触发发布时，在生成 `pages_dist/`（含 `/manifest.json`、`/modules/*.canopus`、`/external_res/*`）后，自动运行 `python3 scripts/build_docs_site.py --repo-root . --out-dir pages_dist`，把双端文档站（`/`、`/user/`、`/dev/`）与模块商店目录一并原子部署到 **Cloudflare Pages（`canopus-store-o65m.pages.dev`）**，保证国内快速访问且不互相覆盖。
2. **纯文档极速部署（[`.github/workflows/deploy-docs.yml`](../.github/workflows/deploy-docs.yml)）**：
   - 当 `main` 分支修改 `README.md`、`docs/**` 或 `scripts/build_docs_site.py` 时，可自动单独构建并部署至独立文档项目（`vars.CLOUDFLARE_DOCS_PROJECT || 'o65m-docs'`），无需等待整套固件重编。
3. **每次发布的文档同步硬约束**：
   - 任何新模块上架、固件变体增减、补丁地址变更或使用方式调整，**必须同步更新 `docs/USER_GUIDE.md` 与 `docs/DEVELOPER_GUIDE.md`**，并运行 `python3 scripts/build_docs_site.py` 验证站点生成通过后再提交发布。

### Cloudflare D1 反馈与许愿池一次性配置（免费额度）

`/feedback/` 页面与 `_worker.js` 使用 Cloudflare 原生 **D1 SQLite 数据库**（免费额度：500 万次读/天、10 万次写/天、5 GB 存储），配置仅需 3 步：

1. 在 Cloudflare 控制台 **Workers & Pages → D1 SQL Database** 新建数据库 `o65m-feedback`（或运行 `npx wrangler d1 create o65m-feedback`）。
2. 初始化表结构：`npx wrangler d1 execute o65m-feedback --remote --file=deploy/cf-feedback/schema.sql`（`_worker.js` 首次访问也会自动兜底建表）。
3. 进入 Cloudflare Pages 项目（`canopus-store-o65m` 与/或 `o65m-docs`）的 **Settings → Functions → D1 database bindings**，添加变量名 **`FEEDBACK_DB`** 指向 `o65m-feedback`；如需管理员回复/改状态，再在 **Environment variables** 中添加一个自定义密码变量 **`ADMIN_TOKEN`**。

管理员更新反馈状态或官方回复示例：

```bash
curl -X PATCH https://canopus-store-o65m.pages.dev/api/feedback/1 \
  -H "Authorization: Bearer <你的ADMIN_TOKEN>" \
  -H "Content-Type: application/json" \
  -d '{"status":"in_progress","admin_reply":"已复现，计划在下个版本修复"}'
```

## 五、仓库目录与逆向分析索引

- [`tools/o65m-pack/`](../tools/o65m-pack/)：Rust 并行固件修补与 ROMFS 打包引擎
- [`canopus/`](../canopus/)：实机验证版 Supervisor、在役原生模块与 Rust 模板
- [`canopus_store/`](../canopus_store/) / [`hrv_quickapp/`](../hrv_quickapp/) / [`debug_quickapp/`](../debug_quickapp/) / [`iptv_quickapp/`](../iptv_quickapp/)：表端快应用源码与单测
- [`debug_bridge/`](../debug_bridge/)：WAMR 原生守护进程、宿主机调试控制台与 `boot.sh.example`
- [`scripts/`](../scripts/)：Python 补丁参考实现、表盘生成、商店清单与文档站生成器（`build_docs_site.py`）
- [`docs/CANOPUS_O65M_MODULE_DEV_GUIDE.md`](CANOPUS_O65M_MODULE_DEV_GUIDE.md) & [`AGENTS.md`](../AGENTS.md)：模块开发规范与工程约束
- 逆向分析与排障档案（[`analysis/`](../analysis/)）：
  - [CANOPUS-O65M-BRINGUP.md](../analysis/CANOPUS-O65M-BRINGUP.md)
  - [VIDEO-PLAYER-O65M.md](../analysis/VIDEO-PLAYER-O65M.md)
  - [QUICKAPP-ROMFS-DEBLOAT.md](../analysis/QUICKAPP-ROMFS-DEBLOAT.md)
  - [NATIVE-DEBUG-AND-WAMR.md](../analysis/NATIVE-DEBUG-AND-WAMR.md)
  - [RECOVERY-AND-BOOT-ARCHITECTURE.md](../analysis/RECOVERY-AND-BOOT-ARCHITECTURE.md)
  - [HYPEROS4-GRASSLTE-MCU-PORTABILITY.md](../analysis/HYPEROS4-GRASSLTE-MCU-PORTABILITY.md)
  - [CURRENT-FIRMWARE-SENSOR-ACCESS.md](../analysis/CURRENT-FIRMWARE-SENSOR-ACCESS.md) / [HEALTH-SENSOR-INTERFACES.md](../analysis/HEALTH-SENSOR-INTERFACES.md)
  - [QUICKAPP-BRIDGE.md](../analysis/QUICKAPP-BRIDGE.md) / [AP-PATCH-ACCEPTANCE-RECOVERY.md](../analysis/AP-PATCH-ACCEPTANCE-RECOVERY.md) / [LOADING-OPTIONS.md](../analysis/LOADING-OPTIONS.md)
