# Canopus Pre-Bake Binaries (`o65m`, FW `3.110.078`)

This directory stores the pre-baked Canopus runtime binaries injected into `/quickapp/` ROMFS for `3.110.078_o65m_*` firmware builds.

## Provenance & Checksums

- Source repository: [`xxvinciaxx/Canopus` (`feat/o65m`)](https://github.com/xxvinciaxx/Canopus/tree/feat/o65m) (with o65m Manager `detail_module_id`, `LV_EVENT_VALUE_CHANGED=29u`, per-module crash-breadcrumb quarantine `-28`, and `CANOPUS_SUP_VIBRATOR_CANCEL` fixes)
- Target: `redmi-watch-5-esim-3.110.078` (`cortex-m55` / `armv8.1-m.main`, 193 symbols validated by `scripts/validate_o65m_target.py`)

| File | Size (bytes) | SHA-256 | Role |
|---|---:|---|---|
| `canopus_supervisor.elf` | `129688` | `f5ec1d5cd84514cb9f6fef560dd743afaf05f2f610a50ddffbd6131b9daa5d42` | `ET_REL` NuttX kernel module (`insmod` entry `module_initialize`), provides `L2 0x43`, `/dev/canopus`, crash-breadcrumb isolation, and native Manager UI |
| `manager_icon.bin` | `54768` | `d0573a7caae7e6534934f7567c2060be92dae2bc0fa7cd8e7026b1e46848452c` | LVGL v9 ARGB8888 launcher/notification icon (`lv_image_header_t` magic `0x19`), staged to `/data/canopus/manager_icon.bin` |
| `canopus_i18n.bin` | `8062` | `f837e55f436866c2529cc8415db2d474a97f90ec8832f940b8a4027a9cb404c` | Compiled bilingual (`zh-CN` / `en-US`) Manager UI string pack staged to `/data/canopus/canopus_i18n.bin` |

## Zero-Manual-Install Boot Flow (`/quickapp/u.sh`)

When built via `scripts/patch_quickapp_romfs.py --inject-canopus-supervisor ... --inject-canopus-icon ... --inject-canopus-init ...`, `/quickapp/u.sh` automatically runs after boot (`rcS` hook) and performs:

1. Marks `/tmp/.canopus_started` so user `boot.sh` does not double-load Canopus.
2. Starts `/quickapp/ui_boost.wasm` (if embedded).
3. Creates `/data/canopus/` and copies `/quickapp/manager_icon.bin` -> `/data/canopus/manager_icon.bin` and `/quickapp/canopus_i18n.bin` -> `/data/canopus/canopus_i18n.bin` if missing.
4. Checks kill-switch `/data/no_canopus` and anti-bootloop guard `/data/canopus/.loading` (keeps `if` nesting `<= 2` levels for NuttX NSH `CONFIG_NSH_NESTDEPTH=3`).
5. Loads `/data/canopus/supervisor.elf` (user override priority) or `/quickapp/canopus_supervisor.elf` (ROMFS fallback) via `insmod`.
6. Executes `/data/canopus/cpc_boot_init.wasm` (user override) or `/quickapp/cpc_boot_init.wasm` (ROMFS fallback) via `iwasm --interp --heap-size=16384`.
7. Logs output to `/data/canopus/boot.log` and removes `/data/canopus/.loading` on completion.

## Installable Canopus Modules (`canopus/modules/`)

All modules are built from source in `.github/workflows/build-release.yml`, published to GitHub Releases with `SHA256SUMS.txt`, and mirrored 1:1 in `xxvinciaxx/Canopus` (`feat/o65m` `modules/`):

- `o65m_core` (`canopus/modules/o65m-core-o65m/`): Unified Super Island, frosted glass, VelaMotion spring physics, and media/system pill controller
- `sleep_h4` v2.1.0 (`canopus/modules/sleep-h4-o65m/`): HyperOS 4 sleep & nocturnal HRV app with 7-day trend and V6 JSONL snapshot export
- `pressure_h4` v1.1.0 (`canopus/modules/pressure-h4-o65m/`) & `breath_h4` v1.1.0 (`canopus/modules/breath-h4-o65m/`): HyperOS 4 native stress & breathing modules
- `cpu_freq` v2.0.0 (`canopus/modules/cpu-freq-o65m/`): eSIM-safe native `cpufreq_qos` frequency controller
- `scrollbar` (`canopus/modules/scrollbar-o65m/`): Lightweight native LVGL scrollbar enhancer
- `video_player` (`canopus/modules/video-player-o65m/`): Hardware H.264/AAC (Hantro x170 + VG-Lite) player & File IPC service
- `rec_export` (`canopus/modules/rec-export-o65m/`): Rate-limited recording exporter with resume and HTTP proxy support
- `notify_bridge` (`canopus/modules/notify-bridge-o65m/`): QuickApp managed notification & capsule bridge
- `astrolink` (`canopus/modules/astrolink-o65m/`): Companion link module
- `hrv_engine`, `frosted_glass`, `motion_vg`, `vglite_demo`: Core/demo reference modules

Offline bulk installation uses `scripts/pack_mass_module.py` + `scripts/push_mass_module.py` via `/data/mass/` and `mass_install` in `canopus_store`.
