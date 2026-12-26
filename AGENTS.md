# AGENTS.md — Canopus Module Development Specification (`o65m` / FW `3.110.078`)

> Machine-actionable specification for coding agents authoring, modifying, verifying, or integrating Canopus modules for **REDMI Watch 5 eSIM (`miwear.watch.o65m`, FW `3.110.078`)**.

---

## 1. Ground-Truth Platform Constants

| Key | Verified Value |
|---|---|
| `target_id` | `redmi-watch-5-esim-3.110.078` |
| Device / SoC / Core | REDMI Watch 5 eSIM (`o65m`) / XRING T1 / ARM Cortex-M55 r1p1 (`CPUID=0x411fd221`, ARMv8.1-M) |
| Compiler Flags (auto-applied by `canopus build`) | `--target=arm-none-eabi -mcpu=cortex-m55 -mthumb -mfloat-abi=hard -ffreestanding -Os -Wall -Wextra` |
| OS / UI Runtime | NuttX (Xiaomi Vela) + LVGL v9 + MIwear V8/V9 hybrid ABI |
| AP Binary (`vela_ap.bin`) | Base `0x605C0000`, Size `0x014F6000` (21,979,136 B), Range `[0x605C0000, 0x61AB6000)` |
| AP Binary SHA-256 | `5854008a0df5e2d2a04e0dc1187403bcbf56c7b0254d6c5d589cbb311457f400` |
| ELF Loader Profile | `ELF32` / `EM_ARM` / `ET_REL` / little-endian / `.init_array` / `0` undefined symbols |
| Canopus Repo & Branch | `xxvinciaxx/Canopus` (`feat/o65m`), env `CANOPUS_ROOT` |
| Module Repo | `xxvinciaxx/o65m-hyperos4-hybrid` (`canopus/modules/<name>-o65m/`) |
| Built-in Target Symbols | 193 JSONs (100% Draft7 schema validated) in `$CANOPUS_ROOT/targets/redmi-watch-5-esim-3.110.078/symbols/` |
| Extended Video/Net Symbols | 15 JSONs in `canopus/modules/video-player-o65m/symbols/` |
| Push CLI & Env Vars | `canopus-push` using `CANOPUS_DEVICE` and `CANOPUS_AUTHKEY` (BLE L2 `0x43`) |

---

## 2. Hard Invariants (NEVER Violate)

1. **`RULE-01` Manifest Schema (`module.schema.json`)**:
   - `schema = 1`, `module.canopus_abi = "2"`, `module.kind = "target"` (unless strictly 0 firmware addresses, then `"portable"`).
   - `module.id` MUST match `^[a-z][a-z0-9_]{0,15}$` (max 16 chars; NO hyphens, NO uppercase, NO reverse-DNS).
   - `module.version` MUST match `^[0-9]+\.[0-9]+\.[0-9]+$`.
   - `module.version_code` MUST be a monotonically increasing `uint32` (`>= 1`). Increment on every release.
   - Do NOT invent unknown TOML keys (`additionalProperties: false` is enforced).
2. **`RULE-02` No Macro Redefinition**:
   - `canopus_module_entry.h` auto-includes generated `canopus_target_config.h`, which already defines `FW_NUTTX_*`, `FW_LV_*`, etc.
   - ALWAYS guard manual `FW_*` definitions with `#ifndef FW_XXX` or reuse the generated macros directly. Ensure clean compile under `CANOPUS_WERROR=1`.
3. **`RULE-03` Thumb-2 Callable Addresses**:
   - Every firmware function pointer MUST have bit 0 set (`entry_address | 1`, odd address). Data/struct pointers MUST stay even-aligned.
   - NEVER guess or extrapolate firmware addresses from other devices (Band 10 Pro / Band 11 / other FW versions). Every address MUST be verified against `targets/redmi-watch-5-esim-3.110.078/symbols/*.json` or `vela_ap.bin` (`0x605C0000`).
4. **`RULE-04` Freestanding C Only**:
   - Compiled with `-ffreestanding`. Do NOT call host libc (`printf`, `snprintf`, `malloc`, `free`, `fopen`, `strlen` unless static inline or provided by SDK/firmware symbols). Use `ctx->services` or `FW_NUTTX_*`.
5. **`RULE-05` `CAN-P1-011` Absolute-Address Verifier & `.data` ASCII False-Positives**:
   - `elf-verifier` scans executable sections (`MOVW/MOVT`) AND all `SHF_ALLOC && !SHF_STRINGS` data sections (`.data`, struct `.rodata`) in 4-byte aligned words against `[0x605C0000, 0x61AB6000)`.
   - Fixed-size `uint8_t[]`/`char[]` fields inside `.data` structs (especially `canopus_module_descriptor_v1.module_id[32]` and `build_id[32]`) ARE scanned. Example: `"scrollbar"` contains `"llba"` = `0x61626c6c` at `.data+0x10` and `.data+0x40`.
   - BEFORE finishing, ALWAYS check all `.data` struct string initializers (or run `canopus build`) and add verified benign ASCII words or verified uncataloged firmware addresses to `[build].allowed_constants`.
6. **`RULE-06` UI Label Length Limit**:
   - `canopus_ui_entry_v1.label` MUST be `<= 24` bytes (`CANOPUS_UI_ENTRY_LABEL_MAX = 24u`). Longer labels fail `ctx->ui->set_entry` with `-20`.
7. **`RULE-07` Thread Affinity & Stack Discipline**:
   - Execute ALL LVGL (`lv_*`, `lvx_*`) calls exclusively on the `miwear` UI thread (inside `canopus_ui` callbacks or `lv_timer` callbacks). Never call LVGL from background threads or BLE workers.
   - Keep per-function stack frames tiny (`< 512 B`). Never place large arrays on the stack (`/bin/sh` has 4 KB stack). Use `static` storage or `FW_NUTTX_HEAP_MALLOC`.
8. **`RULE-08` Clean Teardown (`deactivate` & `stop`)**:
   - `deactivate` and `stop` MUST be idempotent and release every `lv_timer` (`lv_timer_del`), allocated LVGL object/event cb, fd (`close`), wakelock (`wakelock_release`), and heap buffer. Dangling callbacks crash NuttX after `rmmod`.
9. **`RULE-09` DVFS / eSIM Modem Safety**:
   - `marconi_modem_rptun_start` (`0x60F3F410`) requests `500000` KHz via `dvfs_freq_update`. `cpufreq_verify_policy` (`0x605CFA60`) enforces `eff_min = min(eff_min, eff_max)`.
   - NEVER register an `xr_dvfs_qos` request with `max < 500000` while eSIM may be enabled, and NEVER write `/proc/dvfs/clk_ap_main` directly to undervolt/downclock while Modem is active.
10. **`RULE-10` Media Pipeline Teardown (`lvx_video_*`)**:
    - Before calling `lvx_video_stop`, ALWAYS send `media_graph_send_command("devsink@display", "flush", "eos", NULL, 0)` (`0x60d8f39d`) to prevent single-thread `mediad` self-deadlock.
11. **`RULE-11` Shell Script Nesting (`CONFIG_NSH_NESTDEPTH=3`)**:
    - Any accompanying NuttX NSH script (`/quickapp/u.sh`, `boot.sh`) MUST keep `if` nesting depth `<= 2` levels.
12. **`RULE-12` CI Symbol & Tag Synchronization**:
    - If a module has local `symbols/*.json`, `.github/workflows/build-release.yml` MUST copy them to `_canopus/targets/redmi-watch-5-esim-3.110.078/symbols/` BEFORE invoking `canopus build`.
    - If editing symbols inside `xxvinciaxx/Canopus`, run `canopus target generate redmi-watch-5-esim-3.110.078` and commit generated headers.
    - Always push commits to `main` before creating/moving release tags.
13. **`RULE-14` Lifecycle, NuttX Flags & UI Callbacks (`o65m` Verified)**:
    - Supervisor NEVER invokes `descriptor->prepare()` (`canopus_module.c:137` only checks non-NULL); ALWAYS perform state initialization and config loading in `activate()`.
    - NuttX VFS `open()` flags on `o65m`: `O_RDONLY=0x0001`, `O_WRONLY=0x0002`, `O_CREAT=0x0004` (NEVER `0x0008`, which is `O_EXCL`), `O_TRUNC=0x0020`.
    - `canopus_ui_entry_v1.on_back()` MUST return `1` to let Manager close the page (`0` means consumed by the module).
    - On `o65m`, `LV_EVENT_VALUE_CHANGED` is `29u` (shifted -1 from Band 11's `30u`, matching `LV_EVENT_DELETE=35u`).
14. **`RULE-15` Home-Screen Launcher Registration (`CANOPUS_SVC_LAUNCHER`, ADR-CAN-011)**:
    - Check `canopus_services_has(ctx, CANOPUS_SVC_LAUNCHER, 1)` and `ctx->launcher && ctx->launcher->register_app` before calling.
    - **Managed UI mode (default, `lifecycle = "removable"` safe)**: call `ctx->ui->set_entry(ctx, &s_ui_entry)` FIRST, then `ctx->launcher->register_app(ctx, &s_launcher_entry)` with `pages = 0, page_count = 0u`. Calling `register_app` before `set_entry` fails with `ERR_STATE`.
    - **Exact-target native page mode (advanced)**: supply `1..16` writable exact-target firmware page descriptors (`pages != 0`); descriptors, data, and callbacks MUST stay valid until reboot (module must remain resident).
    - Constraints: `label` is 1..23 bytes UTF-8 (`CANOPUS_LAUNCHER_LABEL_MAX=24u`); `icon` is an absolute LVGL v9 image path `<= 95` bytes (`CANOPUS_LAUNCHER_ICON_MAX=96u`, e.g., `"/data/canopus/m.<module_id>/<icon>.bin"` bundled via `[resources].files`) or `0` (`NULL`) for default Canopus icon. Total system limit is `CANOPUS_LAUNCHER_ENTRIES=8u`; no synchronous unregister exists (re-registering an identical entry is idempotent; mutating it returns `ERR_BUSY`).

---

## 3. Deterministic Decision Trees

### 3.1 Choosing Module Architecture

| Requirement | Pattern | Reference Module |
|---|---|---|
| User toggles, radio tiers, status readouts | Declarative Canopus UI (`canopus_ui_entry_v1` + `ctx->ui->set_entry`) | `canopus/modules/cpu-freq-o65m/` |
| Standalone watch home-screen app (desktop icon + UI) | Managed UI + `ctx->launcher->register_app` (`pages=0, page_count=0`) + `[resources].files` icon | `$CANOPUS_ROOT/modules/sleep-h4-o65m/` |
| System-wide UI tweak / background watcher (no page needed) | Headless `lv_timer` polling `lv_screen_active()` / `lv_layer_top()` | `scrollbar` (`scrollbar_enhancer.c`) |
| Hardware VPU / GPU / BSD socket / uORB streaming | Target-bound native module + `symbols/*.json` | `canopus/modules/video-player-o65m/` |

### 3.2 Resolving `CAN-P1-011` (`embedded absolute address ... not in target pack allowlist`)

1. Inspect the reported section and value (`<sec>+<off> 0xXXXXXXXX`):
   - **Case A — ASCII word in `.data` / `.rodata` (e.g. `0x61626c6c` = `"llba"`)**:
     Decode little-endian bytes (`struct.pack('<I', val)`). If printable ASCII from a struct `char[]` field: add `"0xXXXXXXXX"` to `[build].allowed_constants` in `Canopus.toml` (with a comment explaining the ASCII bytes), OR populate the field at runtime instead of static initialization.
   - **Case B — Genuine firmware address in `[0x605C0000, 0x61AB6000)`**:
     - First check if the symbol JSON already exists in `canopus/modules/video-player-o65m/symbols/` or `$CANOPUS_ROOT/targets/redmi-watch-5-esim-3.110.078/symbols/`. If missing from `$CANOPUS_ROOT/targets/.../symbols/`, copy it there (and update CI).
     - Otherwise, verify the address in `vela_ap.bin` (base `0x605C0000`, Thumb bit set for functions), then either add a proper symbol JSON OR add it to `[build].allowed_constants` with a comment naming the firmware symbol.
   - **Never** blindly add unverified hex constants to `allowed_constants`.

---

## 4. Copy-Paste Templates

### 4.1 Minimal `Canopus.toml`

```toml
schema = 1

[module]
id = "mod_name"
version = "1.0.0"
version_code = 1
kind = "target"
language = "c"
lifecycle = "removable"
canopus_abi = "2"
description = "One-line description for o65m 3.110.078"

[build]
sources = ["mod_name.c"]
# allowed_constants = []

[targets]
include = ["redmi-watch-5-esim-3.110.078"]
```

### 4.2 Minimal Headless Background Module (`mod_name.c`)

```c
#include <stdint.h>
#include "canopus_module_entry.h"

#define CALL_FW(fn_t, addr) ((fn_t)(uintptr_t)(addr))

typedef void *(*fn_lv_timer_create_t)(void (*cb)(void *), uint32_t period_ms, void *user_data);
typedef void  (*fn_lv_timer_del_t)(void *timer);

static void *s_timer = 0;

static void on_tick(void *timer) {
    (void)timer;
    /* UI-thread-safe work here */
}

static int32_t mod_prepare(const struct canopus_context_v1 *ctx) {
    (void)ctx;
    return 0;
}

static int32_t mod_activate(const struct canopus_context_v1 *ctx) {
    (void)ctx;
    if (!s_timer) {
        s_timer = CALL_FW(fn_lv_timer_create_t, FW_LV_TIMER_CREATE)(on_tick, 200u, 0);
    }
    return s_timer ? 0 : -1;
}

static int32_t mod_deactivate(const struct canopus_context_v1 *ctx) {
    (void)ctx;
    if (s_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(s_timer);
        s_timer = 0;
    }
    return 0;
}

static int32_t mod_stop(const struct canopus_context_v1 *ctx) {
    return mod_deactivate(ctx);
}

static int32_t mod_query(struct canopus_status_writer_v1 *writer) {
    (void)writer;
    return 0;
}

static const struct canopus_module_descriptor_v1 s_descriptor = {
    sizeof(struct canopus_module_descriptor_v1),
    CANOPUS_ABI_MAJOR,
    CANOPUS_ABI_MINOR,
    0u,
    "mod_name",
    "1.0.0",
    "mod_name-o65m",
    "redmi-watch-5-esim-3.110.078",
    mod_prepare,
    mod_activate,
    mod_deactivate,
    mod_stop,
    mod_query,
    0,
    0,
};

CANOPUS_MODULE_ENTRY(s_descriptor)
```

> Note: Putting `"redmi-watch-5-esim-3.110.078"` directly in `s_descriptor.target_id` places `"i-wa"` (`0x61772d69`) in `.data` if aligned on a 4-byte boundary. Either leave `target_id` as `""` and copy `CANOPUS_TARGET_ID` at runtime (as `video_player.c` does), or run the pre-flight check below and allowlist any colliding word.

### 4.2b Registering a Managed UI Module on the Watch Home Screen

In `Canopus.toml` (optional custom LVGL v9 icon bundled to `/data/canopus/m.<module_id>/`):

```toml
[resources]
files = ["resources/app_icon.bin"]
```

In `mod_name.c` (inside `activate()`):

```c
static const struct canopus_app_entry_v1 s_launcher_entry = {
    sizeof(struct canopus_app_entry_v1),
    "My App",                                   /* UTF-8, 1..23 bytes */
    "/data/canopus/m.mod_name/app_icon.bin",    /* or 0 (NULL) for default Canopus icon */
    0,                                          /* Managed UI mode: pages = NULL */
    0u,                                         /* page_count = 0 */
};

static int32_t mod_activate(const struct canopus_context_v1 *ctx) {
    int32_t rc;
    if (ctx == 0 || ctx->ui == 0) return -1;
    rc = ctx->ui->set_entry(ctx, &s_ui_entry);
    if (rc == 0 && canopus_services_has(ctx, CANOPUS_SVC_LAUNCHER, 1) &&
        ctx->launcher != 0 && ctx->launcher->register_app != 0) {
        (void)ctx->launcher->register_app(ctx, &s_launcher_entry);
    }
    return rc;
}
```

### 4.3 Symbol JSON Template (`redmi-watch-5-esim-3.110.078.<ns>.<name>.json`)

```json
{
  "schema": 1,
  "symbol_id": "redmi-watch-5-esim-3.110.078.<name>",
  "target_id": "redmi-watch-5-esim-3.110.078",
  "name": "<name>",
  "kind": "function",
  "instruction_set": "thumb",
  "entry_address": "0x60xxxxxx",
  "callable_address": "0x60xxxxxy",
  "prototype": "int(void *)",
  "calling_convention": "arm-aapcs",
  "proof": {
    "static": "recovered",
    "device": "not_probed",
    "evidence_ids": ["EVID-O65M-CUSTOM"]
  },
  "policy": "restricted",
  "status": "STATIC_RECOVERED",
  "provenance": {
    "firmware_sha256": "5854008a0df5e2d2a04e0dc1187403bcbf56c7b0254d6c5d589cbb311457f400",
    "evidence_ids": ["EVID-O65M-CUSTOM"],
    "source": "Direct disassembly of unpacked o65m 3.110.078 vela_ap.bin (base 0x605C0000)."
  },
  "approval_state": "PENDING",
  "notes": "Brief disassembly verification note."
}
```

---

## 5. High-Frequency Verified Symbols & Known Crash Fixes

| Symbol / Macro | Verified Address | Notes |
|---|---|---|
| `FW_NUTTX_OPEN` / `READ` / `WRITE` / `CLOSE` | `0x60B75FFD` / `0x60B766CD` / `0x60B77A05` / `0x60B728B5` | Already in `canopus_target_config.h` |
| `FW_LV_TIMER_CREATE` / `FW_LV_TIMER_DEL` | `0x60A616F5` / `0x60A61769` | Already in `canopus_target_config.h` |
| `FW_APP_LOOKUP` | `0x60F02C49` | Crash-verified on o65m hardware |
| `FW_LVX_LIST_ITEM_UPDATE` | `0x60B3C0BD` | Crash-verified; pair with `FW_LVX_LIST_ITEM_FORWARDS_TRAILING=1u` |
| `lvx_video_frame_cb` | `0x60AAE679` | Not in 105-symbol base pack; needs `allowed_constants` or JSON |
| `lvx_video_set_event_cb` | `0x60AAE955` | Not in 105-symbol base pack; needs `allowed_constants` or JSON |
| `media_graph_send_command` | `0x60D8F39D` | Required for `devsink@display flush eos` before `lvx_video_stop` |

Full 193-symbol index lives in `$CANOPUS_ROOT/targets/redmi-watch-5-esim-3.110.078/symbols/` (validated via `python3 scripts/validate_o65m_target.py` in `Canopus`) across namespaces: `ui` (54), `nuttx` (20), `ppg` (7), `l2` (4), `modlib` (3), `power` (3), `activity` (2), `app_registry` (2), `identity` (2), `uorb` (2), `launcher` (1), `notification` (1), `screen` (1), `system` (1), `vibrator` (1), `watchface` (1).

---

## 6. Mandatory Verification Gate (Run Before Declaring Done)

### 6.1 Pre-Flight `.data` ASCII Collision Scanner

Run this on any strings placed in `canopus_module_descriptor_v1` (`module_id`, `module_version`, `build_id`, `target_id`) or other static `.data` structs:

```bash
python3 - << 'EOF'
import struct
LO, HI = 0x605C0000, 0x61AB6000
fields = {
    "module_id": b"mod_name",
    "build_id":  b"mod_name-o65m",
    "target_id": b"redmi-watch-5-esim-3.110.078",
}
for name, raw in fields.items():
    padded = raw + b"\x00" * ((4 - len(raw) % 4) % 4)
    for off in range(0, len(padded), 4):
        w = struct.unpack_from("<I", padded, off)[0]
        if LO <= w < HI:
            print(f"HIT {name}+{off:#x}: {w:#010x} ({padded[off:off+4]!r})")
EOF
```

### 6.2 Build, Verify & Package Gate

```bash
export CANOPUS_ROOT="${CANOPUS_ROOT:-$HOME/redmiwatch5esim/Canopus}"
CANOPUS_BIN="$CANOPUS_ROOT/target/release/canopus"

CANOPUS_WERROR=1 "$CANOPUS_BIN" build --manifest Canopus.toml
"$CANOPUS_BIN" package --manifest Canopus.toml --output dist/<id>-<version>.canopus
"$CANOPUS_BIN" package verify dist/<id>-<version>.canopus
```

### 6.3 Repo-Wide Pre-Release Health Check

```bash
python3 scripts/preflight_o65m.py
```

Validates all `Canopus.toml` manifests/resources, `.github/workflows/*.yml` Node 24 compliance, all Python unit tests, and all 3 host C suites (`test_boot_init.c`, `test_store_bridge.c`, `test_ui_boost.c`). Offline MASS bundles can be packaged and staged via `scripts/pack_mass_module.py` + `scripts/push_mass_module.py`; per-module crash breadcrumbs use `/data/canopus/load.<id>.dirty` (`CANOPUS_SUP_ERR_LOAD_CRASH = -28`).

**Pass Criteria**:
- Exit code `0` on all three commands.
- `summary: PASS` with `0 undefined` and `0` `CAN-P1-011` errors.
- Zero compiler warnings under `CANOPUS_WERROR=1`.
- If touching CI: `build-release.yml` syncs any module-local `symbols/*.json` before `canopus build`, and release tag points to the commit containing the fix.
---

## 7. Rust (`#![no_std]`) Module Rules & Template (`canopus/templates/rust-o65m/`)

- **`RULE-13` Rust `o65m` Constraints**:
  - `Canopus.toml` MUST set `module.language = "rust"` and `build.sources = ["Cargo.toml"]`.
  - `Cargo.toml` MUST set `crate-type = ["staticlib"]`, define `[features] device = []`, depend on `canopus-abi` + `canopus-runtime`, and end with an empty `[workspace]`.
  - Required `#[no_mangle]` exports: `pub static canopus_module_descriptor: ModuleDescriptorV1` and `pub extern "C" fn canopus_mod_stop(ctx: *const ContextV1) -> i32` (linked by `sdk/rust/c_shim/canopus_ctor.c` + `ld.lld -r --gc-sections -u ...`).
  - `target_id: pack(env!("CANOPUS_TARGET_ID").as_bytes())` embeds `"i-wa"` (`0x61772d69`) in `.data` for `redmi-watch-5-esim-3.110.078`; ALWAYS include `"0x61772d69"` in `[build].allowed_constants` (plus any colliding 4-byte ASCII slice from `module_id` / `build_id`).
  - `compile_rust` currently builds with `thumbv8m.main-none-eabi` (soft-float) while `o65m` firmware is hard-float (`-mfloat-abi=hard`). NEVER pass `f32`/`f64` across `extern "C"` firmware boundaries; restrict FFI signatures to integer/pointer types and Canopus Service ABI.
  - Reference starter template: `canopus/templates/rust-o65m/` (`Canopus.toml`, `Cargo.toml`, `src/lib.rs`, `README.md`).

## Documentation & Cloudflare Pages Sync Policy (Mandatory)

- Documentation is split by audience: `docs/USER_GUIDE.md` (end-users) and `docs/DEVELOPER_GUIDE.md` (developers), with `README.md` serving as the concise hub.
- Every release, firmware variant change, or Canopus module addition/update MUST update the relevant user/developer documentation alongside the code patch and pass `python3 -m unittest scripts/test_build_docs_site.py -v`.
- Release CI (`build-release.yml`) bundles `scripts/build_docs_site.py` output into `pages_dist/` for Cloudflare Pages (`canopus-store-o65m.pages.dev`) alongside `manifest.json`; standalone docs updates deploy via `.github/workflows/deploy-docs.yml`.
