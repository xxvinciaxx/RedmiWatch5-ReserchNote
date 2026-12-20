mod ap_patch;
mod romfs;
mod zip_pack;

use anyhow::{bail, Context, Result};
use ap_patch::{
    apply_ap_patches, apply_ap_patches_unchecked, apply_sensor_patches,
    apply_sensor_patches_unchecked, sha256_hex, verify_stock_ap, verify_stock_sensor,
    ApPatchOptions, EXPECTED_AP_SHA256, EXPECTED_SENSOR_SHA256,
};
use clap::{Args, Parser, Subcommand};
use rayon::prelude::*;
use romfs::{
    extract_romfs_to_dir, load_rpk_info, parse_romfs, transform_quickapp_romfs,
    verify_quickapp_romfs, RomfsEntry, RomfsTransformOptions, STOCK_QUICKAPP_MAX_SIZE,
};
use std::collections::HashMap;
use std::fs;
use std::path::{Path, PathBuf};
use std::time::Instant;
use zip_pack::{is_zip_file, read_zip_entry, verify_output_zip, write_repacked_zip, PrecompressedEntry};

#[derive(Parser)]
#[command(
    name = "o65m-pack",
    version,
    about = "High-performance Rust firmware patcher, ROMFS repacker, and zero-copy OTA ZIP builder for REDMI Watch 5 eSIM (o65m, FW 3.110.078)"
)]
struct Cli {
    #[command(subcommand)]
    command: Commands,
}

#[derive(Subcommand)]
enum Commands {
    /// Patch vela_ap.bin (and optionally vela_sensor.bin) inside a stock 3.110.078.zip
    PatchAp(PatchApArgs),
    /// Debloat, inject RPK/WASM/Canopus, list, or extract vela_quickapp.bin (standalone or inside OTA zip)
    PatchRomfs(PatchRomfsArgs),
    /// Build all 8 CI firmware release variants in parallel from a single stock 3.110.078.zip
    BuildAll(BuildAllArgs),
}

#[derive(Args)]
struct PatchApArgs {
    /// Path to stock 3.110.078.zip
    input_zip: PathBuf,
    /// Path to output patched OTA .zip
    #[arg(short, long)]
    output: Option<PathBuf>,
    /// Verify checksums/bytes and print planned patches without writing output
    #[arg(long)]
    dry_run: bool,
    #[arg(long)]
    quickapp_limit: bool,
    #[arg(long)]
    watchface_limit: bool,
    #[arg(long)]
    space_limit: bool,
    #[arg(long)]
    hr_broadcast_top: bool,
    #[arg(long)]
    hr_broadcast_direct: bool,
    #[arg(long)]
    ppg_via_humidity: bool,
    #[arg(long)]
    qapp_bg_keepalive: bool,
    #[arg(long)]
    wf_compass_hr_broadcast: bool,
    #[arg(long)]
    hr_broadcast_bg: bool,
    #[arg(long)]
    wf_compass_ride_hr: bool,
    #[arg(long)]
    ui_snappy: bool,
    #[arg(long)]
    ui_poll_8ms: bool,
    #[arg(long)]
    ft_cache_255k: bool,
    #[arg(long)]
    disable_tileview_opa: bool,
    #[arg(long)]
    ios_quickapp_keep: bool,
    #[arg(long)]
    qapp_bg_timers: bool,
    #[arg(long)]
    disable_onetrack: bool,
    #[arg(long)]
    disable_telemetry: bool,
    #[arg(long)]
    disable_ril_trace: bool,
    #[arg(long)]
    disable_modem: bool,
    #[arg(long)]
    enable_boot_hook: bool,
    #[arg(long)]
    enable_ui_boost: bool,
    #[arg(long)]
    enable_canopus: bool,
    #[arg(long)]
    fix_gnss_altitude: bool,
    #[arg(long)]
    fix_gnss_epo: bool,
    #[arg(long)]
    fix_wamr_multi_instance: bool,
    #[arg(long)]
    all: bool,
    #[arg(long)]
    all_with_space: bool,
    #[arg(long)]
    no_hr_broadcast: bool,
}

#[derive(Args)]
struct PatchRomfsArgs {
    /// Path to stock/modded firmware .zip OR standalone vela_quickapp.bin
    input: PathBuf,
    /// Output .zip (if input is .zip) or .bin (if input is .bin)
    #[arg(short, long)]
    output: Option<PathBuf>,
    /// List QuickApps inside vela_quickapp.bin and exit
    #[arg(long)]
    list: bool,
    /// Extract all files from vela_quickapp.bin to DIR and exit
    #[arg(long, value_name = "DIR")]
    extract: Option<PathBuf>,
    /// Remove bloat mini-games/media apps + orphaned RPKs
    #[arg(long)]
    debloat: bool,
    /// Remove all stock QuickApps except Calculator (plus --keep / --inject)
    #[arg(long)]
    debloat_aggressive: bool,
    /// Remove package name or .rpk filename (repeatable)
    #[arg(long)]
    remove: Vec<String>,
    /// Keep package name or .rpk filename (overrides debloat, repeatable)
    #[arg(long)]
    keep: Vec<String>,
    /// Inject custom .rpk into /quickapp (repeatable)
    #[arg(long)]
    inject: Vec<PathBuf>,
    /// Embed ui_boost.wasm + launcher u.sh into /quickapp
    #[arg(long, value_name = "WASM")]
    inject_ui_boost: Option<PathBuf>,
    /// Embed hrv_daemon.wasm into /quickapp and auto-launch via /quickapp/u.sh
    #[arg(long, value_name = "WASM")]
    inject_hrv_daemon: Option<PathBuf>,
    /// Embed canopus_supervisor.elf into /quickapp and auto-load via /quickapp/u.sh
    #[arg(long, value_name = "ELF")]
    inject_canopus_supervisor: Option<PathBuf>,
    /// Embed manager_icon.bin into /quickapp
    #[arg(long, value_name = "BIN")]
    inject_canopus_icon: Option<PathBuf>,
    /// Embed cpc_boot_init.wasm into /quickapp
    #[arg(long, value_name = "WASM")]
    inject_canopus_init: Option<PathBuf>,
    /// Embed canopus_store_bridge.wasm into /quickapp and auto-launch via /quickapp/u.sh
    #[arg(long, value_name = "WASM")]
    inject_canopus_store_bridge: Option<PathBuf>,
    /// Keep orphaned .rpk files not in rpk_info.json
    #[arg(long)]
    no_prune_orphans: bool,
    /// Build and verify in memory without writing output
    #[arg(long)]
    dry_run: bool,
}

#[derive(Args)]
struct BuildAllArgs {
    /// Path to stock 3.110.078.zip
    input_zip: PathBuf,
    /// Output directory where all 8 modded firmware .zip files will be written
    #[arg(short, long)]
    out_dir: PathBuf,
    /// Path to built HRV QuickApp .rpk
    #[arg(long)]
    rpk: PathBuf,
    /// Path to ui_boost.wasm
    #[arg(long)]
    ui_boost: PathBuf,
    /// Path to hrv_daemon.wasm (pre-baked ONLY into debug-hook & private variants)
    #[arg(long)]
    hrv_daemon: Option<PathBuf>,
    /// Path to canopus_supervisor.elf
    #[arg(long)]
    canopus_supervisor: PathBuf,
    /// Path to manager_icon.bin
    #[arg(long)]
    canopus_icon: PathBuf,
    /// Path to cpc_boot_init.wasm
    #[arg(long)]
    canopus_init: PathBuf,
    /// Path to canopus_store_bridge.wasm (pre-baked into /quickapp/ on all Canopus variants)
    #[arg(long)]
    store_bridge: Option<PathBuf>,
}

fn resolve_ap_options(a: &PatchApArgs) -> Result<ApPatchOptions> {
    let mut opts = if a.all || a.all_with_space {
        ApPatchOptions::preset_all()
    } else {
        ApPatchOptions::default()
    };

    if a.all_with_space {
        opts.space_limit = true;
    }
    if a.quickapp_limit {
        opts.quickapp_limit = true;
    }
    if a.watchface_limit {
        opts.watchface_limit = true;
    }
    if a.space_limit {
        opts.space_limit = true;
    }
    if a.hr_broadcast_top {
        opts.hr_broadcast_top = true;
    }
    if a.hr_broadcast_direct {
        opts.hr_broadcast_direct = true;
    }
    if a.ppg_via_humidity {
        opts.ppg_via_humidity = true;
    }
    if a.qapp_bg_keepalive {
        opts.qapp_bg_keepalive = true;
    }
    if a.wf_compass_hr_broadcast {
        opts.wf_compass_hr_broadcast = true;
    }
    if a.hr_broadcast_bg {
        opts.hr_broadcast_bg = true;
    }
    if a.wf_compass_ride_hr {
        opts.wf_compass_ride_hr = true;
    }
    if a.ui_snappy {
        opts.ui_snappy = true;
    }
    if a.ui_poll_8ms {
        opts.ui_poll_8ms = true;
    }
    if a.ft_cache_255k {
        opts.ft_cache_255k = true;
    }
    if a.disable_tileview_opa {
        opts.disable_tileview_opa = true;
    }
    if a.ios_quickapp_keep {
        opts.ios_quickapp_keep = true;
    }
    if a.qapp_bg_timers {
        opts.qapp_bg_timers = true;
    }
    if a.disable_onetrack {
        opts.disable_onetrack = true;
    }
    if a.disable_telemetry {
        opts.disable_telemetry = true;
    }
    if a.disable_ril_trace {
        opts.disable_ril_trace = true;
    }
    if a.disable_modem {
        opts.disable_modem = true;
    }
    if a.enable_boot_hook {
        opts.enable_boot_hook = true;
    }
    if a.enable_ui_boost {
        opts.enable_ui_boost = true;
    }
    if a.enable_canopus {
        opts.enable_canopus = true;
    }
    if a.fix_gnss_altitude {
        opts.fix_gnss_altitude = true;
    }
    if a.fix_gnss_epo {
        opts.fix_gnss_epo = true;
    }
    if a.fix_wamr_multi_instance {
        opts.fix_wamr_multi_instance = true;
    }
    if a.no_hr_broadcast {
        opts.disable_hr_broadcast();
    }

    if !opts.any_selected() {
        bail!("No patch options selected (specify --all or individual flags)");
    }
    Ok(opts)
}

fn same_path(a: &Path, b: &Path) -> bool {
    let ca = fs::canonicalize(a).ok();
    let cb = fs::canonicalize(b).ok();
    match (ca, cb) {
        (Some(x), Some(y)) => x == y,
        _ => a == b,
    }
}

fn cmd_patch_ap(args: PatchApArgs) -> Result<()> {
    let t0 = Instant::now();
    let opts = resolve_ap_options(&args)?;

    if !args.dry_run && args.output.is_none() {
        bail!("-o/--output is required unless --dry-run is specified");
    }
    if let Some(ref out) = args.output {
        if same_path(&args.input_zip, out) {
            bail!("Refusing to overwrite input zip in place; choose a different -o path");
        }
    }
    if !args.input_zip.is_file() {
        bail!("Input file not found: {}", args.input_zip.display());
    }

    println!("Input:  {}", args.input_zip.display());

    let mut notes = Vec::new();
    let mut patched_blobs: Vec<(&'static str, Vec<u8>)> = Vec::new();

    if opts.needs_ap() {
        let ap_bytes = read_zip_entry(&args.input_zip, "vela_ap.bin")?;
        let (patched_ap, ap_notes) = apply_ap_patches(&ap_bytes, &opts)?;
        println!(
            "Stock vela_ap.bin:       {} B, sha256={EXPECTED_AP_SHA256} (VERIFIED)",
            ap_bytes.len()
        );
        notes.extend(ap_notes);
        patched_blobs.push(("vela_ap.bin", patched_ap));
    }

    if opts.needs_sensor() {
        let sensor_bytes = read_zip_entry(&args.input_zip, "vela_sensor.bin")?;
        let (patched_sensor, sensor_notes) = apply_sensor_patches(&sensor_bytes, &opts)?;
        println!(
            "Stock vela_sensor.bin:   {} B, sha256={EXPECTED_SENSOR_SHA256} (VERIFIED)",
            sensor_bytes.len()
        );
        notes.extend(sensor_notes);
        patched_blobs.push(("vela_sensor.bin", patched_sensor));
    }

    println!("Applied patches:");
    for n in &notes {
        println!("{n}");
    }
    for (fname, data) in &patched_blobs {
        println!(
            "Patched {:16} {} B, sha256={}",
            fname,
            data.len(),
            sha256_hex(data)
        );
    }

    if args.dry_run {
        println!("Dry-run complete. No output written.");
        return Ok(());
    }

    let out_path = args.output.as_ref().unwrap();
    let compressed: Vec<PrecompressedEntry> = patched_blobs
        .par_iter()
        .map(|(name, data)| PrecompressedEntry::compress(*name, data))
        .collect::<Result<Vec<_>>>()?;

    let mut rep_map: HashMap<String, &PrecompressedEntry> = HashMap::new();
    let mut diff_names: Vec<&str> = Vec::new();
    for entry in &compressed {
        rep_map.insert(entry.name.clone(), entry);
        diff_names.push(entry.name.as_str());
    }

    let total_entries = write_repacked_zip(&args.input_zip, out_path, &rep_map)?;
    verify_output_zip(&args.input_zip, out_path, &diff_names, &diff_names)?;

    let untouched = total_entries - diff_names.len();
    println!(
        "Output: {} (verified: ONLY {} changed, {} other files byte-identical, {:.2}s)",
        out_path.display(),
        diff_names.join(", "),
        untouched,
        t0.elapsed().as_secs_f64()
    );
    Ok(())
}

fn cmd_patch_romfs(args: PatchRomfsArgs) -> Result<()> {
    let t0 = Instant::now();
    if !args.input.is_file() {
        bail!("Input file not found: {}", args.input.display());
    }

    let is_zip = is_zip_file(&args.input);
    let qa_bytes = if is_zip {
        read_zip_entry(&args.input, "vela_quickapp.bin")?
    } else {
        fs::read(&args.input)?
    };

    if args.list {
        let (vol_name, root, stats) = parse_romfs(&qa_bytes, true)?;
        let info = load_rpk_info(&root)?;
        let mut active: HashMap<String, (String, String)> = HashMap::new();
        if let Some(arr) = info.get("appList").and_then(|v| v.as_array()) {
            for a in arr {
                if let (Some(fn_), Some(pkg), Some(ver)) = (
                    a["fileName"].as_str(),
                    a["package"].as_str(),
                    a["versionName"].as_str(),
                ) {
                    active.insert(fn_.to_string(), (pkg.to_string(), ver.to_string()));
                }
            }
        }
        println!(
            "Volume: {:?} | Image: {} B | Files: {} | Active apps: {}",
            vol_name,
            qa_bytes.len(),
            stats.files,
            active.len()
        );
        for e in &root.entries {
            if let RomfsEntry::File(f) = e {
                if f.name.ends_with(".rpk") {
                    if let Some((pkg, ver)) = active.get(&f.name) {
                        println!(
                            "  [ACTIVE] {:38} v{:8} ({:>9} B)  {}",
                            pkg,
                            ver,
                            f.data.len(),
                            f.name
                        );
                    } else {
                        println!(
                            "  [ORPHAN] {:38} {:9} ({:>9} B)  {}",
                            "(not in rpk_info.json)",
                            "",
                            f.data.len(),
                            f.name
                        );
                    }
                }
            }
        }
        return Ok(());
    }

    if let Some(ref dest) = args.extract {
        let n = extract_romfs_to_dir(&qa_bytes, dest)?;
        println!(
            "Extracted {n} files from vela_quickapp.bin -> {}",
            dest.display()
        );
        return Ok(());
    }

    if !(args.debloat
        || args.debloat_aggressive
        || !args.remove.is_empty()
        || !args.inject.is_empty()
        || args.inject_ui_boost.is_some()
        || args.inject_hrv_daemon.is_some()
        || args.inject_canopus_supervisor.is_some()
        || !args.no_prune_orphans)
    {
        bail!("No modification specified");
    }

    if !args.dry_run && args.output.is_none() {
        bail!("-o/--output is required unless --dry-run, --list, or --extract is used");
    }
    if let Some(ref out) = args.output {
        if same_path(&args.input, out) {
            bail!("Refusing to overwrite input file in place; choose a different -o path");
        }
    }

    let opts = RomfsTransformOptions {
        debloat: args.debloat,
        debloat_aggressive: args.debloat_aggressive,
        remove_targets: args.remove,
        keep_targets: args.keep,
        inject_paths: args.inject,
        ui_boost_wasm_path: args.inject_ui_boost,
        hrv_daemon_wasm_path: args.inject_hrv_daemon,
        canopus_supervisor_path: args.inject_canopus_supervisor,
        canopus_icon_path: args.inject_canopus_icon,
        canopus_init_wasm_path: args.inject_canopus_init,
        canopus_store_bridge_wasm_path: args.inject_canopus_store_bridge,
        prune_orphans: !args.no_prune_orphans,
    };

    let (new_qa, notes) = transform_quickapp_romfs(&qa_bytes, &opts)?;
    let summary = verify_quickapp_romfs(&new_qa, STOCK_QUICKAPP_MAX_SIZE)?;
    let saved = qa_bytes.len() as isize - new_qa.len() as isize;

    println!("Input:  {}", args.input.display());
    println!(
        "Stock vela_quickapp.bin:   {} B (sha256={}...)",
        qa_bytes.len(),
        &sha256_hex(&qa_bytes)[..16]
    );
    println!("Changes:");
    for n in &notes {
        println!("{n}");
    }
    println!(
        "Patched vela_quickapp.bin: {} B (saved {} B / {:.2} MB, active apps={}, sha256={}...)",
        new_qa.len(),
        saved,
        saved as f64 / 1024.0 / 1024.0,
        summary.app_count,
        &sha256_hex(&new_qa)[..16]
    );

    if args.dry_run {
        println!("Dry-run verified OK. No output written.");
        return Ok(());
    }

    let out_path = args.output.as_ref().unwrap();
    if is_zip {
        let rep = PrecompressedEntry::compress("vela_quickapp.bin", &new_qa)?;
        let mut rep_map = HashMap::new();
        rep_map.insert("vela_quickapp.bin".to_string(), &rep);
        let total = write_repacked_zip(&args.input, out_path, &rep_map)?;
        verify_output_zip(&args.input, out_path, &["vela_quickapp.bin"], &[])?;
        println!(
            "Output: {} (verified: ONLY vela_quickapp.bin changed, {} other files byte-identical, {:.2}s)",
            out_path.display(),
            total - 1,
            t0.elapsed().as_secs_f64()
        );
    } else {
        if let Some(parent) = out_path.parent() {
            if !parent.as_os_str().is_empty() {
                fs::create_dir_all(parent)?;
            }
        }
        let tmp = out_path.with_extension("bin.tmp");
        fs::write(&tmp, &new_qa)?;
        fs::rename(&tmp, out_path)?;
        println!(
            "Output: {} (verified ROMFS image, {:.2}s)",
            out_path.display(),
            t0.elapsed().as_secs_f64()
        );
    }
    Ok(())
}

#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
enum ApKind {
    DebugNoHr,
    CanopusNoHr,
    CanopusGnssNoHr,
    CanopusCleanNoHr,
    CanopusGnssCleanNoHr,
    CanopusGnssPrivate,
    CanopusGnssDangerous,
}

#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
enum RomfsKind {
    DebloatUiBoostWithHrv,
    DebloatUiBoostCanopusWithHrv,
    StockUiBoostCanopusWithHrv,
    DebloatCanopusCleanWithHrv,
}

struct VariantSpec {
    filename: &'static str,
    ap_kind: ApKind,
    patch_sensor: bool,
    romfs_kind: RomfsKind,
}

fn ap_opts_for(kind: ApKind) -> ApPatchOptions {
    let mut o = ApPatchOptions::preset_all();
    match kind {
        ApKind::DebugNoHr => {
            o.disable_hr_broadcast();
            o.enable_boot_hook = true;
        }
        ApKind::CanopusNoHr => {
            o.disable_hr_broadcast();
            o.enable_boot_hook = true;
            o.enable_canopus = true;
        }
        ApKind::CanopusGnssNoHr => {
            o.disable_hr_broadcast();
            o.enable_boot_hook = true;
            o.enable_canopus = true;
            o.fix_gnss_altitude = true;
            o.fix_gnss_epo = true;
        }
        ApKind::CanopusCleanNoHr => {
            o.disable_hr_broadcast();
            o.disable_ril_trace = false; // keep eSIM RIL tracing untouched on clean builds
            o.enable_canopus = true;
        }
        ApKind::CanopusGnssCleanNoHr => {
            o.disable_hr_broadcast();
            o.disable_ril_trace = false; // keep eSIM RIL tracing untouched on clean builds
            o.enable_canopus = true;
            o.fix_gnss_altitude = true;
            o.fix_gnss_epo = true;
        }
        ApKind::CanopusGnssPrivate => {
            o.enable_boot_hook = true;
            o.enable_canopus = true;
            o.fix_gnss_altitude = true;
            o.fix_gnss_epo = true;
        }
        ApKind::CanopusGnssDangerous => {
            // Experimental aggressive test build (author self-test only):
            // enables 8ms touch poll, 255KB FreeType cache, tileview opa skip,
            // telemetry/power_log/log_uploader removal, and OFONO_RIL_TRACE=0.
            o.enable_boot_hook = true;
            o.enable_canopus = true;
            o.fix_gnss_altitude = true;
            o.fix_gnss_epo = true;
            o.ui_poll_8ms = true;
            o.ft_cache_255k = true;
            o.disable_tileview_opa = true;
            o.disable_telemetry = true;
            o.disable_ril_trace = true;
        }
    }
    o
}

fn cmd_build_all(args: BuildAllArgs) -> Result<()> {
    let t0 = Instant::now();
    fs::create_dir_all(&args.out_dir)
        .with_context(|| format!("Failed to create {}", args.out_dir.display()))?;

    // 1. Read & verify stock blobs once
    let stock_ap = read_zip_entry(&args.input_zip, "vela_ap.bin")?;
    let stock_sensor = read_zip_entry(&args.input_zip, "vela_sensor.bin")?;
    let stock_qa = read_zip_entry(&args.input_zip, "vela_quickapp.bin")?;

    verify_stock_ap(&stock_ap)?;
    verify_stock_sensor(&stock_sensor)?;
    println!(
        "Verified stock inputs ({:.2}s): vela_ap.bin ({} B), vela_sensor.bin ({} B), vela_quickapp.bin ({} B)",
        t0.elapsed().as_secs_f64(),
        stock_ap.len(),
        stock_sensor.len(),
        stock_qa.len()
    );

    // 2. Patch & pre-compress all unique AP, Sensor, and ROMFS blobs in parallel
    let t_patch = Instant::now();

    let ap_kinds = [
        ApKind::DebugNoHr,
        ApKind::CanopusNoHr,
        ApKind::CanopusGnssNoHr,
        ApKind::CanopusCleanNoHr,
        ApKind::CanopusGnssCleanNoHr,
        ApKind::CanopusGnssPrivate,
        ApKind::CanopusGnssDangerous,
    ];

    let romfs_kinds = [
        RomfsKind::DebloatUiBoostWithHrv,
        RomfsKind::DebloatUiBoostCanopusWithHrv,
        RomfsKind::StockUiBoostCanopusWithHrv,
        RomfsKind::DebloatCanopusCleanWithHrv,
    ];

    let ((ap_entries_res, sensor_entry_res), romfs_entries_res) = rayon::join(
        || {
            rayon::join(
                || -> Result<HashMap<ApKind, PrecompressedEntry>> {
                    let pairs: Vec<(ApKind, PrecompressedEntry)> = ap_kinds
                        .par_iter()
                        .map(|&k| {
                            let opts = ap_opts_for(k);
                            let (buf, _) = apply_ap_patches_unchecked(&stock_ap, &opts)?;
                            let entry = PrecompressedEntry::compress("vela_ap.bin", &buf)?;
                            Ok((k, entry))
                        })
                        .collect::<Result<Vec<_>>>()?;
                    Ok(pairs.into_iter().collect())
                },
                || -> Result<PrecompressedEntry> {
                    let mut opts = ApPatchOptions::default();
                    opts.fix_gnss_epo = true;
                    let (buf, _) = apply_sensor_patches_unchecked(&stock_sensor, &opts)?;
                    PrecompressedEntry::compress("vela_sensor.bin", &buf)
                },
            )
        },
        || -> Result<HashMap<RomfsKind, PrecompressedEntry>> {
            let pairs: Vec<(RomfsKind, PrecompressedEntry)> = romfs_kinds
                .par_iter()
                .map(|&rk| {
                    let opts = match rk {
                        RomfsKind::DebloatUiBoostWithHrv => RomfsTransformOptions {
                            debloat: true,
                            inject_paths: vec![args.rpk.clone()],
                            ui_boost_wasm_path: Some(args.ui_boost.clone()),
                            hrv_daemon_wasm_path: args.hrv_daemon.clone(),
                            ..Default::default()
                        },
                        RomfsKind::DebloatUiBoostCanopusWithHrv => RomfsTransformOptions {
                            debloat: true,
                            inject_paths: vec![args.rpk.clone()],
                            ui_boost_wasm_path: Some(args.ui_boost.clone()),
                            hrv_daemon_wasm_path: args.hrv_daemon.clone(),
                            canopus_supervisor_path: Some(args.canopus_supervisor.clone()),
                            canopus_icon_path: Some(args.canopus_icon.clone()),
                            canopus_init_wasm_path: Some(args.canopus_init.clone()),
                            canopus_store_bridge_wasm_path: args.store_bridge.clone(),
                            ..Default::default()
                        },
                        RomfsKind::StockUiBoostCanopusWithHrv => RomfsTransformOptions {
                            debloat: false,
                            inject_paths: vec![args.rpk.clone()],
                            ui_boost_wasm_path: Some(args.ui_boost.clone()),
                            hrv_daemon_wasm_path: args.hrv_daemon.clone(),
                            canopus_supervisor_path: Some(args.canopus_supervisor.clone()),
                            canopus_icon_path: Some(args.canopus_icon.clone()),
                            canopus_init_wasm_path: Some(args.canopus_init.clone()),
                            canopus_store_bridge_wasm_path: args.store_bridge.clone(),
                            ..Default::default()
                        },
                        RomfsKind::DebloatCanopusCleanWithHrv => RomfsTransformOptions {
                            debloat: true,
                            inject_paths: vec![args.rpk.clone()],
                            hrv_daemon_wasm_path: args.hrv_daemon.clone(),
                            canopus_supervisor_path: Some(args.canopus_supervisor.clone()),
                            canopus_icon_path: Some(args.canopus_icon.clone()),
                            canopus_init_wasm_path: Some(args.canopus_init.clone()),
                            canopus_store_bridge_wasm_path: args.store_bridge.clone(),
                            ..Default::default()
                        },
                    };
                    let (buf, _) = transform_quickapp_romfs(&stock_qa, &opts)?;
                    let entry = PrecompressedEntry::compress("vela_quickapp.bin", &buf)?;
                    Ok((rk, entry))
                })
                .collect::<Result<Vec<_>>>()?;
            Ok(pairs.into_iter().collect())
        },
    );

    let ap_entries = ap_entries_res?;
    let sensor_entry = sensor_entry_res?;
    let romfs_entries = romfs_entries_res?;

    println!(
        "Patched & pre-compressed 7 unique AP + 1 Sensor + 4 ROMFS blobs in {:.2}s",
        t_patch.elapsed().as_secs_f64()
    );

    // 3. Assemble & verify all 8 HRV-builtin OTA .zip variants in parallel (non-HRV builds retired)
    let t_pack = Instant::now();
    let variants = [
        VariantSpec {
            filename: "3.110.078_o65m_hrv_debloat_canopus_gnss_clean_mod.zip",
            ap_kind: ApKind::CanopusGnssCleanNoHr,
            patch_sensor: true,
            romfs_kind: RomfsKind::DebloatCanopusCleanWithHrv,
        },
        VariantSpec {
            filename: "3.110.078_o65m_hrv_debloat_canopus_clean_mod.zip",
            ap_kind: ApKind::CanopusCleanNoHr,
            patch_sensor: false,
            romfs_kind: RomfsKind::DebloatCanopusCleanWithHrv,
        },
        VariantSpec {
            filename: "3.110.078_o65m_hrv_debloat_canopus_gnss_mod.zip",
            ap_kind: ApKind::CanopusGnssNoHr,
            patch_sensor: true,
            romfs_kind: RomfsKind::DebloatUiBoostCanopusWithHrv,
        },
        VariantSpec {
            filename: "3.110.078_o65m_hrv_debloat_canopus_mod.zip",
            ap_kind: ApKind::CanopusNoHr,
            patch_sensor: false,
            romfs_kind: RomfsKind::DebloatUiBoostCanopusWithHrv,
        },
        VariantSpec {
            filename: "3.110.078_o65m_hrv_canopus_gnss_mod.zip",
            ap_kind: ApKind::CanopusGnssNoHr,
            patch_sensor: true,
            romfs_kind: RomfsKind::StockUiBoostCanopusWithHrv,
        },
        VariantSpec {
            filename: "3.110.078_o65m_hrv_debloat_debug_mod.zip",
            ap_kind: ApKind::DebugNoHr,
            patch_sensor: false,
            romfs_kind: RomfsKind::DebloatUiBoostWithHrv,
        },
        VariantSpec {
            filename: "3.110.078_o65m_hrv_debloat_canopus_gnss_mod-private.zip",
            ap_kind: ApKind::CanopusGnssPrivate,
            patch_sensor: true,
            romfs_kind: RomfsKind::DebloatUiBoostCanopusWithHrv,
        },
        VariantSpec {
            filename: "3.110.078_o65m_hrv_debloat_canopus_gnss_mod-dangerous-base.zip",
            ap_kind: ApKind::CanopusGnssDangerous,
            patch_sensor: true,
            romfs_kind: RomfsKind::DebloatUiBoostCanopusWithHrv,
        },
    ];

    variants.par_iter().try_for_each(|v| -> Result<()> {
        let out_path = args.out_dir.join(v.filename);
        let mut reps: HashMap<String, &PrecompressedEntry> = HashMap::new();
        let mut diffs: Vec<&str> = vec!["vela_ap.bin"];
        let mut same_size: Vec<&str> = vec!["vela_ap.bin"];

        reps.insert("vela_ap.bin".to_string(), &ap_entries[&v.ap_kind]);
        if v.patch_sensor {
            reps.insert("vela_sensor.bin".to_string(), &sensor_entry);
            diffs.push("vela_sensor.bin");
            same_size.push("vela_sensor.bin");
        }
        reps.insert(
            "vela_quickapp.bin".to_string(),
            &romfs_entries[&v.romfs_kind],
        );
        diffs.push("vela_quickapp.bin");

        write_repacked_zip(&args.input_zip, &out_path, &reps)?;
        verify_output_zip(&args.input_zip, &out_path, &diffs, &same_size)?;
        Ok(())
    })?;

    println!(
        "Built & verified all 8 OTA firmware ZIPs in {:.2}s (total wall-clock: {:.2}s)",
        t_pack.elapsed().as_secs_f64(),
        t0.elapsed().as_secs_f64()
    );
    Ok(())
}

fn main() -> Result<()> {
    let cli = Cli::parse();
    match cli.command {
        Commands::PatchAp(args) => cmd_patch_ap(args),
        Commands::PatchRomfs(args) => cmd_patch_romfs(args),
        Commands::BuildAll(args) => cmd_build_all(args),
    }
}
