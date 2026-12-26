# REDMI Watch 5 eSIM (`o65m`) Community Tester Verification Guide

> **Scope**: REDMI Watch 5 eSIM (`miwear.watch.o65m`, FW `3.110.078`) **only**. Do not flash on Bluetooth-only or other models.
>
> **Target builds**: `3.110.078_o65m_os4.zip` (public daily driver) and `3.110.078_o65m_os4_private.zip` (debug/power-user build).

---

## 1. Flashing & Boot Verification

1. **Choose the right package**:
   - First-time install from stock `3.110.078`, cross-variant switch, or recovery: use the **full `.zip`**.
   - Same-variant upgrade with verified code + resource baseline: use `*_code_slim.zip`.
2. **Staggered boot & `boot_init`**:
   - Cold-boot the watch. Stock UI appears immediately; Canopus services start staggered (~30–45 s after boot).
   - Verify `/data/app/system/uninstall_app.db` is auto-sanitized by `cpc_boot_init` so the Canopus Store / Manager icons remain visible after reboot.
   - Confirm 2-crash / 90 s safe-mode fuse works: if two abnormal reboots happen within 90 s, the 3rd boot skips third-party modules and lands in stock OS.
3. **MPU persistence across deep sleep**:
   - Leave the watch idle with screen off for >= 5 minutes (no `pmconfig stay normal`).
   - Wake screen and launch a Canopus module (e.g., `sleep_h4` or `o65m_core` Dynamic Pill).
   - Expected: module executes normally without instruction-fault crashes (`xr_mpu_init` reloads Region 1 with `RBAR.XN=0` and `RLAR.PXN=0` on both cold boot and deep-sleep resume; see `analysis/O65M-MPU-DEEPSLEEP-AUDIT.md`).

---

## 2. Canopus Store Verification

1. **Open Canopus Store** (`com.canopus.store.release.*.rpk`) and verify installed modules sync (`probed` status).
2. **`disable` / `remove` self-management**:
   - Tap **Disable** on a removable module (e.g., `breath_h4` or `scrollbar`). Confirm status reports `disabled` (or `disabled_reboot` -> reboot to apply) and module stops loading.
   - Tap **Remove** on a test module. Confirm bridge cleans up module resources under `/data/canopus/m.<id>/` and reports `removed` / `removed_reboot`.
3. **`mass_install` bundle flow**:
   - Package a module with `scripts/pack_mass_module.py` (validates ID/version/filename rules, SHA-256 `manifest.json`, rejects symlinks/`.part`/`.tmp`).
   - Deliver the bundle via MASS channel and trigger `mass_install <bundle_filename>`.
   - Confirm files stage into `/data/canopus/m.<id>/` and leftover `.part`/`.tmp` artifacts are GC'd after 6 h by `core_mass_gc.inc.c`.
4. **`-28` crash-breadcrumb quarantine & recovery**:
   - If a module crashes during activation, `canopus_store_bridge` surfaces `last_rc = -28`.
   - Expected Store UI message: auto-quarantined/disabled warning prompting update or uninstall.
   - Recovery: tap **Remove** or install a fixed version, then reboot the watch to clear the quarantine state.

---

## 3. Core Modules Verification

| Module | Version | Key Checks |
| :--- | :--- | :--- |
| **`pressure_h4`** | `v1.1.0` | Launches cleanly; reads stock stress history & daily distribution; renders all 4 visual tiers (relax / mild / moderate / severe) + no-data fallback. Zero idle drain when closed. |
| **`breath_h4`** | `v1.1.0` | Launches cleanly; supports 4-4, 4-7-8, and 5-5 cadences across 1/2/3/5 min; smooth visual animation; Canopus ABI 2 haptic pacing fires on phase transitions (when enabled). |
| **`sleep_h4`** | `v2.1.0` | Displays stock sleep stages & efficiency, **7-day sleep trend history**, nocturnal HRV window slicing, and 60 s manual HRV trigger. Verify V6 JSONL snapshot is written to `/data/canopus/m.sleep_h4/sleep_hrv_v6_snapshot.jsonl`. |
| **`ui_boost.wasm`** | CI-tested | Host tests verify 24-byte NuttX `pollfd` layout and blocking wait on `/dev/uorb/screen_status0` (zero wakeups while screen off). On-device, confirm smooth wake/scroll behavior and clean disable via `/data/no_uiboost`. |
| **`astrolink`** | `v0.1.2` | Rust module (`resident-after-activation`, ABI 2). Confirm BLE peer discovery and bidirectional LE CoC messaging work without blocking sleep or causing eSIM drops. |
| **`o65m_core`** | `v1.4.11` | Unified Q12 frosted glass, Dynamic Pill rounded-corner clipping, NotifyBridge, firmware version label, and 6 h MASS GC. |
| **`cpu_freq`** | `v2.0.0` | Optional `200 / 250 / 500 MHz` wake `cpufreq_qos`; releases frequency lock on screen off with zero eSIM regressions. |

---

## 4. Companion Tools Verification

Run locally from the repository root (`python3` stdlib unless noted):

- **`scripts/hrv_open_export.py`** — Offline HRV exporter (`csv`, `json`, `intervals`, `apple_health`, `health_connect`):
  ```bash
  python3 scripts/hrv_open_export.py --input hrv_history.jsonl --format intervals --output wellness.csv
  ```
- **`scripts/hrv_dashboard.py`** — Local HRV analytics dashboard (default `http://127.0.0.1:8766`):
  ```bash
  python3 scripts/hrv_dashboard.py
  ```
- **`scripts/rfcomm_console.py`** — Bluetooth RFCOMM SPP console probe/shell (`UUID 0x1101`, `SCN 5`, see `analysis/O65M-RFCOMM-SPP-CONSOLE.md`):
  ```bash
  python3 scripts/rfcomm_console.py --serial /dev/cu.watch probe
  python3 scripts/rfcomm_console.py --bt-addr AA:BB:CC:DD:EE:FF --channel 5 probe
  ```
- **`scripts/pack_mass_module.py`** — Host-side MASS bundle packager & validator *(note: named `pack_mass_module.py` in this repo)*:
  ```bash
  python3 scripts/pack_mass_module.py --help
  ```
- **`scripts/svg2vmot.py`** — Compile SVG `<path d="...">` keyframes into compact `.vmot` binary vector morph assets or C headers for VelaMotion:
  ```bash
  python3 scripts/svg2vmot.py --from play.svg --to pause.svg --out play_pause.vmot
  ```
- **`scripts/port_q65_assets.py`** — Lossless LZ4 -> RLE/raw HyperOS 4 (`q65`) asset transcoder (`--patch-egmi`, `--patch-whatsapp`, `--patch-drain`, `--patch-misc`, `--extract-watchfaces`, `--extract-rpks`):
  ```bash
  python3 scripts/port_q65_assets.py --help
  ```
- **Pre-release host check**:
  ```bash
  python3 scripts/preflight_o65m.py
  ```

---

## 5. Pass / Fail Checklist

- [ ] **Boot**: Watch boots cleanly; Canopus Store icon survives reboot (`uninstall_app.db` guard).
- [ ] **Deep sleep**: Screen-off >= 5 min followed by wake & module launch succeeds (MPU Region 1 `XN=0`/`PXN=0` persists).
- [ ] **Safe mode**: Abnormal reboot fuse verified (does not brick; skips modules on 3rd boot).
- [ ] **Store `disable`/`remove`**: Disabling and removing a module completes cleanly with expected status text.
- [ ] **Store `mass_install`**: Valid bundle installs to `/data/canopus/m.<id>/`; malformed bundle is rejected.
- [ ] **Store `-28` quarantine**: Crash-breadcrumb module is flagged as auto-quarantined and recovers after remove/update + reboot.
- [ ] **`pressure_h4` v1.1.0**: All 4 stress tiers + daily distribution render; no idle drain.
- [ ] **`breath_h4` v1.1.0**: 3 cadences, durations, visuals, and haptic pacing work.
- [ ] **`sleep_h4` v2.1.0**: Sleep stages, 7-day trend, nocturnal HRV, and `/data/canopus/m.sleep_h4/sleep_hrv_v6_snapshot.jsonl` verified.
- [ ] **`ui_boost.wasm`**: Host C suite passes; screen-off idle has no unexpected wakeups.
- [ ] **`astrolink` v0.1.2**: Loads cleanly; BLE discovery/messaging stable.
- [ ] **Companion tools**: All 6 tools execute without import/runtime errors (`preflight_o65m.py` exits `0`).
- [ ] **Connectivity**: eSIM cellular, Bluetooth, and GPS/GNSS remain stable during normal wear.

---

## 6. Bug Reporting — What to Capture

When filing an issue at [`https://canopus-store-o65m.pages.dev/feedback/`](https://canopus-store-o65m.pages.dev/feedback/) or GitHub Issues, include:

1. **Firmware variant & tag**: e.g., `os4` or `os4_private`, FW `3.110.078`, release tag (shown in `o65m_core` status page).
2. **Module IDs & versions**: affected module(s) from Canopus Store or `Canopus.toml`.
3. **Exact reproduction steps**: cold boot vs. wake from sleep, Store action taken, or companion CLI command run.
4. **Files / logs (when debug bridge or RFCOMM is available)**:
   - Store bridge status JSON (including `last_rc`, `last_msg`, `reboot_required`).
   - RFCOMM session log (`python3 scripts/rfcomm_console.py --serial /dev/rfcomm0 shell --log session.log`).
   - `sleep_h4` snapshot: `/data/canopus/m.sleep_h4/sleep_hrv_v6_snapshot.jsonl` (redact personal timestamps if desired).
   - Host preflight output: `python3 scripts/preflight_o65m.py --json`.
   - Screenshots (optional 3-tap native screenshot trigger if enabled).

---

## 7. Safe Rollback & Recovery Steps

1. **Single-module rollback (preferred, no reflashing)**:
   - Open **Canopus Store** -> **Disable** or **Remove** the offending module -> reboot watch.
2. **Per-component emergency kill-switches** (debug-enabled builds only):
   - Write `echo 1 > /data/<flag>` and reboot:
     - `/data/no_canopus` — disable entire Canopus framework
     - `/data/no_canopus_store` — disable Store bridge
     - `/data/no_uiboost` — disable `ui_boost`
     - `/data/no_hrv` — disable HRV background daemon
     - `/data/no_frosted_sys` — disable frosted-glass system overlay hook
     - `/data/no_motion_events` — disable VelaMotion event pill listener
3. **Automatic safe mode**:
   - Two abnormal reboots within 90 s trigger safe mode on the 3rd boot, skipping all third-party modules.
4. **Full firmware rollback**:
   - Flash the previous known-good **full** `.zip` (never a slim delta when crossing versions/variants) or stock `3.110.078.zip` recovery package.

---

## 8. HyperOS 4 小部件实机验收（Phase 1 `.res` + Phase 2 `o65m_core` 毛玻璃开关）

> **Build opt-in**: Phase 1 `.res` porting is enabled via `scripts/port_os4_widgets.py` (or `scripts/build_hybrid_private.py --port-os4-widgets [--os4-widgets-groups <all|health|weather|media|sports|time>]`).

1. **五大类小部件逐项核验（Phase 1 `.res`）**:
   - **`health`（健康）**：心率、睡眠、血氧、压力、活动三环/元气值小部件图标与背景清晰无拉伸、无缺图或花屏；数值更新后卡片布局不重叠。
   - **`weather`（天气）**：晴/多云/雨/雪等天气状态图标、温度与空气质量角标显示完整；切页滑动无明显掉帧。
   - **`media`（媒体）**：播放/暂停、上一首/下一首及封面占位图显示正确；蓝牙断开/重连后状态及时回落。
   - **`sports`（运动）**：运动入口图标、快捷启动卡与训练状态/课程小部件排版对齐，点击均可正常拉起对应页面。
   - **`time`（时间）**：时钟、闹钟、计时器、秒表及日历小部件数字居中、倒计时/秒表刷新无闪烁。
2. **RTL 镜像检查**:
   - 将手表系统语言切换为阿拉伯语或希伯来语等 RTL 语言，检查全部 5 类小部件的图标位置、文本对齐与箭头方向是否正常镜像，无文字截断或越界；验证完成后切回原语言。
3. **浅色 / 深色对比度检查**:
   - 分别在浅色背景表盘/卡片与深色（含纯黑 OLED）背景下查看小部件文本、辅助标签与图标轮廓，确认前景与背景对比清晰可辨、无发灰发糊或边缘毛刺。
4. **Canopus Manager `"OS4 小部件毛玻璃"` 开关（Phase 2 `o65m_core`）**:
   - 打开 **Canopus Manager**，找到 **`"OS4 小部件毛玻璃"`** 开关并依次测试 **开启 -> 观察效果 -> 关闭 -> 观察回退**：
     - **开启**：小部件卡片底层呈现平滑毛玻璃模糊与圆角裁切，滚动跟手、无明显卡顿或花屏。
     - **关闭**：立即/重启后干净回退至原生纯色背景，无残留遮罩或渲染异常；异常时亦可参考第 7 节使用 `/data/no_frosted_sys` 紧急关闭。

