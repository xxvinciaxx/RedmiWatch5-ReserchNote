use anyhow::{anyhow, bail, Context, Result};
use std::collections::{HashMap, HashSet};
use std::fs::{self, File};
use std::io::{BufWriter, Cursor, Read, Write};
use std::path::Path;
use zip::write::SimpleFileOptions;
use zip::{CompressionMethod, ZipArchive, ZipWriter};

/// A single modified entry pre-compressed once into an in-memory 1-entry ZIP.
/// Multiple output OTA ZIPs can raw-copy this entry in parallel with zero re-compression.
#[derive(Debug, Clone)]
pub struct PrecompressedEntry {
    pub name: String,
    pub zip_bytes: Vec<u8>,
}

impl PrecompressedEntry {
    pub fn compress(name: impl Into<String>, data: &[u8]) -> Result<Self> {
        let name = name.into();
        let mut cursor = Cursor::new(Vec::with_capacity(data.len() / 2));
        {
            let mut zw = ZipWriter::new(&mut cursor);
            let options = SimpleFileOptions::default()
                .compression_method(CompressionMethod::Deflated);
            zw.start_file(&name, options)?;
            zw.write_all(data)?;
            zw.finish()?;
        }
        Ok(Self {
            name,
            zip_bytes: cursor.into_inner(),
        })
    }
}

pub fn read_zip_entry(zip_path: &Path, entry_name: &str) -> Result<Vec<u8>> {
    let f = File::open(zip_path)
        .with_context(|| format!("Failed to open ZIP: {}", zip_path.display()))?;
    let mut za = ZipArchive::new(f)?;
    let mut entry = za
        .by_name(entry_name)
        .map_err(|_| anyhow!("{entry_name} not found in {}", zip_path.display()))?;
    let mut buf = Vec::with_capacity(entry.size() as usize);
    entry.read_to_end(&mut buf)?;
    Ok(buf)
}

pub fn is_zip_file(path: &Path) -> bool {
    let Ok(f) = File::open(path) else {
        return false;
    };
    ZipArchive::new(f).is_ok()
}

/// Repack `input_zip` to `output_zip` using zero-copy `raw_copy_file` for every
/// untouched entry and every pre-compressed replacement entry.
pub fn write_repacked_zip(
    input_zip: &Path,
    output_zip: &Path,
    replacements: &HashMap<String, &PrecompressedEntry>,
) -> Result<usize> {
    if let Some(parent) = output_zip.parent() {
        if !parent.as_os_str().is_empty() {
            fs::create_dir_all(parent)?;
        }
    }

    let tmp_out = output_zip.with_extension("zip.tmp");
    let res = (|| -> Result<usize> {
        let fin = File::open(input_zip)
            .with_context(|| format!("Failed to open {}", input_zip.display()))?;
        let mut zin = ZipArchive::new(fin)?;
        let total = zin.len();

        let fout = File::create(&tmp_out)
            .with_context(|| format!("Failed to create {}", tmp_out.display()))?;
        let buf_writer = BufWriter::with_capacity(2 * 1024 * 1024, fout);
        let mut zout = ZipWriter::new(buf_writer);

        for i in 0..total {
            let entry_raw = zin.by_index_raw(i)?;
            let name = entry_raw.name().to_string();
            if let Some(rep) = replacements.get(&name) {
                drop(entry_raw);
                let mut rep_za = ZipArchive::new(Cursor::new(&rep.zip_bytes))?;
                let rep_raw = rep_za.by_index_raw(0)?;
                zout.raw_copy_file(rep_raw)?;
            } else {
                zout.raw_copy_file(entry_raw)?;
            }
        }

        let mut writer = zout.finish()?;
        writer.flush()?;
        Ok(total)
    })();

    match res {
        Ok(total) => {
            fs::rename(&tmp_out, output_zip)?;
            Ok(total)
        }
        Err(e) => {
            let _ = fs::remove_file(&tmp_out);
            Err(e)
        }
    }
}

/// Fast central-directory verification: confirms entry set is identical, all
/// untouched entries have identical uncompressed size & CRC32, and all target
/// entries were updated.
pub fn verify_output_zip(
    orig_zip: &Path,
    out_zip: &Path,
    expected_diffs: &[&str],
    require_same_size_for: &[&str],
) -> Result<()> {
    let targets: HashSet<&str> = expected_diffs.iter().copied().collect();
    let same_size_targets: HashSet<&str> = require_same_size_for.iter().copied().collect();

    let mut za = ZipArchive::new(File::open(orig_zip)?)?;
    let mut zb = ZipArchive::new(File::open(out_zip)?)?;

    let mut infos_a: HashMap<String, (u64, u32)> = HashMap::with_capacity(za.len());
    for i in 0..za.len() {
        let f = za.by_index_raw(i)?;
        infos_a.insert(f.name().to_string(), (f.size(), f.crc32()));
    }

    let mut infos_b: HashMap<String, (u64, u32)> = HashMap::with_capacity(zb.len());
    for i in 0..zb.len() {
        let f = zb.by_index_raw(i)?;
        infos_b.insert(f.name().to_string(), (f.size(), f.crc32()));
    }

    if infos_a.len() != infos_b.len() || infos_a.keys().any(|k| !infos_b.contains_key(k)) {
        bail!("Output zip entry set differs from input zip");
    }

    let mut diffs = HashSet::new();
    for (name, (size_a, crc_a)) in &infos_a {
        let (size_b, crc_b) = infos_b[name];
        if targets.contains(name.as_str()) {
            if same_size_targets.contains(name.as_str()) && size_b != *size_a {
                bail!("{name} size changed: {size_a} -> {size_b}");
            }
            if crc_b == *crc_a && size_b == *size_a {
                bail!("{name} CRC and size did not change (no patches applied?)");
            }
            diffs.insert(name.as_str());
        } else if size_b != *size_a || crc_b != *crc_a {
            bail!(
                "Non-target file modified: {name} (size {size_a}->{size_b}, crc {crc_a:08x}->{crc_b:08x})"
            );
        }
    }

    if diffs != targets {
        bail!("Unexpected diff list: {diffs:?} (expected {targets:?})");
    }
    Ok(())
}
