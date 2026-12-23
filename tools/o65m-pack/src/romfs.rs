use anyhow::{anyhow, bail, Result};
use serde::Serialize;
use serde_json::{Map, Value};
use std::collections::{HashMap, HashSet};
use sha2::{Digest, Sha256};
use std::fs;
use std::io::Cursor;
use std::path::{Path, PathBuf};
use zip::ZipArchive;

pub const ROMFS_MAGIC: &[u8; 8] = b"-rom1fs-";
pub const STOCK_QUICKAPP_MAX_SIZE: usize = 9_304_064; // 0x8DF800
pub const DATA_ALIGN: usize = 512;
pub const IMAGE_PAD_ALIGN: usize = 1024;

pub const DEFAULT_DEBLOAT_PACKAGES: &[&str] = &[
    "com.application.vela.woodenfish",
    "com.application.TheBookOfAnswers",
    "com.application.watch.24count",
    "com.application.watch.fistPower",
    "com.application.watch.foodg",
    "com.application.N67.MemoryCard",
    "com.xiaomi.vela.dadishu",
    "com.vela.minigame.2048",
    "com.vela.minigame.colorblock",
    "com.vela.game.bridge",
    "com.bcz.watch",
    "com.ximalaya.wearsmart",
    "com.netease.vela",
    "com.watch.qq.vela",
    "com.umetrip.hlzhmiWatchN62",
    "cn.ticktick.task",
    "com.calendar.vela.wnlxiaomi",
];

pub const AGGRESSIVE_KEEP_PACKAGES: &[&str] = &["com.vela.calculator"];

#[inline]
pub fn align_up(val: usize, alignment: usize) -> usize {
    (val + alignment - 1) & !(alignment - 1)
}

pub fn romfs_word_sum(data: &[u8]) -> Result<u32> {
    if data.len() % 4 != 0 {
        bail!("Checksum input length {} is not a multiple of 4", data.len());
    }
    let mut sum: u32 = 0;
    for chunk in data.chunks_exact(4) {
        let w = u32::from_be_bytes([chunk[0], chunk[1], chunk[2], chunk[3]]);
        sum = sum.wrapping_add(w);
    }
    Ok(sum)
}

pub fn romfs_compute_checksum(data_with_zero_csum: &[u8]) -> Result<u32> {
    Ok(0u32.wrapping_sub(romfs_word_sum(data_with_zero_csum)?))
}

#[derive(Debug, Clone)]
pub enum RomfsEntry {
    File(RomfsFile),
    Dir(RomfsDir),
}

impl RomfsEntry {
    pub fn name(&self) -> &str {
        match self {
            RomfsEntry::File(f) => &f.name,
            RomfsEntry::Dir(d) => &d.name,
        }
    }
}

#[derive(Debug, Clone)]
pub struct RomfsFile {
    pub name: String,
    pub data: Vec<u8>,
    pub executable: bool,
}

#[derive(Debug, Clone)]
pub struct RomfsDir {
    pub name: String,
    pub entries: Vec<RomfsEntry>,
    pub executable: bool,
}

impl RomfsDir {
    pub fn new(name: impl Into<String>) -> Self {
        Self {
            name: name.into(),
            entries: Vec::new(),
            executable: true,
        }
    }

    pub fn get_file(&self, name: &str) -> Option<&RomfsFile> {
        self.entries.iter().find_map(|e| match e {
            RomfsEntry::File(f) if f.name == name => Some(f),
            _ => None,
        })
    }

    pub fn get_file_mut(&mut self, name: &str) -> Option<&mut RomfsFile> {
        self.entries.iter_mut().find_map(|e| match e {
            RomfsEntry::File(f) if f.name == name => Some(f),
            _ => None,
        })
    }

    pub fn get_dir_mut(&mut self, name: &str) -> Option<&mut RomfsDir> {
        self.entries.iter_mut().find_map(|e| match e {
            RomfsEntry::Dir(d) if d.name == name => Some(d),
            _ => None,
        })
    }

    pub fn set_file(&mut self, name: &str, data: Vec<u8>, executable: bool) {
        if let Some(f) = self.get_file_mut(name) {
            f.data = data;
            f.executable = executable;
            return;
        }
        self.entries.push(RomfsEntry::File(RomfsFile {
            name: name.to_string(),
            data,
            executable,
        }));
    }

    pub fn remove_entry(&mut self, name: &str) -> bool {
        let before = self.entries.len();
        self.entries.retain(|e| e.name() != name);
        self.entries.len() < before
    }
}

#[derive(Debug, Clone, Default)]
pub struct RomfsStats {
    pub files: usize,
    pub dirs: usize,
    pub unaligned_files: usize,
    pub full_size: usize,
}

#[allow(dead_code)]
#[derive(Debug, Clone)]
pub struct RomfsSummary {
    pub vol_name: String,
    pub image_size: usize,
    pub full_size: usize,
    pub files: usize,
    pub dirs: usize,
    pub app_count: usize,
    pub packages: Vec<String>,
}

fn read_u32_be(buf: &[u8], off: usize) -> Result<u32> {
    if off + 4 > buf.len() {
        bail!("Unexpected EOF reading u32 at 0x{off:x}");
    }
    Ok(u32::from_be_bytes([
        buf[off],
        buf[off + 1],
        buf[off + 2],
        buf[off + 3],
    ]))
}

fn find_nul(buf: &[u8], start: usize) -> Result<usize> {
    buf[start..]
        .iter()
        .position(|&b| b == 0)
        .map(|p| start + p)
        .ok_or_else(|| anyhow!("Missing NUL terminator starting at 0x{start:x}"))
}

pub fn parse_romfs(buf: &[u8], verify_checksums: bool) -> Result<(String, RomfsDir, RomfsStats)> {
    if buf.len() < 32 || &buf[..8] != ROMFS_MAGIC {
        bail!("Invalid ROMFS magic (expected b'-rom1fs-')");
    }

    let full_size = read_u32_be(buf, 8)? as usize;
    if full_size > buf.len() || full_size < 32 {
        bail!(
            "Invalid ROMFS full_size={} for buffer len={}",
            full_size,
            buf.len()
        );
    }

    if verify_checksums {
        let sb_len = 512.min(full_size);
        if romfs_word_sum(&buf[..sb_len])? != 0 {
            bail!("ROMFS superblock checksum failed");
        }
    }

    let vol_end = find_nul(buf, 16)?;
    let vol_name = std::str::from_utf8(&buf[16..vol_end])?.to_string();
    let root_off = align_up(vol_end + 1, 16);

    let mut stats = RomfsStats {
        full_size,
        ..Default::default()
    };

    fn read_dir(
        buf: &[u8],
        mut pos: usize,
        dir_name: &str,
        verify_checksums: bool,
        stats: &mut RomfsStats,
    ) -> Result<RomfsDir> {
        let mut d = RomfsDir::new(dir_name);
        let mut seen = HashSet::new();
        while pos != 0 {
            if !seen.insert(pos) {
                bail!("Cycle detected in ROMFS directory at 0x{pos:x}");
            }
            let next_hdr = read_u32_be(buf, pos)?;
            let spec = read_u32_be(buf, pos + 4)? as usize;
            let size = read_u32_be(buf, pos + 8)? as usize;
            let ftype = next_hdr & 7;
            let fexec = ((next_hdr >> 3) & 1) != 0;
            let nxt = (next_hdr & !15) as usize;
            let name_end = find_nul(buf, pos + 16)?;
            let name = std::str::from_utf8(&buf[pos + 16..name_end])?.to_string();
            let data_off = align_up(name_end + 1, 16);

            if verify_checksums && romfs_word_sum(&buf[pos..data_off])? != 0 {
                bail!("ROMFS header checksum failed for {name:?} at 0x{pos:x}");
            }

            if name != "." && name != ".." {
                match ftype {
                    1 => {
                        stats.dirs += 1;
                        let mut sub = read_dir(buf, spec, &name, verify_checksums, stats)?;
                        sub.executable = fexec;
                        d.entries.push(RomfsEntry::Dir(sub));
                    }
                    2 => {
                        stats.files += 1;
                        if data_off % DATA_ALIGN != 0 {
                            stats.unaligned_files += 1;
                        }
                        if data_off + size > buf.len() {
                            bail!("ROMFS file {name:?} extends past end of buffer");
                        }
                        d.entries.push(RomfsEntry::File(RomfsFile {
                            name,
                            data: buf[data_off..data_off + size].to_vec(),
                            executable: fexec,
                        }));
                    }
                    _ => bail!("Unsupported ROMFS node type={ftype} for {name:?}"),
                }
            }
            pos = nxt;
        }
        Ok(d)
    }

    let root = read_dir(buf, root_off, "", verify_checksums, &mut stats)?;
    Ok((vol_name, root, stats))
}

fn name_padded(name: &str) -> Vec<u8> {
    let mut raw = name.as_bytes().to_vec();
    raw.push(0);
    let target = align_up(raw.len(), 16);
    raw.resize(target, 0);
    raw
}

fn header_size(name: &str) -> usize {
    16 + align_up(name.len() + 1, 16)
}

pub fn build_romfs(
    vol_name: &str,
    root: &RomfsDir,
    data_align: usize,
    pad_align: usize,
) -> Result<Vec<u8>> {
    let mut out = Vec::with_capacity(4 * 1024 * 1024);

    // Superblock header (full_size & checksum patched at the end)
    let vol_bytes = name_padded(vol_name);
    out.extend_from_slice(ROMFS_MAGIC);
    out.extend_from_slice(&[0u8; 8]);
    out.extend_from_slice(&vol_bytes);
    let root_off = out.len();

    fn write_node_header(
        out: &mut [u8],
        pos: usize,
        nxt: usize,
        ftype: u32,
        fexec: bool,
        spec: usize,
        size: usize,
        name: &str,
    ) -> Result<()> {
        let name_blk = name_padded(name);
        let next_word = ((nxt as u32) & !15) | (if fexec { 1u32 << 3 } else { 0 }) | (ftype & 7);
        let mut hdr = Vec::with_capacity(16 + name_blk.len());
        hdr.extend_from_slice(&next_word.to_be_bytes());
        hdr.extend_from_slice(&(spec as u32).to_be_bytes());
        hdr.extend_from_slice(&(size as u32).to_be_bytes());
        hdr.extend_from_slice(&0u32.to_be_bytes());
        hdr.extend_from_slice(&name_blk);
        let csum = romfs_compute_checksum(&hdr)?;
        hdr[12..16].copy_from_slice(&csum.to_be_bytes());
        out[pos..pos + hdr.len()].copy_from_slice(&hdr);
        Ok(())
    }

    fn emit_dir(
        out: &mut Vec<u8>,
        d: &RomfsDir,
        self_off: usize,
        parent_off: usize,
        data_align: usize,
    ) -> Result<()> {
        type PrevHdr = (usize, u32, bool, usize, usize, String);
        let link_previous = |out: &mut Vec<u8>,
                             prev: &mut Option<PrevHdr>,
                             next_pos: usize|
         -> Result<()> {
            if let Some((p_pos, p_type, p_exec, p_spec, p_size, p_name)) = prev.take() {
                write_node_header(out, p_pos, next_pos, p_type, p_exec, p_spec, p_size, &p_name)?;
            }
            Ok(())
        };

        // '.' entry
        let dot_pos = out.len();
        debug_assert_eq!(dot_pos, self_off);
        out.resize(out.len() + header_size("."), 0);
        let mut prev_hdr_info: Option<PrevHdr> =
            Some((dot_pos, 1, true, self_off, 0, ".".to_string()));

        // '..' entry (type=0 hardlink to parent dir)
        let dotdot_pos = out.len();
        link_previous(out, &mut prev_hdr_info, dotdot_pos)?;
        out.resize(out.len() + header_size(".."), 0);
        prev_hdr_info = Some((dotdot_pos, 0, false, parent_off, 0, "..".to_string()));

        for entry in &d.entries {
            match entry {
                RomfsEntry::File(f) => {
                    let hdr_len = header_size(&f.name);
                    let cur = out.len();
                    let target_data = align_up(cur + hdr_len, data_align);
                    let target_hdr = target_data - hdr_len;
                    if target_hdr > cur {
                        out.resize(target_hdr, 0);
                    }
                    let f_pos = out.len();
                    link_previous(out, &mut prev_hdr_info, f_pos)?;
                    out.resize(out.len() + hdr_len, 0);
                    debug_assert_eq!(out.len(), target_data);
                    out.extend_from_slice(&f.data);
                    let rem = align_up(out.len(), 16) - out.len();
                    if rem > 0 {
                        out.resize(out.len() + rem, 0);
                    }
                    prev_hdr_info = Some((f_pos, 2, f.executable, 0, f.data.len(), f.name.clone()));
                }
                RomfsEntry::Dir(sub) => {
                    let d_pos = out.len();
                    link_previous(out, &mut prev_hdr_info, d_pos)?;
                    out.resize(out.len() + header_size(&sub.name), 0);
                    let sub_start = out.len();
                    emit_dir(out, sub, sub_start, self_off, data_align)?;
                    prev_hdr_info = Some((d_pos, 1, sub.executable, sub_start, 0, sub.name.clone()));
                }
            }
        }

        link_previous(out, &mut prev_hdr_info, 0)?;
        Ok(())
    }

    emit_dir(&mut out, root, root_off, root_off, data_align)?;
    let full_size = out.len();

    out[8..12].copy_from_slice(&(full_size as u32).to_be_bytes());
    out[12..16].copy_from_slice(&0u32.to_be_bytes());
    let sb_len = 512.min(full_size);
    let sb_csum = romfs_compute_checksum(&out[..sb_len])?;
    out[12..16].copy_from_slice(&sb_csum.to_be_bytes());

    let padded_len = align_up(full_size, pad_align);
    if padded_len > out.len() {
        out.resize(padded_len, 0);
    }

    Ok(out)
}

fn to_python_pretty_json(val: &Value) -> Result<Vec<u8>> {
    let mut buf = Vec::new();
    let formatter = serde_json::ser::PrettyFormatter::with_indent(b"    ");
    let mut ser = serde_json::Serializer::with_formatter(&mut buf, formatter);
    val.serialize(&mut ser)?;
    buf.push(b'\n');
    Ok(buf)
}

pub fn read_rpk_manifest(rpk_bytes: &[u8], filename: &str) -> Result<Value> {
    let mut zf = ZipArchive::new(Cursor::new(rpk_bytes))?;
    let mut manifest_file = zf
        .by_name("manifest.json")
        .map_err(|_| anyhow!("{filename} does not contain manifest.json"))?;
    let mut raw = String::new();
    std::io::Read::read_to_string(&mut manifest_file, &mut raw)?;
    let manifest: Value = serde_json::from_str(&raw)?;
    for key in ["package", "versionName", "versionCode"] {
        if manifest.get(key).is_none() {
            bail!("{filename} manifest.json missing required key {key:?}");
        }
    }
    Ok(manifest)
}

pub fn load_rpk_info(root: &RomfsDir) -> Result<Value> {
    let f = root
        .get_file("rpk_info.json")
        .ok_or_else(|| anyhow!("rpk_info.json not found in ROMFS root"))?;
    Ok(serde_json::from_slice(&f.data)?)
}

pub fn verify_quickapp_romfs(buf: &[u8], max_size: usize) -> Result<RomfsSummary> {
    if buf.len() > max_size {
        bail!(
            "Generated vela_quickapp.bin ({} B) exceeds stock ceiling ({max_size} B)",
            buf.len()
        );
    }
    let (vol_name, root, stats) = parse_romfs(buf, true)?;
    if stats.unaligned_files != 0 {
        bail!(
            "Found {} non-512B-aligned files in ROMFS",
            stats.unaligned_files
        );
    }

    let info = load_rpk_info(&root)?;
    let app_list = info
        .get("appList")
        .and_then(|v| v.as_array())
        .ok_or_else(|| anyhow!("rpk_info.json missing 'appList' array"))?;

    let root_files: HashMap<&str, &RomfsFile> = root
        .entries
        .iter()
        .filter_map(|e| match e {
            RomfsEntry::File(f) => Some((f.name.as_str(), f)),
            _ => None,
        })
        .collect();

    let mut seen_pkgs = HashSet::new();
    let mut packages = Vec::with_capacity(app_list.len());
    for item in app_list {
        let fname = item["fileName"]
            .as_str()
            .ok_or_else(|| anyhow!("rpk_info.json item missing fileName"))?;
        let pkg = item["package"]
            .as_str()
            .ok_or_else(|| anyhow!("rpk_info.json item missing package"))?;
        if !seen_pkgs.insert(pkg.to_string()) {
            bail!("Duplicate package in rpk_info.json: {pkg}");
        }
        let rf = root_files
            .get(fname)
            .ok_or_else(|| anyhow!("rpk_info.json references missing file: {fname}"))?;
        let manifest = read_rpk_manifest(&rf.data, fname)?;
        let m_pkg = manifest["package"].as_str().unwrap_or("");
        if m_pkg != pkg {
            bail!("Package mismatch for {fname}: rpk_info={pkg:?} vs manifest={m_pkg:?}");
        }
        packages.push(pkg.to_string());
    }

    Ok(RomfsSummary {
        vol_name,
        image_size: buf.len(),
        full_size: stats.full_size,
        files: stats.files,
        dirs: stats.dirs,
        app_count: app_list.len(),
        packages,
    })
}

pub fn compute_rom_rev(payloads: &[(&str, &[u8])]) -> Vec<u8> {
    let mut hasher = Sha256::new();
    for (name, data) in payloads {
        hasher.update(name.as_bytes());
        hasher.update(b"\0");
        hasher.update((data.len() as u64).to_le_bytes());
        hasher.update(data);
    }
    let digest = hasher.finalize();
    let mut rev = hex::encode(&digest[..8]);
    rev.push('\n');
    rev.into_bytes()
}

pub fn format_fw_version(tag: &str, variant: Option<&str>) -> Vec<u8> {
    let mut out = format!("tag={}\n", tag.trim());
    if let Some(v) = variant {
        let vt = v.trim();
        if !vt.is_empty() {
            out.push_str(&format!("variant={vt}\n"));
        }
    }
    out.into_bytes()
}

pub fn build_u_sh(
    has_ui_boost: bool,
    has_canopus: bool,
    has_canopus_icon: bool,
    has_canopus_i18n: bool,
    has_canopus_init: bool,
    has_hrv_daemon: bool,
    has_store_bridge: bool,
) -> Vec<u8> {
    if has_ui_boost && !has_canopus && !has_hrv_daemon && !has_store_bridge {
        return b"sleep 12\niwasm --interp --heap-size=16384 /quickapp/ui_boost.wasm &\n".to_vec();
    }

    let mut lines: Vec<&str> = Vec::new();
    if has_hrv_daemon {
        lines.extend_from_slice(&[
            "echo 1 > /tmp/.hrv_started",
            "if [ -f /data/quickapp/files/com.hrv.o65m/hrv_daemon.wasm ]; then",
            "  mv /data/quickapp/files/com.hrv.o65m/hrv_daemon.wasm /data/quickapp/files/com.hrv.o65m/hrv_daemon.wasm.bak",
            "fi",
        ]);
    }
    if has_canopus {
        lines.push("echo 1 > /tmp/.canopus_started");
    }
    if has_store_bridge {
        lines.push("echo 1 > /tmp/.store_bridge_started");
    }

    // Phase 1 (t=12s/15s): Wait for /data & system services to settle before touching strike files
    if has_ui_boost {
        lines.push("sleep 12");
    } else {
        lines.push("sleep 15");
    }

    // Global 3-strike bootloop circuit breaker (NuttX NSH <= 2 nested ifs):
    // 4 consecutive crashes/watchdogs before t=90s trip Safe Mode on boot #5,
    // giving Canopus's own 3-strike Safe Mode priority before disabling Supervisor.
    lines.extend_from_slice(&[
        "if [ -f /tmp/.u_safe_mode ]; then",
        "  rm /tmp/.u_safe_mode",
        "fi",
        "if [ -f /tmp/.u_hrv_ran ]; then",
        "  rm /tmp/.u_hrv_ran",
        "fi",
        "if [ -f /data/.boot_s4 ]; then",
        "  echo 1 > /tmp/.u_safe_mode",
        "  echo \"bootloop detected (5 strikes): all third-party mods disabled for this boot\" > /data/safe_mode.log",
        "fi",
        "if [ -f /data/.boot_s3 ]; then",
        "  echo 1 > /data/.boot_s4",
        "fi",
        "if [ -f /data/.boot_s2 ]; then",
        "  echo 1 > /data/.boot_s3",
        "fi",
        "if [ -f /data/.boot_s1 ]; then",
        "  echo 1 > /data/.boot_s2",
        "fi",
        "echo 1 > /data/.boot_s1",
    ]);

    if has_ui_boost {
        lines.extend_from_slice(&[
            "if [ ! -f /tmp/.u_safe_mode ]; then",
            "  if [ ! -f /data/no_uiboost ]; then",
            "    iwasm --interp --heap-size=16384 /quickapp/ui_boost.wasm &",
            "  fi",
            "fi",
            "sleep 3",
        ]);
    }

    // First-boot OTA revision sync (NuttX NSH <= 2 nested ifs):
    // When /quickapp/.rom_rev differs from /data/.rom_rev (fresh flash or slim/ddelta OTA),
    // purge stale /data hot-overrides and icon cache once so new ROMFS payloads take effect,
    // while preserving developer /data overrides across normal reboots on the same firmware.
    lines.extend_from_slice(&[
        "if [ -f /tmp/.u_rom_sync ]; then",
        "  rm /tmp/.u_rom_sync",
        "fi",
        "if cmp /quickapp/.rom_rev /data/.rom_rev > /dev/null; then",
        "  echo 0 > /tmp/.u_rom_ok",
        "else",
        "  echo 1 > /tmp/.u_rom_sync",
        "fi",
        "if [ -f /tmp/.u_rom_sync ]; then",
        "  if [ -f /data/canopus/supervisor.elf ]; then",
        "    rm /data/canopus/supervisor.elf",
        "  fi",
        "  if [ -f /data/canopus/cpc_boot_init.wasm ]; then",
        "    rm /data/canopus/cpc_boot_init.wasm",
        "  fi",
        "  if [ -f /data/canopus/canopus_store_bridge.wasm ]; then",
        "    rm /data/canopus/canopus_store_bridge.wasm",
        "  fi",
        "  if [ -f /data/canopus/manager_icon.bin ]; then",
        "    rm /data/canopus/manager_icon.bin",
        "  fi",
        "  if [ -f /data/canopus/i18n.bin ]; then",
        "    rm /data/canopus/i18n.bin",
        "  fi",
        "  if [ -f /data/hrv/hrv_daemon.override.wasm ]; then",
        "    rm /data/hrv/hrv_daemon.override.wasm",
        "  fi",
        "  if [ -f /data/quickapp/files/com.hrv.o65m/hrv_daemon.override.wasm ]; then",
        "    rm /data/quickapp/files/com.hrv.o65m/hrv_daemon.override.wasm",
        "  fi",
        "  cp /quickapp/.rom_rev /data/.rom_rev",
        "  rm /tmp/.u_rom_sync",
        "fi",
    ]);

    // Phase 2 (t=15s): Load Canopus core so launcher/modules are ready right away
    if has_canopus {
        lines.extend_from_slice(&[
            "if [ ! -d /data/canopus ]; then",
            "  mkdir /data/canopus",
            "fi",
            "if [ ! -d /data/canopus/inbox ]; then",
            "  mkdir /data/canopus/inbox",
            "fi",
        ]);

        if has_canopus_icon {
            lines.extend_from_slice(&[
                "if [ ! -f /data/canopus/manager_icon.bin ]; then",
                "  cp /quickapp/manager_icon.bin /data/canopus/manager_icon.bin",
                "fi",
            ]);
        }

        if has_canopus_i18n {
            lines.extend_from_slice(&[
                "if [ ! -f /data/canopus/i18n.bin ]; then",
                "  cp /quickapp/canopus_i18n.bin /data/canopus/i18n.bin",
                "fi",
            ]);
        }

        lines.extend_from_slice(&[
            "if [ -f /tmp/.u_canopus_go ]; then",
            "  rm /tmp/.u_canopus_go",
            "fi",
            "if [ ! -f /tmp/.u_safe_mode ]; then",
            "  if [ ! -f /data/no_canopus ]; then",
            "    echo 1 > /tmp/.u_canopus_go",
            "  fi",
            "fi",
            "if [ -f /tmp/.u_canopus_go ]; then",
            "  if [ -f /data/canopus/.loading ]; then",
            "    echo \"canopus: previous boot crashed during load, skipping once and clearing lock\" > /data/canopus/boot.log",
            "    rm /data/canopus/.loading",
            "    rm /tmp/.u_canopus_go",
            "  fi",
            "fi",
            "if [ -f /tmp/.u_canopus_go ]; then",
            "  echo 1 > /data/canopus/.loading",
            "  echo \"canopus: boot start\" > /data/canopus/boot.log",
            "  if [ -f /data/canopus/supervisor.elf ]; then",
            "    insmod /data/canopus/supervisor.elf canopus_supervisor >> /data/canopus/boot.log",
            "  else",
            "    insmod /quickapp/canopus_supervisor.elf canopus_supervisor >> /data/canopus/boot.log",
            "  fi",
        ]);

        if has_canopus_init {
            lines.extend_from_slice(&[
                "  if [ -f /data/canopus/cpc_boot_init.wasm ]; then",
                "    iwasm --interp --heap-size=16384 /data/canopus/cpc_boot_init.wasm >> /data/canopus/boot.log",
                "  else",
                "    iwasm --interp --heap-size=16384 /quickapp/cpc_boot_init.wasm >> /data/canopus/boot.log",
                "  fi",
            ]);
        } else {
            lines.extend_from_slice(&[
                "  if [ -f /data/canopus/cpc_boot_init.wasm ]; then",
                "    iwasm --interp --heap-size=16384 /data/canopus/cpc_boot_init.wasm >> /data/canopus/boot.log",
                "  fi",
            ]);
        }

        lines.extend_from_slice(&[
            "  rm /data/canopus/.loading",
            "  rm /tmp/.u_canopus_go",
            "fi",
        ]);
    }

    // Phase 3 (t=45s): Stagger non-critical background WASM daemons by +30s
    // so users always have a 45-second rescue window (OronBox/RPK/debug bridge) after boot.
    if has_hrv_daemon || has_store_bridge {
        lines.push("sleep 30");
    }

    if has_hrv_daemon {
        lines.extend_from_slice(&[
            "if [ ! -d /data/hrv ]; then",
            "  mkdir /data/hrv",
            "fi",
            "if [ ! -f /data/hrv/hrv_history.jsonl ]; then",
            "  if [ -f /data/quickapp/files/com.hrv.o65m/hrv_history.jsonl ]; then",
            "    cp /data/quickapp/files/com.hrv.o65m/hrv_history.jsonl /data/hrv/hrv_history.jsonl",
            "  fi",
            "fi",
            "if [ ! -f /data/hrv/hrv_sync_target.txt ]; then",
            "  if [ -f /data/quickapp/files/com.hrv.o65m/hrv_sync_target.txt ]; then",
            "    cp /data/quickapp/files/com.hrv.o65m/hrv_sync_target.txt /data/hrv/hrv_sync_target.txt",
            "  fi",
            "fi",
            "if [ ! -f /data/hrv/hrv_sync_ts.txt ]; then",
            "  if [ -f /data/quickapp/files/com.hrv.o65m/hrv_sync_ts.txt ]; then",
            "    cp /data/quickapp/files/com.hrv.o65m/hrv_sync_ts.txt /data/hrv/hrv_sync_ts.txt",
            "  fi",
            "fi",
            "if [ -f /tmp/.u_hrv_go ]; then",
            "  rm /tmp/.u_hrv_go",
            "fi",
            "if [ ! -f /tmp/.u_safe_mode ]; then",
            "  if [ ! -f /data/no_hrv ]; then",
            "    echo 1 > /tmp/.u_hrv_go",
            "  fi",
            "fi",
            "if [ -f /tmp/.u_hrv_go ]; then",
            "  if [ -f /data/hrv/.hrv_loading ]; then",
            "    rm /data/hrv/.hrv_loading",
            "    rm /tmp/.u_hrv_go",
            "  fi",
            "fi",
            "if [ -f /tmp/.u_hrv_go ]; then",
            "  echo 1 > /data/hrv/.hrv_loading",
            "  echo 1 > /tmp/.u_hrv_ran",
            "  if [ -f /data/hrv/hrv_daemon.override.wasm ]; then",
            "    iwasm --interp --heap-size=65536 /data/hrv/hrv_daemon.override.wasm > /dev/null &",
            "  else",
            "    iwasm --interp --heap-size=65536 /quickapp/hrv_daemon.wasm > /dev/null &",
            "  fi",
            "  rm /tmp/.u_hrv_go",
            "fi",
        ]);
    }

    if has_store_bridge {
        lines.extend_from_slice(&[
            "if [ -f /tmp/.u_store_go ]; then",
            "  rm /tmp/.u_store_go",
            "fi",
            "if [ ! -f /tmp/.u_safe_mode ]; then",
            "  if [ ! -f /data/no_canopus_store ]; then",
            "    echo 1 > /tmp/.u_store_go",
            "  fi",
            "fi",
            "if [ -f /tmp/.u_store_go ]; then",
            "  if [ -f /data/canopus/canopus_store_bridge.wasm ]; then",
            "    iwasm --interp --heap-size=16384 /data/canopus/canopus_store_bridge.wasm >> /data/canopus/boot.log &",
            "  else",
            "    iwasm --interp --heap-size=16384 /quickapp/canopus_store_bridge.wasm >> /data/canopus/boot.log &",
            "  fi",
            "  rm /tmp/.u_store_go",
            "fi",
        ]);
    }

    // Phase 4 (t=90s normal / t=55s safe mode): Clear strike markers after surviving healthy uptime
    lines.extend_from_slice(&[
        "if [ -f /tmp/.u_safe_mode ]; then",
        "  sleep 10",
        "else",
        "  sleep 45",
        "fi",
        "if [ -f /tmp/.u_hrv_ran ]; then",
        "  if [ -f /data/hrv/.hrv_loading ]; then",
        "    rm /data/hrv/.hrv_loading",
        "  fi",
        "  rm /tmp/.u_hrv_ran",
        "fi",
        "if [ -f /data/.boot_s1 ]; then",
        "  rm /data/.boot_s1",
        "fi",
        "if [ -f /data/.boot_s2 ]; then",
        "  rm /data/.boot_s2",
        "fi",
        "if [ -f /data/.boot_s3 ]; then",
        "  rm /data/.boot_s3",
        "fi",
        "if [ -f /data/.boot_s4 ]; then",
        "  rm /data/.boot_s4",
        "fi",
    ]);

    let mut s = lines.join("\n");
    s.push('\n');
    s.into_bytes()
}

#[derive(Debug, Clone)]
pub struct RomfsTransformOptions {
    pub debloat: bool,
    pub debloat_aggressive: bool,
    pub remove_targets: Vec<String>,
    pub keep_targets: Vec<String>,
    pub inject_paths: Vec<PathBuf>,
    pub ui_boost_wasm_path: Option<PathBuf>,
    pub hrv_daemon_wasm_path: Option<PathBuf>,
    pub canopus_supervisor_path: Option<PathBuf>,
    pub canopus_icon_path: Option<PathBuf>,
    pub canopus_i18n_path: Option<PathBuf>,
    pub canopus_init_wasm_path: Option<PathBuf>,
    pub canopus_store_bridge_wasm_path: Option<PathBuf>,
    pub fw_tag: Option<String>,
    pub fw_variant: Option<String>,
    pub prune_orphans: bool,
}

impl Default for RomfsTransformOptions {
    fn default() -> Self {
        Self {
            debloat: false,
            debloat_aggressive: false,
            remove_targets: Vec::new(),
            keep_targets: Vec::new(),
            inject_paths: Vec::new(),
            ui_boost_wasm_path: None,
            hrv_daemon_wasm_path: None,
            canopus_supervisor_path: None,
            canopus_icon_path: None,
            canopus_i18n_path: None,
            canopus_init_wasm_path: None,
            canopus_store_bridge_wasm_path: None,
            fw_tag: None,
            fw_variant: None,
            prune_orphans: true,
        }
    }
}

pub fn transform_quickapp_romfs(
    qa_bytes: &[u8],
    opts: &RomfsTransformOptions,
) -> Result<(Vec<u8>, Vec<String>)> {
    let (vol_name, mut root, _) = parse_romfs(qa_bytes, true)?;
    let info = load_rpk_info(&root)?;
    let mut app_list: Vec<Value> = info
        .get("appList")
        .and_then(|v| v.as_array())
        .cloned()
        .unwrap_or_default();
    let mut notes = Vec::new();

    let mut remove_set: HashSet<String> = opts.remove_targets.iter().cloned().collect();
    let keep_set: HashSet<String> = opts.keep_targets.iter().cloned().collect();

    if opts.debloat_aggressive {
        let agg_keep: HashSet<&str> = AGGRESSIVE_KEEP_PACKAGES.iter().copied().collect();
        for item in &app_list {
            if let Some(pkg) = item["package"].as_str() {
                if !agg_keep.contains(pkg) {
                    remove_set.insert(pkg.to_string());
                }
            }
        }
    } else if opts.debloat {
        for &pkg in DEFAULT_DEBLOAT_PACKAGES {
            remove_set.insert(pkg.to_string());
        }
    }

    for k in &keep_set {
        remove_set.remove(k);
    }

    // 1. Remove targeted apps from appList and root
    let mut kept_apps = Vec::with_capacity(app_list.len());
    for item in app_list {
        let pkg = item["package"].as_str().unwrap_or("").to_string();
        let fname = item["fileName"].as_str().unwrap_or("").to_string();
        if (remove_set.contains(&pkg) || remove_set.contains(&fname))
            && (!keep_set.contains(&pkg) && !keep_set.contains(&fname))
        {
            root.remove_entry(&fname);
            notes.push(format!("  - Removed stock app: {pkg} ({fname})"));
        } else {
            kept_apps.push(item);
        }
    }
    app_list = kept_apps;

    // 2. Prune orphaned .rpk files not referenced by rpk_info.json
    if opts.prune_orphans {
        let active_fnames: HashSet<String> = app_list
            .iter()
            .filter_map(|a| a["fileName"].as_str().map(String::from))
            .collect();
        let orphans: Vec<(String, usize)> = root
            .entries
            .iter()
            .filter_map(|e| match e {
                RomfsEntry::File(f)
                    if f.name.ends_with(".rpk") && !active_fnames.contains(&f.name) =>
                {
                    Some((f.name.clone(), f.data.len()))
                }
                _ => None,
            })
            .collect();
        for (name, len) in orphans {
            root.remove_entry(&name);
            notes.push(format!("  - Pruned orphaned RPK: {name} ({len} B)"));
        }
    }

    // 3. Clean up framework-patches for removed packages (e.g., WeChat)
    let remaining_pkgs: HashSet<String> = app_list
        .iter()
        .filter_map(|a| a["package"].as_str().map(String::from))
        .collect();
    let mut remove_fp_dir = false;
    if let Some(fp_dir) = root.get_dir_mut("framework-patches") {
        let cfg_bytes = fp_dir.get_file("config.json").map(|f| f.data.clone());
        if let Some(raw_cfg) = cfg_bytes {
            let mut fp_cfg: Map<String, Value> = serde_json::from_slice(&raw_cfg)?;
            let mut changed_fp = false;
            let keys: Vec<String> = fp_cfg.keys().cloned().collect();
            for pkg in keys {
                if !remaining_pkgs.contains(&pkg) {
                    if let Some(file_map) = fp_cfg[&pkg].get("file_list").and_then(|v| v.as_object())
                    {
                        let mut subdirs = HashSet::new();
                        for v in file_map.values() {
                            if let Some(s) = v.as_str() {
                                let trimmed = s.trim_matches('/');
                                if !trimmed.is_empty() {
                                    subdirs.insert(trimmed.to_string());
                                }
                            }
                        }
                        for sd in subdirs {
                            if fp_dir.remove_entry(&sd) {
                                notes.push(format!(
                                    "  - Removed unused framework-patches/{sd}/ for {pkg}"
                                ));
                            }
                        }
                    }
                    fp_cfg.remove(&pkg);
                    changed_fp = true;
                }
            }
            if changed_fp {
                if fp_cfg.is_empty() {
                    remove_fp_dir = true;
                } else if let Some(cfg_file) = fp_dir.get_file_mut("config.json") {
                    cfg_file.data = to_python_pretty_json(&Value::Object(fp_cfg))?;
                }
            }
        }
    }
    if remove_fp_dir {
        root.remove_entry("framework-patches");
        notes.push("  - Removed empty framework-patches/ directory".to_string());
    }

    // 4. Inject custom RPKs
    for rpk_path in &opts.inject_paths {
        let rpk_data = fs::read(rpk_path)?;
        let fname = rpk_path
            .file_name()
            .and_then(|s| s.to_str())
            .ok_or_else(|| anyhow!("Invalid RPK path: {}", rpk_path.display()))?
            .to_string();
        let manifest = read_rpk_manifest(&rpk_data, &fname)?;
        let pkg = manifest["package"]
            .as_str()
            .ok_or_else(|| anyhow!("manifest.json package is not a string"))?
            .to_string();
        let ver_name = match &manifest["versionName"] {
            Value::String(s) => s.clone(),
            other => other.to_string(),
        };
        let ver_code: i64 = match &manifest["versionCode"] {
            Value::Number(n) => n
                .as_i64()
                .ok_or_else(|| anyhow!("manifest.json versionCode is not an integer"))?,
            Value::String(s) => s.parse()?,
            _ => bail!("manifest.json versionCode invalid"),
        };

        // Replace any existing entry with the same package name
        let mut to_remove_files = Vec::new();
        app_list.retain(|existing| {
            if existing["package"].as_str() == Some(pkg.as_str()) {
                if let Some(ex_fname) = existing["fileName"].as_str() {
                    if ex_fname != fname {
                        to_remove_files.push(ex_fname.to_string());
                    }
                }
                false
            } else {
                true
            }
        });
        for old_f in to_remove_files {
            root.remove_entry(&old_f);
        }

        let rpk_len = rpk_data.len();
        root.set_file(&fname, rpk_data, false);
        let mut entry = Map::new();
        entry.insert("fileName".to_string(), Value::String(fname.clone()));
        entry.insert("package".to_string(), Value::String(pkg.clone()));
        entry.insert("versionName".to_string(), Value::String(ver_name.clone()));
        entry.insert("versionCode".to_string(), Value::from(ver_code));
        app_list.push(Value::Object(entry));
        notes.push(format!(
            "  + Injected custom RPK: {pkg} v{ver_name} (code {ver_code}, {rpk_len} B) as {fname}"
        ));
    }

    // 5. Embed offline dynamic UI boost and/or Canopus Supervisor into /quickapp/
    if (opts.canopus_icon_path.is_some()
        || opts.canopus_i18n_path.is_some()
        || opts.canopus_init_wasm_path.is_some()
        || opts.canopus_store_bridge_wasm_path.is_some())
        && opts.canopus_supervisor_path.is_none()
    {
        bail!("Canopus icon/init requires canopus_supervisor_path");
    }

    if let Some(ref wasm_path) = opts.ui_boost_wasm_path {
        let wasm_data = fs::read(wasm_path)?;
        if wasm_data.len() < 8 || &wasm_data[..4] != b"\x00asm" {
            bail!(
                "Invalid WASM module (missing \\x00asm header): {}",
                wasm_path.display()
            );
        }
        let len = wasm_data.len();
        root.set_file("ui_boost.wasm", wasm_data, false);
        notes.push(format!(
            "  + Embedded UI Boost daemon: /quickapp/ui_boost.wasm ({len} B)"
        ));
    }

    if let Some(ref hrv_path) = opts.hrv_daemon_wasm_path {
        let hrv_data = fs::read(hrv_path)?;
        if hrv_data.len() < 8 || &hrv_data[..4] != b"\x00asm" {
            bail!(
                "Invalid WASM module (missing \\x00asm header): {}",
                hrv_path.display()
            );
        }
        let len = hrv_data.len();
        root.set_file("hrv_daemon.wasm", hrv_data, false);
        notes.push(format!(
            "  + Embedded HRV daemon: /quickapp/hrv_daemon.wasm ({len} B)"
        ));
    }

    if let Some(ref sup_path) = opts.canopus_supervisor_path {
        let sup_data = fs::read(sup_path)?;
        if sup_data.len() < 52 || &sup_data[..4] != b"\x7fELF" {
            bail!(
                "Invalid ELF module (missing \\x7fELF header): {}",
                sup_path.display()
            );
        }
        let len = sup_data.len();
        root.set_file("canopus_supervisor.elf", sup_data, false);
        notes.push(format!(
            "  + Embedded Canopus Supervisor: /quickapp/canopus_supervisor.elf ({len} B)"
        ));

        if let Some(ref icon_path) = opts.canopus_icon_path {
            let icon_data = fs::read(icon_path)?;
            if icon_data.len() < 12 || icon_data[0] != 0x19 {
                bail!(
                    "Invalid LVGL v9 image header (magic != 0x19): {}",
                    icon_path.display()
                );
            }
            let len = icon_data.len();
            root.set_file("manager_icon.bin", icon_data, false);
            notes.push(format!(
                "  + Embedded Canopus icon: /quickapp/manager_icon.bin ({len} B)"
            ));
        }

        if let Some(ref i18n_path) = opts.canopus_i18n_path {
            let i18n_data = fs::read(i18n_path)?;
            if i18n_data.len() < 12 || &i18n_data[..4] != b"CI18" {
                bail!(
                    "Invalid Canopus i18n pack header (magic != CI18): {}",
                    i18n_path.display()
                );
            }
            let len = i18n_data.len();
            root.set_file("canopus_i18n.bin", i18n_data, false);
            notes.push(format!(
                "  + Embedded Canopus i18n pack: /quickapp/canopus_i18n.bin ({len} B)"
            ));
        }

        if let Some(ref init_path) = opts.canopus_init_wasm_path {
            let init_wasm = fs::read(init_path)?;
            if init_wasm.len() < 8 || &init_wasm[..4] != b"\x00asm" {
                bail!(
                    "Invalid WASM module (missing \\x00asm header): {}",
                    init_path.display()
                );
            }
            let len = init_wasm.len();
            root.set_file("cpc_boot_init.wasm", init_wasm, false);
            notes.push(format!(
                "  + Embedded Canopus boot init: /quickapp/cpc_boot_init.wasm ({len} B)"
            ));
        }

        if let Some(ref bridge_path) = opts.canopus_store_bridge_wasm_path {
            let bridge_wasm = fs::read(bridge_path)?;
            if bridge_wasm.len() < 8 || &bridge_wasm[..4] != b"\x00asm" {
                bail!(
                    "Invalid WASM module (missing \\x00asm header): {}",
                    bridge_path.display()
                );
            }
            let len = bridge_wasm.len();
            root.set_file("canopus_store_bridge.wasm", bridge_wasm, false);
            notes.push(format!(
                "  + Embedded Canopus store bridge: /quickapp/canopus_store_bridge.wasm ({len} B)"
            ));
        }
    }

    if opts.ui_boost_wasm_path.is_some()
        || opts.hrv_daemon_wasm_path.is_some()
        || opts.canopus_supervisor_path.is_some()
    {
        let has_full_u_sh = opts.canopus_supervisor_path.is_some()
            || opts.hrv_daemon_wasm_path.is_some()
            || opts.canopus_store_bridge_wasm_path.is_some();
        if has_full_u_sh {
            let mut rev_inputs: Vec<(&str, Vec<u8>)> = Vec::new();
            for name in [
                "ui_boost.wasm",
                "hrv_daemon.wasm",
                "canopus_supervisor.elf",
                "manager_icon.bin",
                "canopus_i18n.bin",
                "cpc_boot_init.wasm",
                "canopus_store_bridge.wasm",
            ] {
                if let Some(f) = root.get_file(name) {
                    rev_inputs.push((name, f.data.clone()));
                }
            }
            let rev_refs: Vec<(&str, &[u8])> = rev_inputs
                .iter()
                .map(|(n, d)| (*n, d.as_slice()))
                .collect();
            let rom_rev = compute_rom_rev(&rev_refs);
            let rev_str = String::from_utf8_lossy(&rom_rev).trim().to_string();
            root.set_file(".rom_rev", rom_rev, false);
            notes.push(format!(
                "  + Embedded ROMFS revision stamp: /quickapp/.rom_rev ({rev_str})"
            ));
        }

        let u_sh = build_u_sh(
            opts.ui_boost_wasm_path.is_some(),
            opts.canopus_supervisor_path.is_some(),
            opts.canopus_icon_path.is_some(),
            opts.canopus_i18n_path.is_some(),
            opts.canopus_init_wasm_path.is_some(),
            opts.hrv_daemon_wasm_path.is_some(),
            opts.canopus_store_bridge_wasm_path.is_some(),
        );
        let len = u_sh.len();
        root.set_file("u.sh", u_sh, true);
        notes.push(format!("  + Generated /quickapp/u.sh ({len} B)"));
    }

    if let Some(ref raw_tag) = opts.fw_tag {
        let tag = raw_tag.trim();
        if !tag.is_empty() {
            let var_opt = opts.fw_variant.as_deref().map(str::trim).filter(|s| !s.is_empty());
            let ver_bytes = format_fw_version(tag, var_opt);
            root.set_file(".fw_version", ver_bytes, false);
            let desc = match var_opt {
                Some(v) => format!("{tag} ({v})"),
                None => tag.to_string(),
            };
            notes.push(format!(
                "  + Embedded firmware version stamp: /quickapp/.fw_version ({desc})"
            ));
        }
    }

    // 6. Update rpk_info.json
    let mut new_info = Map::new();
    new_info.insert("appList".to_string(), Value::Array(app_list));
    let info_bytes = to_python_pretty_json(&Value::Object(new_info))?;
    root.set_file("rpk_info.json", info_bytes, true);

    // 7. Build and verify ROMFS
    let out_bytes = build_romfs(&vol_name, &root, DATA_ALIGN, IMAGE_PAD_ALIGN)?;
    verify_quickapp_romfs(&out_bytes, STOCK_QUICKAPP_MAX_SIZE)?;
    Ok((out_bytes, notes))
}

pub fn extract_romfs_to_dir(qa_bytes: &[u8], dest_dir: &Path) -> Result<usize> {
    let (_, root, _) = parse_romfs(qa_bytes, true)?;
    fs::create_dir_all(dest_dir)?;
    let root_real = fs::canonicalize(dest_dir)?;
    let mut count = 0usize;

    fn dump(d: &RomfsDir, base: &Path, root_real: &Path, count: &mut usize) -> Result<()> {
        fs::create_dir_all(base)?;
        for e in &d.entries {
            let name = e.name();
            if name.is_empty()
                || name == "."
                || name == ".."
                || name.contains('/')
                || name.contains('\\')
            {
                bail!("Unsafe ROMFS entry name: {name:?}");
            }
            let path = base.join(name);
            let parent_real = fs::canonicalize(base)?;
            if !parent_real.starts_with(root_real) {
                bail!("ROMFS entry escapes dest_dir: {name:?}");
            }
            match e {
                RomfsEntry::Dir(sub) => dump(sub, &path, root_real, count)?,
                RomfsEntry::File(f) => {
                    fs::write(&path, &f.data)?;
                    *count += 1;
                }
            }
        }
        Ok(())
    }

    dump(&root, dest_dir, &root_real, &mut count)?;
    Ok(count)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn roundtrip_romfs_alignment_and_checksums() {
        let mut root = RomfsDir::new("");
        root.set_file("rpk_info.json", b"{\"appList\": []}\n".to_vec(), true);
        let mut sub = RomfsDir::new("subdir");
        sub.set_file("hello.txt", b"hello world".to_vec(), false);
        root.entries.push(RomfsEntry::Dir(sub));

        let img = build_romfs("quickapp", &root, DATA_ALIGN, IMAGE_PAD_ALIGN).unwrap();
        assert_eq!(img.len() % IMAGE_PAD_ALIGN, 0);

        let (vol, parsed, stats) = parse_romfs(&img, true).unwrap();
        assert_eq!(vol, "quickapp");
        assert_eq!(stats.files, 2);
        assert_eq!(stats.dirs, 1);
        assert_eq!(stats.unaligned_files, 0);
        assert_eq!(
            parsed.get_file("rpk_info.json").unwrap().data,
            b"{\"appList\": []}\n"
        );
    }

    #[test]
    fn u_sh_variants_match_expected() {
        let ui_only = build_u_sh(true, false, false, false, false, false, false);
        assert_eq!(
            ui_only,
            b"sleep 12\niwasm --interp --heap-size=16384 /quickapp/ui_boost.wasm &\n"
        );
        let canopus_clean = String::from_utf8(build_u_sh(false, true, true, true, true, true, true)).unwrap();
        assert!(canopus_clean.contains("echo 1 > /tmp/.hrv_started\n"));
        assert!(canopus_clean.contains("/quickapp/hrv_daemon.wasm"));
        assert!(canopus_clean.contains("mkdir /data/hrv"));
        assert!(canopus_clean.contains(".hrv_loading"));
        assert!(canopus_clean.contains("/tmp/.u_safe_mode"));
        assert!(canopus_clean.contains("/data/.boot_s4"));
        assert!(canopus_clean.contains("/quickapp/canopus_store_bridge.wasm"));
        assert!(canopus_clean.contains("mkdir /data/canopus/inbox"));
        assert!(canopus_clean.contains("sleep 15\n"));
        assert!(!canopus_clean.contains("ui_boost.wasm"));
        assert!(canopus_clean.contains("manager_icon.bin"));
        assert!(canopus_clean.contains("/quickapp/canopus_i18n.bin /data/canopus/i18n.bin"));
        assert!(canopus_clean.contains("rm /data/canopus/i18n.bin"));
        assert!(canopus_clean.contains("cpc_boot_init.wasm"));
        assert!(canopus_clean.contains("if cmp /quickapp/.rom_rev /data/.rom_rev > /dev/null; then"));
        assert!(canopus_clean.contains("rm /data/canopus/supervisor.elf"));
        assert!(canopus_clean.contains("rm /data/canopus/cpc_boot_init.wasm"));
        assert!(canopus_clean.contains("rm /data/canopus/canopus_store_bridge.wasm"));
        assert!(canopus_clean.contains("rm /data/canopus/manager_icon.bin"));
        assert!(canopus_clean.contains("rm /data/quickapp/files/com.hrv.o65m/hrv_daemon.override.wasm"));
        assert!(canopus_clean.contains("cp /quickapp/.rom_rev /data/.rom_rev"));

        // Verify NuttX NSH max if nesting depth <= 2
        let mut depth = 0i32;
        let mut max_depth = 0i32;
        for line in canopus_clean.lines() {
            let trimmed = line.trim();
            if trimmed.starts_with("if ") {
                depth += 1;
                max_depth = max_depth.max(depth);
            } else if trimmed == "fi" {
                depth -= 1;
            }
        }
        assert_eq!(depth, 0);
        assert!(max_depth <= 2, "NSH if nesting depth {max_depth} exceeds 2");

        // Verify compute_rom_rev determinism and sensitivity
        let r1 = compute_rom_rev(&[("canopus_supervisor.elf", b"v1")]);
        let r2 = compute_rom_rev(&[("canopus_supervisor.elf", b"v2")]);
        assert_eq!(r1.len(), 17);
        assert!(r1.ends_with(b"\n"));
        assert_ne!(r1, r2);
    }

    #[test]
    fn fw_version_stamp_is_deterministic_and_independent_of_rom_rev() {
        assert_eq!(
            format_fw_version(" v2.1.10 ", Some(" os4_private ")),
            b"tag=v2.1.10\nvariant=os4_private\n"
        );
        assert_eq!(format_fw_version("v2.1.10", None), b"tag=v2.1.10\n");
        assert_eq!(format_fw_version("v2.1.10", Some("   ")), b"tag=v2.1.10\n");

        let mut root = RomfsDir {
            name: String::new(),
            executable: true,
            entries: vec![RomfsEntry::File(RomfsFile {
                name: "rpk_info.json".to_string(),
                data: b"{\n    \"appList\": []\n}\n".to_vec(),
                executable: true,
            })],
        };
        let rev_before = compute_rom_rev(&[("canopus_supervisor.elf", b"sup")]);
        root.set_file(".rom_rev", rev_before.clone(), false);
        let base_img = build_romfs("quickapp", &root, DATA_ALIGN, IMAGE_PAD_ALIGN).unwrap();

        let opts = RomfsTransformOptions {
            fw_tag: Some("v2.1.10".to_string()),
            fw_variant: Some("os4".to_string()),
            prune_orphans: false,
            ..Default::default()
        };
        let (out1, _) = transform_quickapp_romfs(&base_img, &opts).unwrap();
        let (out2, _) = transform_quickapp_romfs(&out1, &opts).unwrap();
        assert_eq!(out1, out2);

        let (_, parsed_root, _) = parse_romfs(&out1, true).unwrap();
        assert_eq!(
            parsed_root.get_file(".fw_version").unwrap().data,
            b"tag=v2.1.10\nvariant=os4\n"
        );
        assert_eq!(parsed_root.get_file(".rom_rev").unwrap().data, rev_before);
    }
}
