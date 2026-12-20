# Redmi Watch 7 (`q65`, HyperOS `4.100.125`) -> REDMI Watch 5 eSIM (`o65m`, `3.110.078`) Portability Analysis

## 1. Source Firmware Fingerprint

- **Device / Codename**: Redmi Watch 7 (`miwear.watch.q65`, `spec_config.json` model `miwear-p65`)
- **Build**: `ro.build.version=4.100.125`, `ro.build.id=4.100.125`
- **Display**: Rectangular (`screenshape=rect`), **`432 × 514`** (`screendensity=2`) — **pixel-for-pixel identical** to REDMI Watch 5 eSIM (`o65m`)
- **SoC / Binary Platform**: BES platform (`0xbe57ec1c` header, dedicated `vela_audio_img.bin` audio core). Executable partitions (`vela_ap.bin`, `vela_sensor.bin`, `vela_audio_img.bin`, `vela_ota.bin`) are **not** binary-compatible with `o65m`'s XRING T1 SoC.
- **Resource Layer**: Unencrypted `-rom1fs-` (`vela_resource.bin`, `218,152,960` B / `208.05` MiB, `8,143` files, `352` directories) running NuttX + LVGL v9 + `cf=10` (I8 palette) assets — **100% portable after lossless compression transcoding**.

| Partition (`q65` ZIP) | Raw Size | Portable to `o65m`? | Notes |
| --- | ---: | --- | --- |
| `vela_resource.bin` | 218,152,960 B | **Yes (selective)** | Unified `-rom1fs-` containing `app/`, `health/`, `system/`, `misc/`, `font/`, `watchface/`, `quickapp/` |
| `vela_ap.bin` | 14,973,300 B | No | BES SoC firmware (`0xbe57ec1c`) |
| `vela_audio_img.bin` | 2,254,000 B | No | Dedicated BES audio core |
| `vela_sensor.bin` | 1,624,796 B | No | BES sensor hub |
| `vela_ota.bin` | 786,432 B | No | BES OTA recovery image |

---

## 2. Critical Codec Finding: LZ4 (`method=2`) vs `o65m` RLE (`method=1`)

Inspecting `q65` LVGL v9 `cf=10` (`LV_COLOR_FORMAT_I8`) assets revealed that HyperOS `4.100.125` compresses almost all `.bin` images using **`LV_IMAGE_COMPRESS_LZ4` (`flags=0x0008`, `method=2`)**, whereas stock `o65m` (`vela_ap.bin` `3.110.078`) is compiled **without LZ4 support**:

```text
o65m vela_ap.bin: "LZ4 decompress is not enabled"
```

Copying raw `q65` `.bin` payloads directly into `o65m` would cause every replaced icon to fail to render on hardware.

### Solution Implemented in `scripts/port_q65_assets.py`
1. **Pure-Python LZ4 block decoder** (`lz4_block_decompress`): Decompresses `q65`'s `method=2` payload to the exact `1024 + stride × h` I8 buffer (256-entry BGRA palette + pixel index matrix) with zero external dependencies.
2. **Pixel-level deduplication**: Compares the decompressed I8 buffer against `o65m`'s stock decompressed I8 buffer so assets that only changed compression format (`RLE -> LZ4`) are skipped untouched (`335` identical icons skipped in `vela_app.bin`).
3. **Lossless native re-encoding**: Re-encodes genuinely updated icons into `o65m`'s native format (`LV_IMAGE_COMPRESS_RLE` `method=1` when the stock `o65m` entry was compressed, or uncompressed `flags=0x0000` when stock was raw) and round-trip verifies every single payload with `egmi_res_tool.decode_lvgl_v9_i8_any`.
   - Zero re-quantization, zero scaling distortion, 100% compatible with stock `o65m` LVGL v9 and `egmi_res_tool.py` (`--uncompress-hot-ui` / `--uncompress-widgets`).

---

## 3. Verified Asset Portability Matrix (`q65` vs `o65m`)

| Target Partition / Bundle | Source in `q65` | Verified Action | Verified Result |
| --- | --- | --- | --- |
| `vela_app.bin` (EGMI `.res`) | `app/<mod>/`, `health/<mod>/`, `system/<mod>/` | Per-module BKDR-1313 match (exact + aspect-safe cross-dim) + phase-mapped health animations (`oxygen` 26, `heartrate` 22, `pressure` 30) + 102 renamed assets (Weather/Control Center/Pressure/Find Phone/Remote Camera/Activities) | **1,130** updated assets across **46** `.res` packs (`517` exact + `427` scaled + `28` oxygen + `52` HR/stress anim + `102` renamed + `4` launcher; `335` identical skipped), **`-7,389,184` B** saved (`90,072,064` / `97,461,248` B) |
| `vela_system.bin` (WhatsApp + Drain) | `system/whatsapp/*.bin`, `system/drain/drain_1..154.bin` | Exact-path WhatsApp lossless LZ4->raw + 154->249 phase-mapped HyperOS 4 water-ejection animation (`240×208`) | **100 / 100** WhatsApp icons + **249 / 249** drain frames, **`-1,318,912` B** saved (`71,005,184` / `72,324,096` B) |
| `vela_misc.bin` (Certs/TZ/Courses) | `misc/ssl/curl/ca-certificates.crt`, `misc/zoneinfo/*`, `misc/run_course/*` | Selective in-place update; **preserves** `spec/spec_config.json`, `sport/*`, and all `o65m`/`grasslte` audio | **1** CA bundle + **93** `zoneinfo` + **10** `run_course` updated, **`-22,528` B** delta (`19,000,320` / `19,022,848` B) |
| `vela_font.bin` | `font/MiSans-*-All.ttf` | **Skipped (keep `grasslte`)** | `q65` ships older `MiSans v2.000`; hybrid builds keep `grasslte` **`MiSans v4.009`** (`24,379,392` B, `-8.49` MB saved) |
| Standalone Watchfaces | `watchface/1209174*/resource.bin` + `watchface/aod/1209174*/resource.bin` | Extract for sideloading (`--extract-watchfaces`) | **9** native `432 × 514` (`5aa53412`) main watchfaces + **6** AOD watchfaces |
| Standalone QuickApps | `quickapp/*.rpk` | Extract for testing (`--extract-rpks`) | **6** updated `.rpk` packages (WeChat RTOS `1.1.0`, SmartHome `1.0.7`, BaiduMap `3.9`, NetEase `1.0.55`, Ximalaya `8.1.1`, Baicizhan `1.0.11`) |

### Top Updated EGMI Modules (`506` total icons)
- `sports.res`: 172 icons
- `breath.res`: 91 icons
- `media.res`: 28 icons
- `car_control.res`: 27 icons
- `settings.res`: 25 icons
- `nfccard.res`: 24 icons
- `weather.res`: 23 icons
- `fusion_center.res`: 18 icons
- `mijia.res`: 13 icons
- `common.res`: 11 icons
- `womenhealth.res`: 11 icons
- `activities.res`: 8 icons
- `phone.res`: 6 icons
- `control_center.res`: 5 icons
- `remote_camera.res`: 5 icons

---

## 4. Layering Order in Hybrid Builds (`grasslte` + `q65`)

`scripts/build_hybrid_private.py` layers `grasslte` and `q65` in a deterministic order so neither clobbers the other:

1. **`port_hyperos4_assets.py` (`grasslte`)**:
   - `vela_misc.bin` <- 16 remastered HyperOS 4 system sounds
   - `vela_font.bin` <- `MiSans v4.009` + `SportVF` + `MiClockCondensed`
   - `vela_system.bin` <- 57-frame 464×464 HyperOS 4 charging animation
2. **`port_q65_assets.py` (`q65`, `--in-place-bins-dir`)**:
   - `vela_app.bin` <- 506 native `432 × 514` HyperOS 4 EGMI icons (lossless LZ4->RLE/raw) + 4 scaled `q65` HyperOS 4 launcher icons (`launcher.res/vitality_scale.bin` 96×96 & `activities.res/launcher.bin` 144×144 for Activities, `launcher.res/vitality.bin` 96×96 & `vitality.res/vitality_app.bin` 144×144 for Vitality, from `112×112`)
   - `vela_system.bin` <- 100 native WhatsApp icons overlaid on top of `grasslte` charging animation
   - `vela_misc.bin` <- `ca-certificates.crt` + 93 `zoneinfo` + 10 `run_course` overlaid on top of `grasslte` sounds
3. **`egmi_res_tool.py patch-icons` (`grasslte` + zero-CPU-decompression)**:
   - Overlays 49 `grasslte` launcher icons (passing `--skip-app-res activities.res` when `--q65` is enabled so `q65`'s `activities` and `vitality` icons are preserved)
   - Applies `--uncompress-hot-ui` (66 icons for `hybrid-os4` / `hybrid-private`, final `vela_app.bin` = `96,090,112` B) or `--externalize-res breath.res --uncompress-widgets` (829 icons for `hybrid-dangerous`, final `vela_app.bin` = `92,539,904` B), automatically uncompressing the newly ported `q65` hot-UI/widget icons as well.

---

## 5. Usage

```bash
# Standalone q65 extraction + partition patching
python3 scripts/port_q65_assets.py \
  --q65 .cache/hyperos4_q65/q65_fw.bin \
  --o65m 3.110.078.zip \
  --out-dir out_q65 \
  --patch-egmi --patch-whatsapp --patch-misc \
  --extract-watchfaces out_q65/watchfaces \
  --extract-rpks out_q65/rpks

# Combined grasslte + q65 hybrid OTA build (auto-downloads missing caches)
python3 scripts/build_hybrid_private.py \
  --private-zip out/3.110.078_o65m_hrv_debloat_canopus_gnss_mod-private.zip \
  --grasslte .cache/hyperos4_mcu/mcu_res_ota.zip \
  --q65 .cache/hyperos4_q65/q65_fw.bin \
  --output out/3.110.078_o65m_hrv_debloat_canopus_gnss_mod-hybrid-private.zip \
  --no-externalize-breath
```
