//! Wire protocol codec for the watch-side `rec_export` Canopus module.
//!
//! Over CanopusConnect (max 480 B/frame):
//!   Phone -> Watch (TEXT):
//!     PING
//!     LIST [start]
//!     OPEN <filename>
//!     GET <offset> <len>
//!     GETM <offset> <count>   (v1.1.0+ sliding-window burst, up to 6 chunks)
//!     CLOSE
//!     DEL <filename>
//!
//!   Watch -> Phone:
//!     TEXT   "PONG rec_export <ver>"
//!     TEXT   "LIST <total> <start> <returned>\n<idx> <size> [dur_s] <name>\n..."
//!     TEXT   "OK <size> <filename>" | "OK CLOSED" | "OK DEL <filename>" | "ERR <reason>"
//!     BINARY 12B LE header + payload (<= 464B):
//!            [0..1]='R','E'  [2..3]=flags(bit0=EOF)  [4..7]=offset
//!            [8..9]=data_len [10..11]=crc16_ccitt_false

pub const MODULE_ID: &str = "rec_export";
pub const MAX_CHUNK_LEN: u32 = 464;
pub const CHUNK_HDR_SIZE: usize = 12;
pub const FLAG_EOF: u16 = 0x0001;
pub const BURST_WINDOW_CHUNKS: u32 = 6;
pub const REFILL_BATCH_CHUNKS: u32 = 3;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct RecordingEntry {
    pub index: u32,
    pub size: u32,
    pub duration_sec: u32,
    pub name: String,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ListPage {
    pub total: u32,
    pub start: u32,
    pub returned: u32,
    pub entries: Vec<RecordingEntry>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ChunkFrame<'a> {
    pub eof: bool,
    pub offset: u32,
    pub data: &'a [u8],
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum TextResponse {
    Pong { module: String, version: String },
    List(ListPage),
    OkOpen { size: u32, name: String },
    OkClosed,
    OkDeleted { name: String },
    Err(String),
    Unknown(String),
}

pub fn crc16_ccitt_false(data: &[u8]) -> u16 {
    let mut crc: u16 = 0xFFFF;
    for &byte in data {
        crc ^= (byte as u16) << 8;
        for _ in 0..8 {
            if (crc & 0x8000) != 0 {
                crc = (crc << 1) ^ 0x1021;
            } else {
                crc <<= 1;
            }
        }
    }
    crc
}

pub fn supports_getm(version: Option<&str>) -> bool {
    let Some(ver) = version else {
        return false;
    };
    let mut parts = ver.trim().split('.');
    let major = parts.next().and_then(|s| s.parse::<u32>().ok()).unwrap_or(0);
    let minor = parts.next().and_then(|s| s.parse::<u32>().ok()).unwrap_or(0);
    major > 1 || (major == 1 && minor >= 1)
}

pub fn cmd_ping() -> String {
    "PING".to_string()
}

pub fn cmd_list(start: u32) -> String {
    format!("LIST {start}")
}

pub fn cmd_open(name: &str) -> String {
    format!("OPEN {name}")
}

pub fn cmd_get(offset: u32, len: u32) -> String {
    let clamped = len.clamp(1, MAX_CHUNK_LEN);
    format!("GET {offset} {clamped}")
}

pub fn cmd_getm(offset: u32, count: u32) -> String {
    let clamped = count.clamp(1, BURST_WINDOW_CHUNKS);
    format!("GETM {offset} {clamped}")
}

pub fn cmd_close() -> String {
    "CLOSE".to_string()
}

pub fn cmd_del(name: &str) -> String {
    format!("DEL {name}")
}

pub fn parse_text_response(text: &str) -> TextResponse {
    let trimmed = text.trim();
    if let Some(rest) = trimmed.strip_prefix("PONG ") {
        let mut parts = rest.split_whitespace();
        let module = parts.next().unwrap_or("").to_string();
        let version = parts.next().unwrap_or("").to_string();
        return TextResponse::Pong { module, version };
    }
    if let Some(rest) = trimmed.strip_prefix("ERR ") {
        return TextResponse::Err(rest.trim().to_string());
    }
    if trimmed == "OK CLOSED" {
        return TextResponse::OkClosed;
    }
    if let Some(name) = trimmed.strip_prefix("OK DEL ") {
        return TextResponse::OkDeleted {
            name: name.trim().to_string(),
        };
    }
    if let Some(rest) = trimmed.strip_prefix("OK ") {
        let mut parts = rest.splitn(2, ' ');
        if let (Some(sz_str), Some(name)) = (parts.next(), parts.next()) {
            if let Ok(size) = sz_str.parse::<u32>() {
                return TextResponse::OkOpen {
                    size,
                    name: name.trim().to_string(),
                };
            }
        }
    }
    if trimmed.starts_with("LIST ") {
        let mut lines = trimmed.lines();
        if let Some(header) = lines.next() {
            let h: Vec<&str> = header.split_whitespace().collect();
            if h.len() >= 4 {
                if let (Ok(total), Ok(start), Ok(returned)) = (
                    h[1].parse::<u32>(),
                    h[2].parse::<u32>(),
                    h[3].parse::<u32>(),
                ) {
                    let mut entries = Vec::new();
                    for line in lines {
                        let cols4: Vec<&str> = line.splitn(4, ' ').collect();
                        if cols4.len() == 4 {
                            if let (Ok(index), Ok(size), Ok(duration_sec)) = (
                                cols4[0].parse::<u32>(),
                                cols4[1].parse::<u32>(),
                                cols4[2].parse::<u32>(),
                            ) {
                                entries.push(RecordingEntry {
                                    index,
                                    size,
                                    duration_sec,
                                    name: cols4[3].trim().to_string(),
                                });
                                continue;
                            }
                        }
                        let cols3: Vec<&str> = line.splitn(3, ' ').collect();
                        if cols3.len() == 3 {
                            if let (Ok(index), Ok(size)) =
                                (cols3[0].parse::<u32>(), cols3[1].parse::<u32>())
                            {
                                entries.push(RecordingEntry {
                                    index,
                                    size,
                                    duration_sec: 0,
                                    name: cols3[2].trim().to_string(),
                                });
                            }
                        }
                    }
                    return TextResponse::List(ListPage {
                        total,
                        start,
                        returned,
                        entries,
                    });
                }
            }
        }
    }
    TextResponse::Unknown(trimmed.to_string())
}

pub fn parse_chunk_frame(raw: &[u8]) -> Result<ChunkFrame<'_>, String> {
    if raw.len() < CHUNK_HDR_SIZE {
        return Err(format!("chunk too short: {} bytes", raw.len()));
    }
    if raw[0] != b'R' || raw[1] != b'E' {
        return Err(format!("bad magic: {:02x} {:02x}", raw[0], raw[1]));
    }
    let flags = u16::from_le_bytes([raw[2], raw[3]]);
    let offset = u32::from_le_bytes([raw[4], raw[5], raw[6], raw[7]]);
    let data_len = u16::from_le_bytes([raw[8], raw[9]]) as usize;
    let rx_crc = u16::from_le_bytes([raw[10], raw[11]]);

    if raw.len() != CHUNK_HDR_SIZE + data_len {
        return Err(format!(
            "length mismatch: header says {}, frame has {}",
            data_len,
            raw.len() - CHUNK_HDR_SIZE
        ));
    }
    let data = &raw[CHUNK_HDR_SIZE..];
    let calc_crc = crc16_ccitt_false(data);
    if calc_crc != rx_crc {
        return Err(format!(
            "crc16 mismatch at offset {}: expected {:04x}, got {:04x}",
            offset, rx_crc, calc_crc
        ));
    }
    Ok(ChunkFrame {
        eof: (flags & FLAG_EOF) != 0,
        offset,
        data,
    })
}

pub fn format_size(bytes: u32) -> String {
    if bytes >= 1024 * 1024 {
        format!("{:.2} MB", (bytes as f64) / (1024.0 * 1024.0))
    } else if bytes >= 1024 {
        format!("{:.1} KB", (bytes as f64) / 1024.0)
    } else {
        format!("{} B", bytes)
    }
}

pub fn format_duration(duration_sec: u32, size_bytes: u32) -> String {
    if duration_sec > 0 {
        if duration_sec >= 60 {
            format!("{} 分 {} 秒", duration_sec / 60, duration_sec % 60)
        } else {
            format!("{} 秒", duration_sec)
        }
    } else {
        let est = (size_bytes / 8000).max(1);
        if est >= 60 {
            format!("约 {} 分 {} 秒", est / 60, est % 60)
        } else {
            format!("约 {} 秒", est)
        }
    }
}

fn unix_to_utc8_parts(ts: i64) -> (i32, u32, u32, u32, u32, u32) {
    let local = ts + 8 * 3600;
    let days = local.div_euclid(86_400);
    let secs = local.rem_euclid(86_400) as u32;
    let hour = secs / 3600;
    let min = (secs % 3600) / 60;
    let sec = secs % 60;

    // Howard Hinnant's civil_from_days
    let z = days + 719_468;
    let era = if z >= 0 { z } else { z - 146_096 } / 146_097;
    let doe = (z - era * 146_097) as u32;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let y = (yoe as i64) + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let year = (y + if m <= 2 { 1 } else { 0 }) as i32;
    (year, m, d, hour, min, sec)
}

fn parse_recorder_timestamp(raw_name: &str) -> Option<(i64, Option<&str>)> {
    let stem = raw_name.strip_suffix(".opus").unwrap_or(raw_name);
    let (ts_str, seq) = match stem.split_once('-') {
        Some((a, b)) => (a, Some(b)),
        None => (stem, None),
    };
    if ts_str.len() < 9 || !ts_str.chars().all(|c| c.is_ascii_digit()) {
        return None;
    }
    let ts = ts_str.parse::<i64>().ok()?;
    if !(1_500_000_000..=2_500_000_000).contains(&ts) {
        return None;
    }
    Some((ts, seq))
}

pub fn format_recording_title(raw_name: &str) -> String {
    if let Some((ts, seq)) = parse_recorder_timestamp(raw_name) {
        let (y, m, d, hh, mm, ss) = unix_to_utc8_parts(ts);
        match seq {
            Some(s) => format!("{y:04}-{m:02}-{d:02} {hh:02}:{mm:02}:{ss:02} (#{s})"),
            None => format!("{y:04}-{m:02}-{d:02} {hh:02}:{mm:02}:{ss:02}"),
        }
    } else {
        raw_name.to_string()
    }
}

pub fn default_save_filename(raw_name: &str) -> String {
    if let Some((ts, seq)) = parse_recorder_timestamp(raw_name) {
        let (y, m, d, hh, mm, ss) = unix_to_utc8_parts(ts);
        match seq {
            Some(s) => format!("rec_{y:04}{m:02}{d:02}_{hh:02}{mm:02}{ss:02}_{s}.opus"),
            None => format!("rec_{y:04}{m:02}{d:02}_{hh:02}{mm:02}{ss:02}.opus"),
        }
    } else if raw_name.ends_with(".opus") {
        raw_name.to_string()
    } else {
        format!("{raw_name}.opus")
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_crc16_standard_vector() {
        assert_eq!(crc16_ccitt_false(b"123456789"), 0x29B1);
    }

    #[test]
    fn test_supports_getm() {
        assert!(!supports_getm(None));
        assert!(!supports_getm(Some("1.0.4")));
        assert!(supports_getm(Some("1.1.0")));
        assert!(supports_getm(Some("2.0.0")));
        assert_eq!(cmd_getm(464, 6), "GETM 464 6");
        assert_eq!(cmd_getm(0, 99), "GETM 0 6");
    }

    #[test]
    fn test_parse_list_v4_and_v3() {
        let msg = "LIST 2 0 2\n0 25209 4 1797593711-01\n1 18446 1797593715-02";
        match parse_text_response(msg) {
            TextResponse::List(p) => {
                assert_eq!(p.total, 2);
                assert_eq!(p.entries.len(), 2);
                assert_eq!(p.entries[0].size, 25209);
                assert_eq!(p.entries[0].duration_sec, 4);
                assert_eq!(p.entries[0].name, "1797593711-01");
                assert_eq!(p.entries[1].duration_sec, 0);
                assert_eq!(p.entries[1].name, "1797593715-02");
            }
            other => panic!("unexpected: {:?}", other),
        }
    }

    #[test]
    fn test_timestamp_and_duration_formatting() {
        assert_eq!(
            format_recording_title("1797593715-02"),
            "2026-12-18 19:35:15 (#02)"
        );
        assert_eq!(
            default_save_filename("1797593715-02"),
            "rec_20261218_193515_02.opus"
        );
        assert_eq!(format_duration(4, 32000), "4 秒");
        assert_eq!(format_duration(75, 600000), "1 分 15 秒");
        assert_eq!(format_duration(0, 24000), "约 3 秒");
    }

    #[test]
    fn test_parse_chunk_roundtrip() {
        let payload = b"OggS\x00\x02hello-opus";
        let crc = crc16_ccitt_false(payload);
        let mut frame = Vec::new();
        frame.extend_from_slice(b"RE");
        frame.extend_from_slice(&FLAG_EOF.to_le_bytes());
        frame.extend_from_slice(&464u32.to_le_bytes());
        frame.extend_from_slice(&(payload.len() as u16).to_le_bytes());
        frame.extend_from_slice(&crc.to_le_bytes());
        frame.extend_from_slice(payload);

        let parsed = parse_chunk_frame(&frame).expect("valid frame");
        assert!(parsed.eof);
        assert_eq!(parsed.offset, 464);
        assert_eq!(parsed.data, payload);
    }
}
