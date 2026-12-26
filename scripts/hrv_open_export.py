#!/usr/bin/env python3
"""Zero-dependency HRV open data exporter (library + standalone offline CLI).

Supports exporting REDMI Watch 5 eSIM (o65m) HRV records from either:
  - An `exports/` directory (`hrv_summary_*.csv`, `hrv_raw_*.json`, `*.jsonl`)
  - A single watch `hrv_history.jsonl`, summary `.csv`, or raw/export `.json` file

Supported output formats:
  - csv            Standard flat CSV with all filtered HRV records
  - json           Versioned JSON bundle (`o65m.hrv.export.v1`) with analytics
  - intervals      Intervals.icu Wellness CSV (`date,hrv,hrvSDNN,restingHR,readiness`)
  - apple_health   Apple Health `export.xml` (SDNN HRV + HeartRate records)
  - health_connect Android Health Connect JSON (RMSSD + HeartRate records)
"""

from __future__ import annotations

import argparse
from collections import defaultdict
import csv
from datetime import datetime, timedelta, timezone
import glob
import io
import json
import math
import os
import statistics
import sys
import xml.etree.ElementTree as ET

try:
    from scripts import hrv_dashboard as _dash
except ImportError:
    import hrv_dashboard as _dash  # type: ignore[no-redef]


EXPORT_SCHEMA_VERSION = "o65m.hrv.export.v1"
HEALTH_CONNECT_SCHEMA_VERSION = "androidx.health.connect.export.v1"
SOURCE_DEVICE_NAME = "REDMI Watch 5 eSIM (o65m)"
SOURCE_FIRMWARE_VERSION = "3.110.078"
HEALTH_CONNECT_PACKAGE = "com.hrv.o65m"
SLEEP_H4_SNAPSHOT_FILENAME = "sleep_hrv_v6_snapshot.jsonl"
SLEEP_H4_ANIMAL_NAMES: dict[int, str] = {
    0: "none",
    1: "koala",
    2: "sheep",
    3: "penguin",
    4: "shark",
    5: "bear",
    6: "owl",
}

SUPPORTED_FORMATS: dict[str, dict[str, str]] = {
    "csv": {
        "ext": "csv",
        "content_type": "text/csv; charset=utf-8",
        "label": "标准 CSV",
    },
    "json": {
        "ext": "json",
        "content_type": "application/json; charset=utf-8",
        "label": "标准 JSON",
    },
    "intervals": {
        "ext": "csv",
        "content_type": "text/csv; charset=utf-8",
        "label": "Intervals.icu Wellness CSV",
    },
    "apple_health": {
        "ext": "xml",
        "content_type": "application/xml; charset=utf-8",
        "label": "Apple Health XML",
    },
    "health_connect": {
        "ext": "json",
        "content_type": "application/json; charset=utf-8",
        "label": "Android Health Connect JSON",
    },
}


def _parse_tz_offset(tz_offset: str | None) -> timezone:
    """Parse '+08:00', '+0800', '-05:00', or 'Z' into a fixed timezone; default local TZ."""
    if not tz_offset:
        local_tz = datetime.now().astimezone().tzinfo
        if isinstance(local_tz, timezone):
            return local_tz
        offset = datetime.now().astimezone().utcoffset() or timedelta(0)
        return timezone(offset)

    raw = tz_offset.strip().upper()
    if raw == "Z":
        return timezone.utc
    sign = 1
    if raw.startswith("+"):
        raw = raw[1:]
    elif raw.startswith("-"):
        sign = -1
        raw = raw[1:]
    raw = raw.replace(":", "")
    if len(raw) != 4 or not raw.isdigit():
        raise ValueError(f"Invalid tz_offset: {tz_offset!r} (expected e.g. '+08:00' or '+0800')")
    hours = int(raw[:2])
    minutes = int(raw[2:])
    if hours > 23 or minutes > 59:
        raise ValueError(f"Invalid tz_offset range: {tz_offset!r}")
    return timezone(sign * timedelta(hours=hours, minutes=minutes))


def _tz_colon(tz: timezone) -> str:
    offset = tz.utcoffset(None) or timedelta(0)
    total_min = int(offset.total_seconds() // 60)
    sign = "+" if total_min >= 0 else "-"
    total_min = abs(total_min)
    return f"{sign}{total_min // 60:02d}:{total_min % 60:02d}"


def _tz_compact(tz: timezone) -> str:
    return _tz_colon(tz).replace(":", "")


def _dt_from_ms(ts_ms: int, tz: timezone) -> datetime:
    return datetime.fromtimestamp(ts_ms / 1000.0, tz=tz)


def _fmt_iso(dt: datetime) -> str:
    return dt.isoformat(timespec="seconds")


def _fmt_apple_dt(dt: datetime) -> str:
    return dt.strftime("%Y-%m-%d %H:%M:%S ") + _tz_compact(dt.tzinfo if isinstance(dt.tzinfo, timezone) else timezone.utc)


def _normalize_ts_ms(raw_ts) -> int | None:
    val = _dash._to_int(raw_ts)
    if val is None or val <= 0:
        return None
    # Watch hrv_history.jsonl stores Unix seconds (~1.7e9); convert to ms
    if val < 10_000_000_000:
        return val * 1000
    return val


def _format_yyyymmdd(raw_date) -> tuple[int | None, str | None]:
    date_int = _dash._to_int(raw_date)
    if date_int is None or date_int < 20200101 or date_int > 20991231:
        return None, None
    s = f"{date_int:08d}"
    try:
        datetime.strptime(s, "%Y%m%d")
    except ValueError:
        return None, None
    return date_int, f"{s[:4]}-{s[4:6]}-{s[6:8]}"


def _is_sleep_v6_record(obj: dict) -> bool:
    """Return True if JSON object matches sleep_h4 v2.1.0 V6 snapshot format."""
    if _dash._to_int(obj.get("v")) != 6:
        return False
    return any(k in obj for k in ("date", "dur", "start", "end", "deep", "light", "rem", "awake", "hrv_n"))


def _parse_sleep_v6_obj(obj: dict, tz: timezone) -> dict | None:
    """Convert a `sleep_h4_format_export_jsonl()` V6 snapshot object into export/dashboard schema."""
    date_int, date_str = _format_yyyymmdd(obj.get("date"))
    start_ts_ms = _normalize_ts_ms(obj.get("start"))
    end_ts_ms = _normalize_ts_ms(obj.get("end"))

    # Choose canonical timestamp: prefer sleep end (wake-up time), then start, then date
    ts_ms = end_ts_ms or start_ts_ms
    if not ts_ms and date_str:
        dt_fallback = datetime.strptime(date_str, "%Y-%m-%d").replace(tzinfo=tz)
        ts_ms = int(dt_fallback.timestamp() * 1000)
    if not ts_ms:
        return None

    dt = _dt_from_ms(ts_ms, tz)
    if not date_str:
        date_str = dt.strftime("%Y-%m-%d")
        date_int = int(dt.strftime("%Y%m%d"))

    dur_min = _dash._to_int(obj.get("dur"))
    eff_pct = _dash._to_int(obj.get("eff"))
    deep_min = _dash._to_int(obj.get("deep"))
    light_min = _dash._to_int(obj.get("light"))
    rem_min = _dash._to_int(obj.get("rem"))
    awake_min = _dash._to_int(obj.get("awake"))
    wake_count = _dash._to_int(obj.get("wk"))
    animal_code = _dash._to_int(obj.get("animal"))
    if animal_code is None:
        animal_code = 0

    hrv_n = _dash._to_int(obj.get("hrv_n"))
    if hrv_n is None or hrv_n < 0:
        hrv_n = 0
    hrv_rmssd = _dash._to_float(obj.get("hrv_rmssd"))
    hrv_sdnn = _dash._to_float(obj.get("hrv_sdnn"))
    hrv_bpm = _dash._to_float(obj.get("hrv_bpm"))
    hrv_score = _dash._to_int(obj.get("hrv_score"))
    hrv_fb_raw = _dash._to_int(obj.get("hrv_fb"))
    hrv_fb = bool(hrv_fb_raw) if hrv_fb_raw is not None else False

    has_night_hrv = hrv_n > 0 and hrv_rmssd is not None and hrv_rmssd > 0
    rmssd_out = hrv_rmssd if has_night_hrv else None
    sdnn_out = hrv_sdnn if (has_night_hrv and hrv_sdnn is not None and hrv_sdnn > 0) else None
    bpm_out = hrv_bpm if (has_night_hrv and hrv_bpm is not None and hrv_bpm > 0) else None

    rec = {
        "ts": ts_ms,
        "datetimeLocal": dt.strftime("%Y-%m-%d %H:%M:%S"),
        "date": date_str,
        "hour": dt.hour,
        "mode": "auto",
        "sleepState": "sleep",
        "rmssd": rmssd_out,
        "sdnn": sdnn_out,
        "pnn50": None,
        "bpm": bpm_out,
        "validBeats": None,
        "hz": None,
        "rrCount": None,
        "ppgSamples": None,
        "hasRaw": False,
        "source": "sleep_h4_v6",
        "sleepSummary": {
            "schemaVersion": 6,
            "date": date_str,
            "dateYyyymmdd": date_int,
            "durationMin": dur_min if dur_min is not None else 0,
            "startTs": start_ts_ms,
            "endTs": end_ts_ms,
            "efficiencyPct": eff_pct if eff_pct is not None else 0,
            "wakeCount": wake_count if wake_count is not None else 0,
            "animalCode": animal_code,
            "animal": SLEEP_H4_ANIMAL_NAMES.get(animal_code, "none"),
            "stages": {
                "deepMin": deep_min if deep_min is not None else 0,
                "lightMin": light_min if light_min is not None else 0,
                "remMin": rem_min if rem_min is not None else 0,
                "awakeMin": awake_min if awake_min is not None else 0,
            },
            "nocturnalHrv": {
                "hasNight": has_night_hrv,
                "sampleCount": hrv_n,
                "avgRmssd": rmssd_out,
                "avgSdnn": sdnn_out,
                "avgBpm": bpm_out,
                "recoveryScore": hrv_score if has_night_hrv else None,
                "usedFallbackCluster": hrv_fb if has_night_hrv else False,
            },
        },
    }
    rec["isClean"] = _dash._is_clean_record(rec)
    return rec


def parse_sleep_v6_jsonl(path: str, tz: timezone | None = None) -> list[dict]:
    """Parse watch-side `/data/canopus/m.sleep_h4/sleep_hrv_v6_snapshot.jsonl`."""
    use_tz = tz or _parse_tz_offset(None)
    records: list[dict] = []
    with open(path, "r", encoding="utf-8-sig") as f:
        for line in f:
            line = line.strip()
            if not line or not line.startswith("{"):
                continue
            try:
                obj = json.loads(line)
            except json.JSONDecodeError:
                continue
            if not isinstance(obj, dict) or not _is_sleep_v6_record(obj):
                continue
            rec = _parse_sleep_v6_obj(obj, use_tz)
            if rec is not None:
                records.append(rec)
    return records


def parse_hrv_jsonl(path: str, tz: timezone | None = None) -> list[dict]:
    """Parse watch-side `hrv_history.jsonl` and `sleep_hrv_v6_snapshot.jsonl`."""
    use_tz = tz or _parse_tz_offset(None)
    records: list[dict] = []
    with open(path, "r", encoding="utf-8-sig") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            try:
                obj = json.loads(line)
            except json.JSONDecodeError:
                continue
            if not isinstance(obj, dict):
                continue
            if _is_sleep_v6_record(obj):
                rec_v6 = _parse_sleep_v6_obj(obj, use_tz)
                if rec_v6 is not None:
                    records.append(rec_v6)
                continue
            ts_ms = _normalize_ts_ms(obj.get("ts") or obj.get("timestamp_ms"))
            if not ts_ms:
                continue
            dt = _dt_from_ms(ts_ms, use_tz)
            is_manual = bool(obj.get("man")) or (str(obj.get("mode") or "").lower() == "manual")
            is_sleep = bool(obj.get("slp")) or (str(obj.get("sleepState") or "").lower() == "sleep")
            rec = {
                "ts": ts_ms,
                "datetimeLocal": dt.strftime("%Y-%m-%d %H:%M:%S"),
                "date": dt.strftime("%Y-%m-%d"),
                "hour": dt.hour,
                "mode": "manual" if is_manual else "auto",
                "sleepState": "sleep" if is_sleep else "awake",
                "rmssd": _dash._to_float(obj.get("rmssd")),
                "sdnn": _dash._to_float(obj.get("sdnn")),
                "pnn50": _dash._to_float(obj.get("pnn50")),
                "bpm": _dash._to_float(obj.get("bpm")),
                "validBeats": _dash._to_int(obj.get("beats") if "beats" in obj else obj.get("validBeats")),
                "hz": _dash._to_float(obj.get("hz")),
                "rrCount": _dash._to_int(obj.get("pairs") if "pairs" in obj else obj.get("rrCount")),
                "ppgSamples": _dash._to_int(obj.get("ppgSamples")),
                "hasRaw": False,
            }
            if "temp" in obj:
                rec["tempC"] = _dash._to_float(obj.get("temp"))
            rec["isClean"] = _dash._is_clean_record(rec)
            records.append(rec)
    return records


def _parse_single_json_file(path: str, tz: timezone | None = None) -> list[dict]:
    """Parse either an `hrv_raw_*.json` file or an `o65m.hrv.export.v1` JSON file."""
    use_tz = tz or _parse_tz_offset(None)
    with open(path, "r", encoding="utf-8-sig") as f:
        data = json.load(f)
    if not isinstance(data, dict):
        return []

    if isinstance(data.get("records"), list):
        out: list[dict] = []
        for item in data["records"]:
            if not isinstance(item, dict):
                continue
            ts_ms = _normalize_ts_ms(item.get("ts") or item.get("timestamp_ms"))
            if not ts_ms:
                continue
            dt = _dt_from_ms(ts_ms, use_tz)
            rec = {
                "ts": ts_ms,
                "datetimeLocal": item.get("datetimeLocal") or dt.strftime("%Y-%m-%d %H:%M:%S"),
                "date": item.get("date") or dt.strftime("%Y-%m-%d"),
                "hour": item.get("hour") if isinstance(item.get("hour"), int) else dt.hour,
                "mode": (item.get("mode") or "").lower(),
                "sleepState": (item.get("sleepState") or "").lower(),
                "rmssd": _dash._to_float(item.get("rmssd")),
                "sdnn": _dash._to_float(item.get("sdnn")),
                "pnn50": _dash._to_float(item.get("pnn50")),
                "bpm": _dash._to_float(item.get("bpm")),
                "validBeats": _dash._to_int(item.get("validBeats")),
                "hz": _dash._to_float(item.get("hz")),
                "rrCount": _dash._to_int(item.get("rrCount")),
                "ppgSamples": _dash._to_int(item.get("ppgSamples")),
                "hasRaw": bool(item.get("hasRaw", False)),
            }
            if item.get("source"):
                rec["source"] = item["source"]
            if isinstance(item.get("sleepSummary"), dict):
                rec["sleepSummary"] = item["sleepSummary"]
            rec["isClean"] = _dash._is_clean_record(rec)
            out.append(rec)
        return out

    return [rec for _, _, rec in _dash.ExportsStore.session_metadata(data)]


def _local_record(rec: dict, tz: timezone) -> dict:
    """Recompute derived fields without changing a cached dashboard record."""
    dt = _dt_from_ms(rec["ts"], tz)
    return {
        **rec, "datetimeLocal": dt.strftime("%Y-%m-%d %H:%M:%S"),
        "date": dt.strftime("%Y-%m-%d"), "hour": dt.hour,
    }


def load_records_from_path(input_path: str, tz_offset: str | None = None) -> list[dict]:
    """Load and deduplicate HRV records from a directory or a single file."""
    tz = _parse_tz_offset(tz_offset)
    by_ts: dict[int, dict] = {}

    def _merge(recs: list[dict]) -> None:
        for r in recs:
            ts = r["ts"]
            prev = by_ts.get(ts)
            if prev is None:
                by_ts[ts] = dict(r)
            else:
                merged = dict(prev)
                for k, v in r.items():
                    if v not in (None, "", False):
                        merged[k] = v
                merged["isClean"] = _dash._is_clean_record(merged)
                by_ts[ts] = merged

    if os.path.isdir(input_path):
        store = _dash.ExportsStore(input_path)
        recs, _ = store.get_records()
        _merge(recs)
        for pattern in ("*.jsonl", "*.ndjson"):
            for jpath in sorted(glob.glob(os.path.join(input_path, pattern))):
                _merge(parse_hrv_jsonl(jpath, tz=tz))
    elif os.path.isfile(input_path):
        lower = input_path.lower()
        if lower.endswith((".jsonl", ".ndjson")):
            _merge(parse_hrv_jsonl(input_path, tz=tz))
        elif lower.endswith(".csv"):
            store = _dash.ExportsStore(os.path.dirname(os.path.abspath(input_path)))
            sig = store._file_sig(input_path) or (0, 0)
            _merge(store._parse_csv(input_path, sig))
        elif lower.endswith(".json"):
            _merge(_parse_single_json_file(input_path, tz=tz))
        else:
            raise ValueError(f"Unsupported input file extension: {input_path}")
    else:
        raise FileNotFoundError(f"Input path does not exist: {input_path}")

    records = [_local_record(by_ts[ts], tz) for ts in sorted(by_ts)]
    for rec in records:
        rec["isClean"] = _dash._is_clean_record(rec)
    return records


def filter_records(
    all_records: list[dict],
    time_range: str = "all",
    state_filter: str = "all",
    clean_only: bool = False,
) -> list[dict]:
    """Filter records using the same range/state rules as `hrv_dashboard.compute_analytics`."""
    if not all_records:
        return []
    ordered = sorted(all_records, key=lambda r: r["ts"])
    max_ts = ordered[-1]["ts"]
    range_ms = {
        "24h": 24 * 3600 * 1000,
        "7d": 7 * 24 * 3600 * 1000,
        "30d": 30 * 24 * 3600 * 1000,
    }.get(time_range)

    out: list[dict] = []
    for rec in ordered:
        if range_ms is not None and rec["ts"] < max_ts - range_ms:
            continue
        if not _dash._match_state_filter(rec, state_filter):
            continue
        if clean_only and not rec.get("isClean"):
            continue
        out.append(rec)
    return out


def _fmt_opt_num(val, decimals: int = 1) -> str:
    if val is None:
        return ""
    if decimals == 0:
        return str(int(round(float(val))))
    return f"{float(val):.{decimals}f}"


def export_standard_csv(
    all_records: list[dict],
    *,
    time_range: str = "all",
    state_filter: str = "all",
    clean_only: bool = False,
    tz_offset: str | None = None,
) -> bytes:
    tz = _parse_tz_offset(tz_offset)
    recs = filter_records(all_records, time_range=time_range, state_filter=state_filter, clean_only=clean_only)
    buf = io.StringIO()
    writer = csv.writer(buf, lineterminator="\n")
    writer.writerow([
        "timestamp_ms",
        "datetime_local",
        "iso8601",
        "date",
        "mode",
        "sleep_state",
        "rmssd_ms",
        "sdnn_ms",
        "pnn50_pct",
        "bpm",
        "valid_beats",
        "sample_rate_hz",
        "rr_count",
        "ppg_samples",
        "has_raw",
        "is_clean",
    ])
    for r in recs:
        dt = _dt_from_ms(r["ts"], tz)
        writer.writerow([
            r["ts"],
            dt.strftime("%Y-%m-%d %H:%M:%S"),
            _fmt_iso(dt),
            dt.strftime("%Y-%m-%d"),
            r.get("mode") or "",
            r.get("sleepState") or "",
            _fmt_opt_num(r.get("rmssd"), 1),
            _fmt_opt_num(r.get("sdnn"), 1),
            _fmt_opt_num(r.get("pnn50"), 1),
            _fmt_opt_num(r.get("bpm"), 1),
            "" if r.get("validBeats") is None else r["validBeats"],
            _fmt_opt_num(r.get("hz"), 1),
            "" if r.get("rrCount") is None else r["rrCount"],
            "" if r.get("ppgSamples") is None else r["ppgSamples"],
            "1" if r.get("hasRaw") else "0",
            "1" if r.get("isClean") else "0",
        ])
    return buf.getvalue().encode("utf-8")


def export_standard_json(
    all_records: list[dict],
    *,
    time_range: str = "all",
    state_filter: str = "all",
    clean_only: bool = False,
    tz_offset: str | None = None,
) -> bytes:
    tz = _parse_tz_offset(tz_offset)
    all_records = [_local_record(r, tz) for r in all_records]
    analytics = _dash.compute_analytics(all_records, time_range=time_range, state_filter=state_filter, tz=tz)
    recs = filter_records(all_records, time_range=time_range, state_filter=state_filter, clean_only=clean_only)
    enriched_records = []
    for r in recs:
        dt = _dt_from_ms(r["ts"], tz)
        item = dict(r)
        item["iso8601"] = _fmt_iso(dt)
        enriched_records.append(item)

    payload = {
        "schema": EXPORT_SCHEMA_VERSION,
        "exportedAt": _fmt_iso(datetime.now(tz=tz)),
        "sourceDevice": SOURCE_DEVICE_NAME,
        "firmwareVersion": SOURCE_FIRMWARE_VERSION,
        "filters": {
            "range": time_range,
            "state": state_filter,
            "cleanOnly": bool(clean_only),
        },
        "meta": analytics["meta"],
        "summary": analytics["summary"],
        "baseline": analytics["baseline"],
        "daily": analytics["daily"],
        "nights": analytics["nights"],
        "records": enriched_records,
    }
    sleep_snapshots = [r["sleepSummary"] for r in recs if isinstance(r.get("sleepSummary"), dict)]
    if sleep_snapshots:
        payload["sleepSnapshots"] = sleep_snapshots
    return (json.dumps(payload, ensure_ascii=False, indent=2) + "\n").encode("utf-8")


def export_intervals_csv(
    all_records: list[dict],
    *,
    time_range: str = "all",
    state_filter: str = "all",
    tz_offset: str | None = None,
) -> bytes:
    """Export Intervals.icu compatible Wellness CSV (`date,hrv,hrvSDNN,restingHR,readiness`)."""
    tz = _parse_tz_offset(tz_offset)
    analytics = _dash.compute_analytics(all_records, time_range=time_range, state_filter=state_filter)
    baseline = analytics["baseline"]
    ln_mean = baseline.get("lnMean")
    ln_sd = max(baseline.get("lnSd") or 0.18, 0.08)
    rhr_base = baseline.get("rhrBaseline")

    clean_recs = filter_records(all_records, time_range=time_range, state_filter=state_filter, clean_only=True)

    # Group overnight sleep records by wake-up date; fallback to calendar date clean records
    sleep_by_date: dict[str, list[dict]] = defaultdict(list)
    any_by_date: dict[str, list[dict]] = defaultdict(list)
    for r in clean_recs:
        dt = _dt_from_ms(r["ts"], tz)
        if r.get("sleepState") == "sleep":
            sleep_by_date[_dash._night_key(r["ts"], tz)].append(r)
        else:
            any_by_date[dt.strftime("%Y-%m-%d")].append(r)

    all_dates = sorted(set(sleep_by_date.keys()) | set(any_by_date.keys()))

    buf = io.StringIO()
    writer = csv.writer(buf, lineterminator="\n")
    writer.writerow(["date", "hrv", "hrvSDNN", "restingHR", "readiness"])

    for d_str in all_dates:
        items = sleep_by_date.get(d_str)
        if not items:
            day_items = any_by_date.get(d_str, [])
            morning = [x for x in day_items if 5 <= _dt_from_ms(x["ts"], tz).hour <= 11]
            items = morning if morning else day_items
        if not items:
            continue

        rmssds = [x["rmssd"] for x in items if x.get("rmssd") is not None]
        sdnns = [x["sdnn"] for x in items if x.get("sdnn") is not None]
        bpms = [x["bpm"] for x in items if x.get("bpm") is not None]
        if not rmssds:
            continue

        hrv_med = round(float(statistics.median(rmssds)), 1)
        sdnn_med = round(float(statistics.median(sdnns)), 1) if sdnns else None
        rhr_med = float(statistics.median(bpms)) if bpms else None

        readiness_str = ""
        if ln_mean is not None and hrv_med > 0:
            z = (math.log(hrv_med) - ln_mean) / ln_sd
            comp_hrv = _dash._clamp(78.0 + 18.0 * z, 15.0, 100.0)
            if rhr_med is not None and rhr_base is not None:
                comp_rhr = _dash._clamp(80.0 - 3.5 * (rhr_med - rhr_base), 15.0, 100.0)
                readiness = int(round(_dash._clamp(0.65 * comp_hrv + 0.35 * comp_rhr, 0.0, 100.0)))
            else:
                readiness = int(round(_dash._clamp(comp_hrv, 0.0, 100.0)))
            readiness_str = str(readiness)

        writer.writerow([
            d_str,
            f"{hrv_med:.1f}",
            f"{sdnn_med:.1f}" if sdnn_med is not None else "",
            str(int(round(rhr_med))) if rhr_med is not None else "",
            readiness_str,
        ])

    return buf.getvalue().encode("utf-8")


def export_apple_health_xml(
    all_records: list[dict],
    *,
    time_range: str = "all",
    state_filter: str = "all",
    tz_offset: str | None = None,
    locale: str = "zh_CN",
) -> bytes:
    """Export Apple Health compatible `export.xml` (SDNN HRV + HeartRate records)."""
    tz = _parse_tz_offset(tz_offset)
    clean_recs = filter_records(all_records, time_range=time_range, state_filter=state_filter, clean_only=True)

    root = ET.Element("HealthData", {"locale": locale})
    ET.SubElement(root, "ExportDate", {"value": _fmt_apple_dt(datetime.now(tz=tz))})

    for r in clean_recs:
        start_dt = _dt_from_ms(r["ts"], tz)
        end_dt = start_dt + timedelta(seconds=60)
        start_s = _fmt_apple_dt(start_dt)
        end_s = _fmt_apple_dt(end_dt)

        if r.get("sdnn") is not None:
            rec_el = ET.SubElement(
                root,
                "Record",
                {
                    "type": "HKQuantityTypeIdentifierHeartRateVariabilitySDNN",
                    "sourceName": SOURCE_DEVICE_NAME,
                    "sourceVersion": SOURCE_FIRMWARE_VERSION,
                    "unit": "ms",
                    "creationDate": end_s,
                    "startDate": start_s,
                    "endDate": end_s,
                    "value": f"{float(r['sdnn']):.1f}",
                },
            )
            ET.SubElement(rec_el, "MetadataEntry", {"key": "HKWasUserEntered", "value": "0"})
            if r.get("rmssd") is not None:
                ET.SubElement(rec_el, "MetadataEntry", {"key": "o65m_rmssd_ms", "value": f"{float(r['rmssd']):.1f}"})
            if r.get("sleepState"):
                ET.SubElement(rec_el, "MetadataEntry", {"key": "o65m_sleep_state", "value": str(r["sleepState"])})

        if r.get("bpm") is not None:
            hr_el = ET.SubElement(
                root,
                "Record",
                {
                    "type": "HKQuantityTypeIdentifierHeartRate",
                    "sourceName": SOURCE_DEVICE_NAME,
                    "sourceVersion": SOURCE_FIRMWARE_VERSION,
                    "unit": "count/min",
                    "creationDate": end_s,
                    "startDate": start_s,
                    "endDate": end_s,
                    "value": f"{float(r['bpm']):.1f}",
                },
            )
            ET.SubElement(hr_el, "MetadataEntry", {"key": "HKWasUserEntered", "value": "0"})

    if hasattr(ET, "indent"):
        ET.indent(root, space="  ")
    xml_body = ET.tostring(root, encoding="unicode")
    full_xml = '<?xml version="1.0" encoding="UTF-8"?>\n<!DOCTYPE HealthData>\n' + xml_body + "\n"
    return full_xml.encode("utf-8")


def export_health_connect_json(
    all_records: list[dict],
    *,
    time_range: str = "all",
    state_filter: str = "all",
    tz_offset: str | None = None,
) -> bytes:
    """Export Android Health Connect structured JSON (RMSSD + HeartRate records)."""
    tz = _parse_tz_offset(tz_offset)
    z_off = _tz_colon(tz)
    clean_recs = filter_records(all_records, time_range=time_range, state_filter=state_filter, clean_only=True)

    hrv_records: list[dict] = []
    hr_records: list[dict] = []

    for r in clean_recs:
        start_dt = _dt_from_ms(r["ts"], tz)
        end_dt = start_dt + timedelta(seconds=60)
        rec_method = (
            "RECORDING_METHOD_ACTIVELY_RECORDED"
            if r.get("mode") == "manual"
            else "RECORDING_METHOD_AUTOMATICALLY_RECORDED"
        )
        base_meta = {
            "dataOrigin": {"packageName": HEALTH_CONNECT_PACKAGE},
            "recordingMethod": rec_method,
            "device": {
                "manufacturer": "Xiaomi",
                "model": SOURCE_DEVICE_NAME,
                "type": "TYPE_WATCH",
            },
        }
        if r.get("rmssd") is not None:
            meta = dict(base_meta)
            meta["clientRecordId"] = f"o65m-hrv-{r['ts']}"
            hrv_records.append({
                "time": _fmt_iso(start_dt),
                "zoneOffset": z_off,
                "heartRateVariabilityMillis": round(float(r["rmssd"]), 1),
                "metadata": meta,
            })
        if r.get("bpm") is not None:
            meta = dict(base_meta)
            meta["clientRecordId"] = f"o65m-hr-{r['ts']}"
            hr_records.append({
                "startTime": _fmt_iso(start_dt),
                "startZoneOffset": z_off,
                "endTime": _fmt_iso(end_dt),
                "endZoneOffset": z_off,
                "samples": [
                    {
                        "time": _fmt_iso(start_dt),
                        "beatsPerMinute": int(round(float(r["bpm"]))),
                    }
                ],
                "metadata": meta,
            })

    payload = {
        "schema": HEALTH_CONNECT_SCHEMA_VERSION,
        "exportedAt": _fmt_iso(datetime.now(tz=tz)),
        "dataOrigin": {"packageName": HEALTH_CONNECT_PACKAGE},
        "device": {
            "manufacturer": "Xiaomi",
            "model": SOURCE_DEVICE_NAME,
            "type": "TYPE_WATCH",
            "firmwareVersion": SOURCE_FIRMWARE_VERSION,
        },
        "filters": {
            "range": time_range,
            "state": state_filter,
        },
        "heartRateVariabilityRmssdRecords": hrv_records,
        "heartRateRecords": hr_records,
    }
    return (json.dumps(payload, ensure_ascii=False, indent=2) + "\n").encode("utf-8")


def render_export(
    all_records: list[dict],
    fmt: str,
    *,
    time_range: str = "all",
    state_filter: str = "all",
    clean_only: bool = False,
    tz_offset: str | None = None,
) -> tuple[bytes, str, str]:
    """Render export bytes and return `(payload_bytes, content_type, suggested_filename)`."""
    key = (fmt or "").strip().lower()
    if key not in SUPPORTED_FORMATS:
        raise ValueError(f"Unsupported export format: {fmt!r}. Supported: {', '.join(SUPPORTED_FORMATS)}")

    meta = SUPPORTED_FORMATS[key]
    if time_range not in ("all", "24h", "7d", "30d"):
        raise ValueError(f"Unsupported range: {time_range!r}")
    if state_filter not in ("all", "sleep", "awake", "manual"):
        raise ValueError(f"Unsupported state: {state_filter!r}")
    suffix = f"{time_range}" if state_filter == "all" else f"{time_range}_{state_filter}"
    filename = f"o65m_hrv_{key}_{suffix}.{meta['ext']}"

    if key == "csv":
        data = export_standard_csv(
            all_records, time_range=time_range, state_filter=state_filter, clean_only=clean_only, tz_offset=tz_offset
        )
    elif key == "json":
        data = export_standard_json(
            all_records, time_range=time_range, state_filter=state_filter, clean_only=clean_only, tz_offset=tz_offset
        )
    elif key == "intervals":
        data = export_intervals_csv(
            all_records, time_range=time_range, state_filter=state_filter, tz_offset=tz_offset
        )
    elif key == "apple_health":
        data = export_apple_health_xml(
            all_records, time_range=time_range, state_filter=state_filter, tz_offset=tz_offset
        )
    else:
        data = export_health_connect_json(
            all_records, time_range=time_range, state_filter=state_filter, tz_offset=tz_offset
        )

    return data, meta["content_type"], filename


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(
        description="Export REDMI Watch 5 eSIM (o65m) HRV records to open health/training formats."
    )
    ap.add_argument(
        "--input",
        "-i",
        default=_dash.DEFAULT_EXPORTS_DIR,
        help="Input exports directory or single file (.jsonl / .csv / .json)",
    )
    ap.add_argument(
        "--format",
        "-f",
        required=True,
        choices=list(SUPPORTED_FORMATS.keys()),
        help="Target open export format",
    )
    ap.add_argument(
        "--output",
        "-o",
        default="-",
        help="Output file path (default: '-' writes to stdout)",
    )
    ap.add_argument(
        "--range",
        default="all",
        choices=["all", "24h", "7d", "30d"],
        help="Time range filter anchored at latest record (default: all)",
    )
    ap.add_argument(
        "--state",
        default="all",
        choices=["all", "sleep", "awake", "manual"],
        help="Recording state filter (default: all)",
    )
    ap.add_argument(
        "--clean-only",
        action="store_true",
        help="Only include clean records in csv/json (intervals/apple_health/health_connect always filter clean)",
    )
    ap.add_argument(
        "--tz-offset",
        default=None,
        help="Explicit timezone offset like '+08:00' or '+0800' (default: local timezone)",
    )
    args = ap.parse_args(argv)

    records = load_records_from_path(args.input, tz_offset=args.tz_offset)
    data, _, suggested = render_export(
        records,
        args.format,
        time_range=args.range,
        state_filter=args.state,
        clean_only=args.clean_only,
        tz_offset=args.tz_offset,
    )

    if args.output == "-":
        sys.stdout.buffer.write(data)
    else:
        out_path = args.output
        if os.path.isdir(out_path):
            out_path = os.path.join(out_path, suggested)
        parent = os.path.dirname(os.path.abspath(out_path))
        if parent:
            os.makedirs(parent, exist_ok=True)
        with open(out_path, "wb") as f:
            f.write(data)
        print(f"已导出 {args.format} ({len(data)} bytes) -> {out_path}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
