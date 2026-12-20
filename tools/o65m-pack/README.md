# `o65m-pack`

High-performance Rust replacement for `scripts/patch_o65m_3110078.py` and `scripts/patch_quickapp_romfs.py` (REDMI Watch 5 eSIM `o65m`, FW `3.110.078`).

## Why Rust?
- **Zero-copy ZIP repacking** (`zip::ZipWriter::raw_copy_file`): all 30 untouched OTA entries (~360 MB uncompressed / ~162 MB compressed) are copied verbatim without decompression or re-compression.
- **Deduplicated parallel `build-all`** (`rayon` + SIMD-accelerated `zlib-rs`): reads `3.110.078.zip` once, patches & compresses each unique `vela_ap.bin`, `vela_sensor.bin`, and `vela_quickapp.bin` blob once in parallel, then assembles and verifies the three HyperOS 4 base ZIPs concurrently.
- **100% byte-for-byte identical** to the Python reference scripts (which remain in `scripts/` as reference/fallback).

## Build & Test
```bash
cargo test --release --manifest-path tools/o65m-pack/Cargo.toml
cargo build --release --manifest-path tools/o65m-pack/Cargo.toml
```

## Usage

### Single-variant AP / Sensor patch
```bash
tools/o65m-pack/target/release/o65m-pack patch-ap 3.110.078.zip \
  --all --no-hr-broadcast --enable-canopus --fix-gnss-altitude --fix-gnss-epo \
  -o out/3.110.078_mod.zip
```

### Single-variant `/quickapp` ROMFS debloat & injection
```bash
tools/o65m-pack/target/release/o65m-pack patch-romfs out/3.110.078_mod.zip \
  --debloat \
  --inject hrv_quickapp/dist/com.hrv.o65m.release.*.rpk \
  --inject-canopus-supervisor canopus/canopus_supervisor.elf \
  --inject-canopus-icon canopus/manager_icon.bin \
  --inject-canopus-init out/cpc_boot_init.wasm \
  -o out/3.110.078_final.zip
```

### Parallel three-variant CI build (`build-all`)
```bash
tools/o65m-pack/target/release/o65m-pack build-all 3.110.078.zip \
  -o out \
  --rpk hrv_quickapp/dist/com.hrv.o65m.release.*.rpk \
  --ui-boost out/ui_boost.wasm \
  --hrv-daemon out/hrv_daemon.wasm \
  --canopus-supervisor canopus/canopus_supervisor.elf \
  --canopus-icon canopus/manager_icon.bin \
  --canopus-init out/cpc_boot_init.wasm \
  --store-bridge out/canopus_store_bridge.wasm
```
