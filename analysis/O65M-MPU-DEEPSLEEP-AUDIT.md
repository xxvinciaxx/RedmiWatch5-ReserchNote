# o65m (FW 3.110.078) MPU Deep-Sleep Persistence Audit

- **Target binary**: `/tmp/vela_ap.bin` (`21,979,136` bytes, SHA-256 `5854008a0df5e2d2a04e0dc1187403bcbf56c7b0254d6c5d589cbb311457f400`, load base `0x605C0000`)
- **Tooling**: Capstone ARMv8-M Thumb-2 disassembly + direct table decode
- **Question audited**:
  1. Are `MPU Region 3..15` reloaded from the flash table (`0x61A7E480`) on deep-sleep wake without `pmconfig stay normal`?
  2. Could any `MPU Region 3..15` entry or `RLAR.PXN` (`bit 4` on ARMv8.1-M) re-lock PSRAM execution (`0x61A5F8C0..0x63D73FFF`) on wake?

## Executive Verdict

- **Yes — `MPU Region 3..15` are reloaded on every deep-sleep wake**, because `xr_mpu_init` (`0x60F5E2D4`) is the unified MPU initializer called on **both** cold boot (`0x61A91FDC`) and deep-sleep resume (`0x60FFA00C`).
- **No `Region 3..15` entry overlaps Region 1 or sets `RLAR.PXN=1`**. All 12 active table-driven entries (`Region 3..14`) have `ap_mode ∈ {2, 3}`, yielding `RBAR.XN=0` and `RLAR.PXN=0`, and `Region 15` (slot 12) is zeroed/skipped.
- **With `--enable-canopus` applied**, `Region 1` (`0x61A5F8C0..0x63D73FFF`) is patched in `xr_mpu_init` itself to clear both `RBAR.XN` (`bit 0`) and `RLAR.PXN` (`bit 4`). Because deep-sleep resume invokes `xr_mpu_init` directly at `0x60FFA00C`, PSRAM execution remains unlocked across deep-sleep wake **without** requiring `pmconfig stay normal`.

## Callers of `xr_mpu_init` (`0x60F5E2D4`)

Full-image scan of `vela_ap.bin` (21.97 MiB) for Thumb-2 `BL`/`B.W` branches and word references:

| Call site | Kind | Encoding / Value | Context |
| :--- | :--- | :--- | :--- |
| `0x61A91FDC` | Word ref (init/boot table) | `0x60F5E2D5` | Cold-boot Thumb pointer to `xr_mpu_init` |
| `0x60FFA00C` | Direct `BL` | `f764 f962` (`bl #0x60f5e2d4`) | Deep-sleep resume path |

No other direct `BL`/`B.W` callers or word references to `0x60F5E2D4`/`0x60F5E2D5` exist in `vela_ap.bin`.

## Disassembly Proof

### 1. Deep-sleep wakeup caller (`0x60FFA008..0x60FFA014`)

```asm
0x60ffa008: 344c        ldr     r4, [pc, #0xd0]
0x60ffa00a: 0020        movs    r0, #0
0x60ffa00c: 64f762f9    bl      #0x60f5e2d4    ; xr_mpu_init()
0x60ffa010: 17f648dd    bl      #0x60611aa4
0x60ffa014: 17f67add    bl      #0x60611b0c
```

### 2. `xr_mpu_init` (`0x60F5E2D4..0x60F5E424`) — Regions 0..2 and table loop

- Disables MPU (`MPU_CTRL = 0` at `0x60F5E2E0`), executes `dsb sy; isb sy`.
- Configures `MAIR0`/`MAIR1` (`0xE000EDC0`/`0xE000EDC4`).
- **Region 1** (`0x61A5F8C0..0x63D73FFF`, AP PSRAM data / `kmm_memalign`):
  ```asm
  0x60f5e2f2: 4c4b        ldr     r3, [pc, #0x130]   ; lit @ 0x60f5e424 = 0x61a5f8c0
  0x60f5e2fe: 4c4d        ldr     r5, [pc, #0x130]   ; lit @ 0x60f5e430 = 0x63d73ff9 (stock) / 0x63d73fe9 (patched)
  0x60f5e304: 23f01f03    bic     r3, r3, #0x1f
  0x60f5e30c: 43f00303    orr     r3, r3, #3         ; stock XN=1; patched: 43f00203 (XN=0)
  0x60f5e322: c4f8986d    str.w   r6, [r4, #0xd98]   ; MPU_RNR  = 1
  0x60f5e326: c4f89c3d    str.w   r3, [r4, #0xd9c]   ; MPU_RBAR = 0x61a5f8c3 (stock) / 0x61a5f8c2 (patched)
  0x60f5e32a: c4f8a05d    str.w   r5, [r4, #0xda0]   ; MPU_RLAR = 0x63d73ff9 (PXN=1) / 0x63d73fe9 (PXN=0)
  ```
- **Region 3..15 loop** (`0x60F5E358..0x60F5E422`):
  - `r2` starts at `0x61A7E480` (literal @ `0x60F5E438`).
  - `r5` starts at `3` (`MPU_RNR`), `ip` starts at `0xD` (13 iterations = Regions `3..15`).
  - Each iteration reads `[r2+0x40]` (`idx`), `[r2+0x44]` (`base`), `[r2+0x48]` (`size`), `[r2+0x4C]` (`ap_mode`), `[r2+0x4D]` (`attr_idx`), `[r2+0x4E]` (`sh_mode`), then advances `r2 += 0x14`.
  - `tbb [pc, lr]` dispatches `ap_mode`:
    - `ap_mode == 0`: `RBAR |= 0x7` (`AP=11, XN=1`), `RLAR |= 0x10` (`PXN=1`).
    - `ap_mode == 1`: `RBAR |= 0x3` (`AP=01, XN=1`), `RLAR |= 0x10` (`PXN=1`).
    - `ap_mode == 2`: `RBAR |= 0x6` (`AP=11, XN=0`), `RLAR` leaves `PXN=0`.
    - `ap_mode == 3`: `RBAR |= 0x2` (`AP=01, XN=0`), `RLAR` leaves `PXN=0`.
  - Re-enables MPU (`MPU_CTRL = 7`: `ENABLE | HFNMIENA | PRIVDEFENA`) at `0x60F5E3C0`, followed by `dsb sy; isb sy`.

## Full MPU Region Table Audit (`Region 0..15`)

| Region | Name | Base | Limit | Size | `AP` / `SH` / `Attr` | `RBAR.XN` | `RLAR.PXN` | Overlaps R1? |
| :--- | :--- | :--- | :--- | :--- | :--- | :---: | :---: | :---: |
| 0 | AP XIP flash (hardcoded) | `0x605C0000` | `0x61A5F8BF` | `0x149F8C0` | `3` / `0` / `4` | `0` | `0` | No |
| 1 (stock) | AP PSRAM data/`kmm` | `0x61A5F8C0` | `0x63D73FFF` | `0x2314740` | `1` / `0` / `4` | **`1`** | **`1`** | (self) |
| 1 (`--enable-canopus`) | AP PSRAM exec-enabled | `0x61A5F8C0` | `0x63D73FFF` | `0x2314740` | `1` / `0` / `4` | **`0`** | **`0`** | (self) |
| 2 | Dynamic (`0x60F65880`/`0x60F658AC`) | dynamic | dynamic | dynamic | `1` / `3` / `2` | `1` | `1` | N/A |
| 3 | `psram1` | `0x60240000` | `0x60528FFF` | `0x02E9000` | `ap=3` / `sh=0` / `4` | `0` | `0` | No |
| 4 | `psram2` | `0x60529000` | `0x605297FF` | `0x0000800` | `ap=2` / `sh=1` / `2` | `0` | `0` | No |
| 5 | `psram3` | `0x60529800` | `0x6053FFFF` | `0x0016800` | `ap=2` / `sh=0` / `4` | `0` | `0` | No |
| 6 | `psram3` | `0x60540000` | `0x605BFFFF` | `0x0080000` | `ap=3` / `sh=0` / `4` | `0` | `0` | No |
| 7 | `psram4` | `0x63E00000` | `0x63FFFFFF` | `0x0200000` | `ap=3` / `sh=0` / `4` | `0` | `0` | No |
| 8 | `psram5` | `0x64000000` | `0x64D6FFFF` | `0x0D70000` | `ap=3` / `sh=0` / `4` | `0` | `0` | No |
| 9 | `sram1` | `0x20000000` | `0x2029FFFF` | `0x02A0000` | `ap=2` / `sh=1` / `2` | `0` | `0` | No |
| 10 | `sram2` | `0x21000800` | `0x2100C7FF` | `0x000C000` | `ap=2` / `sh=1` / `2` | `0` | `0` | No |
| 11 | `sram3` | `0x22000000` | `0x220007FF` | `0x0000800` | `ap=3` / `sh=1` / `2` | `0` | `0` | No |
| 12 | `sram4` | `0x22000800` | `0x22004FFF` | `0x0004800` | `ap=2` / `sh=1` / `2` | `0` | `0` | No |
| 13 | `sram5` | `0x22005000` | `0x2213FFFF` | `0x013B000` | `ap=3` / `sh=1` / `2` | `0` | `0` | No |
| 14 | `psram6` | `0x60230000` | `0x6023FFFF` | `0x0010000` | `ap=2` / `sh=1` / `2` | `0` | `0` | No |
| 15 | *(empty slot)* | `0x00000000` | — | `0x0000000` | — | — | — | Skipped |

## Note on ARMv8.1-M `RLAR.PXN` (Bit 4)

In ARMv8.1-M (Cortex-M33/M55), `MPU_RLAR` bit 4 is **PXN** (Privileged Execute Never), independent of `MPU_RBAR` bit 0 (**XN**). Clearing only `RBAR.XN` still faults privileged instruction fetches in PSRAM (`0x61A5F8C0..0x63D73FFF`). The `--enable-canopus` patch correctly clears both:
- `0x60F5E30C` (file `0x99E30C`): `43 f0 03 03` (`orr r3, r3, #3`) → `43 f0 02 03` (`orr r3, r3, #2`, `RBAR.XN=0`)
- `0x60F5E430` (file `0x99E430`): `0x63D73FF9` (`PXN=1`) → `0x63D73FE9` (`PXN=0`, preserving `LIMIT=0x63D73FE0`, `AttrIndx=4`, `EN=1`)
