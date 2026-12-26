#!/usr/bin/env python3
"""Local zero-dependency HRV analytics dashboard server for REDMI Watch 5 eSIM."""

from __future__ import annotations

import argparse
from collections import defaultdict
import csv
from datetime import datetime, timedelta, tzinfo
import glob
import html
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import math
import os
import statistics
import threading
import urllib.parse
import webbrowser

DEFAULT_HOST = "127.0.0.1"
DEFAULT_PORT = 8766
_REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_EXPORTS_DIR = os.environ.get("EXPORTS_DIR") or os.path.join(_REPO_ROOT, "exports")
DEFAULT_HTML_PATH = os.environ.get("HTML_PATH") or os.path.join(_REPO_ROOT, "dashboard", "index.html")


def _to_float(val) -> float | None:
    if val is None or val == "":
        return None
    try:
        v = float(val)
        return v if math.isfinite(v) else None
    except (TypeError, ValueError):
        return None


def _to_int(val) -> int | None:
    v = _to_float(val)
    return int(round(v)) if v is not None else None


def _median(vals: list[float]) -> float | None:
    return float(statistics.median(vals)) if vals else None


def _is_clean_record(rec: dict) -> bool:
    bpm = rec.get("bpm")
    rmssd = rec.get("rmssd")
    beats = rec.get("validBeats")
    if bpm is None or rmssd is None:
        return False
    if not (35 <= bpm <= 130):
        return False
    if not (0 < rmssd <= 250):
        return False
    if beats is not None and beats < 15:
        return False
    return True


def _night_key(ts_ms: int, tz: tzinfo | None = None) -> str:
    dt = datetime.fromtimestamp(ts_ms / 1000.0, tz=tz)
    if dt.hour >= 21:
        return (dt + timedelta(days=1)).strftime("%Y-%m-%d")
    return dt.strftime("%Y-%m-%d")


class ExportsStore:
    """Thread-safe incremental cache over all CSV summary and JSON raw exports."""

    def __init__(self, exports_dir: str) -> None:
        self.exports_dir = exports_dir
        self._lock = threading.Lock()
        self._csv_cache: dict[str, tuple[tuple[int, int], list[dict]]] = {}
        self._json_meta_cache: dict[str, tuple[tuple[int, int], list[tuple[int, int, dict]]]] = {}
        self._merged_sig: tuple | None = None
        self._records: list[dict] = []
        self._sleep_snapshots: list[dict] = []
        self._raw_index: dict[int, tuple[str, int]] = {}
        self._source_files: list[str] = []

    def _file_sig(self, path: str) -> tuple[int, int] | None:
        try:
            st = os.stat(path)
            return (st.st_mtime_ns, st.st_size)
        except OSError:
            return None

    def _parse_csv(self, path: str, sig: tuple[int, int]) -> list[dict]:
        cached = self._csv_cache.get(path)
        if cached and cached[0] == sig:
            return cached[1]
        rows: list[dict] = []
        with open(path, "r", encoding="utf-8-sig", newline="") as f:
            reader = csv.DictReader(f)
            for row in reader:
                ts = _to_int(row.get("timestamp_ms"))
                if not ts:
                    continue
                dt_str = (row.get("datetime_local") or "").strip()
                if not dt_str:
                    dt_str = datetime.fromtimestamp(ts / 1000.0).strftime("%Y-%m-%d %H:%M:%S")
                rows.append({
                    "ts": ts,
                    "datetimeLocal": dt_str,
                    "mode": (row.get("mode") or "").strip(),
                    "sleepState": (row.get("sleep_state") or "").strip(),
                    "rmssd": _to_float(row.get("rmssd_ms")),
                    "sdnn": _to_float(row.get("sdnn_ms")),
                    "pnn50": _to_float(row.get("pnn50_pct")),
                    "bpm": _to_float(row.get("bpm")),
                    "validBeats": _to_int(row.get("valid_beats")),
                    "hz": _to_float(row.get("hz") or row.get("sample_rate_hz")),
                    "rrCount": _to_int(row.get("rr_count")),
                    "ppgSamples": _to_int(row.get("ppg_samples")),
                    "hasRaw": _to_int(row.get("has_raw")) == 1,
                })
        self._csv_cache[path] = (sig, rows)
        return rows

    def _parse_json_meta(self, path: str, sig: tuple[int, int]) -> list[tuple[int, int, dict]]:
        cached = self._json_meta_cache.get(path)
        if cached and cached[0] == sig:
            return cached[1]
        with open(path, "r", encoding="utf-8-sig") as f:
            entries = self.session_metadata(json.load(f))
        self._json_meta_cache[path] = (sig, entries)
        return entries

    @staticmethod
    def session_metadata(payload: dict) -> list[tuple[int, int, dict]]:
        """Extract the same metadata for directory and standalone raw exports."""
        entries: list[tuple[int, int, dict]] = []
        for idx, sess in enumerate(payload.get("sessions") or []):
            ts = _to_int(sess.get("ts"))
            if not ts:
                continue
            metrics = sess.get("metrics") or {}
            rr_ms = sess.get("rrMs") or []
            ppg = sess.get("ppg") or []
            has_raw = bool(sess.get("hasRaw") and (len(rr_ms) > 0 or len(ppg) > 0))
            dt_str = (sess.get("datetimeLocal") or "").strip()
            if not dt_str:
                dt_str = datetime.fromtimestamp(ts / 1000.0).strftime("%Y-%m-%d %H:%M:%S")
            meta = {
                "ts": ts,
                "datetimeLocal": dt_str,
                "mode": (sess.get("mode") or "").strip(),
                "sleepState": (sess.get("sleepState") or "").strip(),
                "rmssd": _to_float(metrics.get("rmssd")),
                "sdnn": _to_float(metrics.get("sdnn")),
                "pnn50": _to_float(metrics.get("pnn50")),
                "bpm": _to_float(metrics.get("bpm")),
                "validBeats": _to_int(metrics.get("beats")),
                "hz": _to_float(metrics.get("hz")),
                "rrCount": len(rr_ms) if rr_ms else None,
                "ppgSamples": len(ppg) if ppg else None,
                "hasRaw": has_raw,
            }
            entries.append((ts, idx, meta))
        return entries

    def _refresh_locked(self) -> None:
        csv_paths = sorted(glob.glob(os.path.join(self.exports_dir, "hrv_summary_*.csv")))
        json_paths = sorted(glob.glob(os.path.join(self.exports_dir, "hrv_raw_*.json")))

        sigs = []
        valid_csv: list[tuple[str, tuple[int, int]]] = []
        valid_json: list[tuple[str, tuple[int, int]]] = []
        for p in csv_paths:
            sig = self._file_sig(p)
            if sig:
                sigs.append((p, sig))
                valid_csv.append((p, sig))
        for p in json_paths:
            sig = self._file_sig(p)
            if sig:
                sigs.append((p, sig))
                valid_json.append((p, sig))

        dir_sig = tuple(sigs)
        if dir_sig == self._merged_sig:
            return

        by_ts: dict[int, dict] = {}
        raw_idx: dict[int, tuple[str, int]] = {}

        def _merge_row(row: dict) -> None:
            ts = row["ts"]
            prev = by_ts.get(ts)
            if prev is None:
                by_ts[ts] = dict(row)
                return
            sticky_raw = prev.get("hasRaw", False) or row.get("hasRaw", False)
            for k, v in row.items():
                if v not in (None, "", False):
                    prev[k] = v
            prev["hasRaw"] = sticky_raw

        for path, sig in valid_csv:
            try:
                for row in self._parse_csv(path, sig):
                    _merge_row(row)
            except Exception:
                continue

        sleep_by_key: dict[str, dict] = {}
        for path, sig in valid_json:
            try:
                with open(path, "r", encoding="utf-8-sig") as f:
                    raw_payload = json.load(f)
                if isinstance(raw_payload, dict) and isinstance(raw_payload.get("sleepSnapshots"), list):
                    for snap in raw_payload["sleepSnapshots"]:
                        if isinstance(snap, dict):
                            key = str(snap.get("date") or snap.get("endTs") or snap.get("startTs") or len(sleep_by_key))
                            sleep_by_key[key] = dict(snap)
            except Exception:
                pass
            try:
                for ts, idx, meta in self._parse_json_meta(path, sig):
                    _merge_row(meta)
                    if meta.get("hasRaw"):
                        raw_idx[ts] = (path, idx)
            except Exception:
                continue

        records = sorted(by_ts.values(), key=lambda r: r["ts"])
        for rec in records:
            dt = datetime.fromtimestamp(rec["ts"] / 1000.0)
            rec["date"] = dt.strftime("%Y-%m-%d")
            rec["hour"] = dt.hour
            rec["hasRaw"] = rec["ts"] in raw_idx
            rec["isClean"] = _is_clean_record(rec)

        self._records = records
        self._sleep_snapshots = sorted(
            sleep_by_key.values(),
            key=lambda s: str(s.get("date") or s.get("endTs") or s.get("startTs") or ""),
        )
        self._raw_index = raw_idx
        self._source_files = [os.path.basename(p) for p, _ in valid_csv]
        self._merged_sig = dir_sig

    def get_records(self) -> tuple[list[dict], list[str]]:
        with self._lock:
            self._refresh_locked()
            return [dict(r) for r in self._records], list(self._source_files)

    def get_sleep_snapshots(self) -> list[dict]:
        with self._lock:
            self._refresh_locked()
            return [dict(s) for s in self._sleep_snapshots]

    def get_session_detail(self, ts: int) -> dict | None:
        with self._lock:
            self._refresh_locked()
            loc = self._raw_index.get(ts)
            rec = next((r for r in self._records if r["ts"] == ts), None)
        if not loc:
            return None

        json_path, idx = loc
        try:
            with open(json_path, "r", encoding="utf-8") as f:
                payload = json.load(f)
            sess = (payload.get("sessions") or [])[idx]
        except Exception:
            return None

        rr_ms = [float(x) for x in (sess.get("rrMs") or [])]
        rr_contig = [int(x) for x in (sess.get("rrContig") or [])]
        if len(rr_contig) != len(rr_ms):
            rr_contig = [1 if i > 0 else 0 for i in range(len(rr_ms))]

        pairs: list[dict] = []
        valid_diffs: list[float] = []
        valid_rrs: list[float] = []
        for i in range(1, len(rr_ms)):
            is_valid = rr_contig[i] == 1 and 350 <= rr_ms[i] <= 1500 and 350 <= rr_ms[i - 1] <= 1500
            pairs.append({
                "x": round(rr_ms[i - 1], 1),
                "y": round(rr_ms[i], 1),
                "valid": is_valid,
            })
            if is_valid:
                valid_diffs.append(rr_ms[i] - rr_ms[i - 1])
                valid_rrs.append(rr_ms[i])

        sd1 = None
        sd2 = None
        sd_ratio = None
        if len(valid_diffs) >= 2:
            sd1_val = math.sqrt(0.5 * sum(d * d for d in valid_diffs) / len(valid_diffs))
            all_rr = [x for x in rr_ms if 350 <= x <= 1500]
            var_rr = statistics.variance(all_rr) if len(all_rr) >= 2 else 0.0
            sd2_sq = max(0.0, 2.0 * var_rr - sd1_val * sd1_val)
            sd2_val = math.sqrt(sd2_sq)
            sd1 = round(sd1_val, 1)
            sd2 = round(sd2_val, 1)
            sd_ratio = round(sd2_val / sd1_val, 2) if sd1_val > 0.1 else None

        # Detrended 12s PPG preview window starting 5s in (avoids startup filter transient)
        ppg = sess.get("ppg") or []
        ts_arr = sess.get("tsMs") or []
        ppg_preview: list[dict] = []
        if len(ppg) >= 20 and len(ts_arr) == len(ppg):
            t0 = ts_arr[0]
            span_ms = ts_arr[-1] - t0
            start_offset = 5000 if span_ms > 20000 else 0
            start_idx = 0
            for i, t in enumerate(ts_arr):
                if t - t0 >= start_offset:
                    start_idx = i
                    break
            end_offset = ts_arr[start_idx] - t0 + 12000
            end_idx = start_idx
            for i in range(start_idx, len(ts_arr)):
                end_idx = i + 1
                if ts_arr[i] - t0 >= end_offset:
                    break

            sub_ppg = [float(v) for v in ppg[start_idx:end_idx]]
            sub_ts = ts_arr[start_idx:end_idx]
            if len(sub_ppg) >= 5:
                est_hz = (len(sub_ts) - 1) * 1000.0 / max(1.0, (sub_ts[-1] - sub_ts[0]))
                half_win = max(4, int(round(0.6 * est_hz)))
                detrended: list[float] = []
                # Simple O(N) prefix-sum moving average detrend
                pref = [0.0]
                for v in sub_ppg:
                    pref.append(pref[-1] + v)
                for i in range(len(sub_ppg)):
                    lo = max(0, i - half_win)
                    hi = min(len(sub_ppg), i + half_win + 1)
                    ma = (pref[hi] - pref[lo]) / (hi - lo)
                    detrended.append(sub_ppg[i] - ma)

                stride = max(1, len(detrended) // 480)
                t_ref = sub_ts[0]
                for i in range(0, len(detrended), stride):
                    ppg_preview.append({
                        "t": round((sub_ts[i] - t_ref) / 1000.0, 3),
                        "v": round(detrended[i], 1),
                    })

        return {
            "ts": ts,
            "datetimeLocal": (rec or {}).get("datetimeLocal") or sess.get("datetimeLocal"),
            "mode": (rec or {}).get("mode") or sess.get("mode"),
            "sleepState": (rec or {}).get("sleepState") or sess.get("sleepState"),
            "metrics": sess.get("metrics") or {},
            "polarity": sess.get("polarity") or "+",
            "rrMs": [round(x, 1) for x in rr_ms],
            "rrContig": rr_contig,
            "poincare": {
                "pairs": pairs,
                "sd1": sd1,
                "sd2": sd2,
                "sdRatio": sd_ratio,
                "meanRr": round(sum(rr_ms) / len(rr_ms), 1) if rr_ms else None,
                "validPairs": len(valid_diffs),
            },
            "ppgPreview": ppg_preview,
        }


def _match_state_filter(rec: dict, state_filter: str) -> bool:
    if state_filter == "all":
        return True
    if state_filter == "sleep":
        return rec.get("sleepState") == "sleep"
    if state_filter == "awake":
        return rec.get("sleepState") == "awake" or (rec.get("mode") == "auto" and rec.get("sleepState") != "sleep")
    if state_filter == "manual":
        return rec.get("mode") == "manual"
    return True


def _clamp(val: float, lo: float, hi: float) -> float:
    return max(lo, min(hi, val))


def compute_analytics(
    all_records: list[dict],
    time_range: str = "all",
    state_filter: str = "all",
    *,
    tz: tzinfo | None = None,
    sleep_snapshots: list[dict] | None = None,
) -> dict:
    clean_all = [r for r in all_records if r.get("isClean")]
    clean_sleep_all = [r for r in clean_all if r.get("sleepState") == "sleep"]

    # 1. Baseline & SWC normal band from clean sleep history (fallback to all clean if < 3 sleep)
    if len(clean_sleep_all) >= 3:
        base_recs = clean_sleep_all
        baseline_source = "sleep"
    else:
        base_recs = clean_all
        baseline_source = "all"

    baseline = {
        "source": baseline_source,
        "sampleCount": len(base_recs),
        "rmssdBaseline": None,
        "swcLow": None,
        "swcHigh": None,
        "lnMean": None,
        "lnSd": None,
        "rhrBaseline": None,
    }
    if base_recs:
        ln_vals = [math.log(r["rmssd"]) for r in base_recs]
        ln_mean = float(statistics.mean(ln_vals))
        ln_sd = float(statistics.stdev(ln_vals)) if len(ln_vals) >= 2 else 0.18
        eff_sd = max(ln_sd, 0.08)
        baseline.update({
            "rmssdBaseline": round(math.exp(ln_mean), 1),
            "swcLow": round(math.exp(ln_mean - 0.5 * eff_sd), 1),
            "swcHigh": round(math.exp(ln_mean + 0.5 * eff_sd), 1),
            "lnMean": round(ln_mean, 4),
            "lnSd": round(ln_sd, 4),
            "rhrBaseline": round(float(statistics.median([r["bpm"] for r in base_recs])), 1),
        })

    # 2. Range + State filtering anchored at latest record timestamp
    max_ts = all_records[-1]["ts"] if all_records else 0
    range_ms = {
        "24h": 24 * 3600 * 1000,
        "7d": 7 * 24 * 3600 * 1000,
        "30d": 30 * 24 * 3600 * 1000,
    }.get(time_range)

    filtered = []
    for rec in all_records:
        if range_ms is not None and rec["ts"] < max_ts - range_ms:
            continue
        if not _match_state_filter(rec, state_filter):
            continue
        filtered.append(rec)

    clean_filtered = [r for r in filtered if r.get("isClean")]

    # 3. Overnight sleep aggregates
    nights_map: dict[str, list[dict]] = defaultdict(list)
    for rec in clean_filtered:
        if rec.get("sleepState") == "sleep":
            nights_map[_night_key(rec["ts"], tz)].append(rec)

    nights: list[dict] = []
    for night_date in sorted(nights_map.keys()):
        items = sorted(nights_map[night_date], key=lambda x: x["ts"])
        n = len(items)
        half = n // 2
        rmssds = [x["rmssd"] for x in items]
        bpms = [x["bpm"] for x in items]
        sdnns = [x["sdnn"] for x in items if x.get("sdnn") is not None]
        pnn50s = [x["pnn50"] for x in items if x.get("pnn50") is not None]

        first_rmssd = second_rmssd = recovery_delta = recovery_pct = hr_drop = None
        if n >= 4 and half >= 2:
            first_rmssd = round(float(statistics.median([x["rmssd"] for x in items[:half]])), 1)
            second_rmssd = round(float(statistics.median([x["rmssd"] for x in items[half:]])), 1)
            recovery_delta = round(second_rmssd - first_rmssd, 1)
            if first_rmssd > 0:
                recovery_pct = round(((second_rmssd - first_rmssd) / first_rmssd) * 100.0, 1)
            first_hr = float(statistics.median([x["bpm"] for x in items[:half]]))
            second_hr = float(statistics.median([x["bpm"] for x in items[half:]]))
            hr_drop = round(first_hr - second_hr, 1)

        nights.append({
            "night": night_date,
            "count": n,
            "startTime": items[0]["datetimeLocal"][11:16],
            "endTime": items[-1]["datetimeLocal"][11:16],
            "rmssdMedian": round(float(statistics.median(rmssds)), 1),
            "rmssdMean": round(float(statistics.mean(rmssds)), 1),
            "rhrMedian": round(float(statistics.median(bpms)), 1),
            "rhrMin": round(min(bpms), 1),
            "sdnnMedian": round(float(statistics.median(sdnns)), 1) if sdnns else None,
            "pnn50Median": round(float(statistics.median(pnn50s)), 1) if pnn50s else None,
            "firstHalfRmssd": first_rmssd,
            "secondHalfRmssd": second_rmssd,
            "recoveryDelta": recovery_delta,
            "recoveryPct": recovery_pct,
            "hrDrop": hr_drop,
        })

    # 4. Daily aggregates
    daily_map: dict[str, list[dict]] = defaultdict(list)
    for rec in filtered:
        daily_map[rec["date"]].append(rec)

    daily: list[dict] = []
    for d_str in sorted(daily_map.keys()):
        all_d = daily_map[d_str]
        c_d = [x for x in all_d if x.get("isClean")]
        rmssds = [x["rmssd"] for x in c_d]
        bpms = [x["bpm"] for x in c_d]
        sdnns = [x["sdnn"] for x in c_d if x.get("sdnn") is not None]
        pnn50s = [x["pnn50"] for x in c_d if x.get("pnn50") is not None]
        daily.append({
            "date": d_str,
            "totalCount": len(all_d),
            "cleanCount": len(c_d),
            "sleepCount": sum(1 for x in c_d if x.get("sleepState") == "sleep"),
            "rmssdMedian": round(float(statistics.median(rmssds)), 1) if rmssds else None,
            "sdnnMedian": round(float(statistics.median(sdnns)), 1) if sdnns else None,
            "bpmMedian": round(float(statistics.median(bpms)), 1) if bpms else None,
            "pnn50Median": round(float(statistics.median(pnn50s)), 1) if pnn50s else None,
        })

    # 5. 24-hour circadian profile
    hour_map: dict[int, list[dict]] = defaultdict(list)
    for rec in clean_filtered:
        hour_map[rec["hour"]].append(rec)
    hourly: list[dict] = []
    for h in range(24):
        items = hour_map.get(h, [])
        hourly.append({
            "hour": h,
            "label": f"{h:02d}:00",
            "count": len(items),
            "rmssdMedian": round(float(statistics.median([x["rmssd"] for x in items])), 1) if items else None,
            "bpmMedian": round(float(statistics.median([x["bpm"] for x in items])), 1) if items else None,
        })

    # 6. Summary KPIs & Readiness Score (0-100)
    latest_night = nights[-1] if nights else None
    focus_recs = clean_filtered[-12:] if clean_filtered else []
    if latest_night and state_filter in ("all", "sleep"):
        cur_rmssd = latest_night["rmssdMedian"]
        cur_rhr = latest_night["rhrMedian"]
        cur_sdnn = latest_night["sdnnMedian"]
        cur_pnn50 = latest_night["pnn50Median"]
        focus_label = f"最近整夜 ({latest_night['night']}, {latest_night['count']} 条)"
    elif focus_recs:
        cur_rmssd = round(float(statistics.median([x["rmssd"] for x in focus_recs])), 1)
        cur_rhr = round(float(statistics.median([x["bpm"] for x in focus_recs])), 1)
        sdnns = [x["sdnn"] for x in focus_recs if x.get("sdnn") is not None]
        pnn50s = [x["pnn50"] for x in focus_recs if x.get("pnn50") is not None]
        cur_sdnn = round(float(statistics.median(sdnns)), 1) if sdnns else None
        cur_pnn50 = round(float(statistics.median(pnn50s)), 1) if pnn50s else None
        focus_label = f"近期有效记录 ({len(focus_recs)} 条)"
    else:
        cur_rmssd = cur_rhr = cur_sdnn = cur_pnn50 = None
        focus_label = "暂无有效样本"

    score = None
    score_level = "unknown"
    score_label = "数据不足"
    z_rmssd = None
    rhr_delta = None
    if cur_rmssd is not None and baseline["lnMean"] is not None:
        eff_sd = max(baseline["lnSd"] or 0.18, 0.08)
        z_rmssd = (math.log(cur_rmssd) - baseline["lnMean"]) / eff_sd
        comp_hrv = _clamp(78.0 + 18.0 * z_rmssd, 15.0, 100.0)

        rhr_delta = round(cur_rhr - baseline["rhrBaseline"], 1) if (cur_rhr and baseline["rhrBaseline"]) else 0.0
        comp_rhr = _clamp(80.0 - 3.5 * rhr_delta, 15.0, 100.0)

        if latest_night and latest_night.get("recoveryPct") is not None:
            comp_sleep = _clamp(75.0 + 0.8 * latest_night["recoveryPct"], 20.0, 100.0)
        else:
            comp_sleep = 75.0

        clean_ratio = (len(clean_filtered) / len(filtered)) if filtered else 1.0
        beats_list = [x["validBeats"] for x in clean_filtered if x.get("validBeats") is not None]
        med_beats = float(statistics.median(beats_list)) if beats_list else 45.0
        comp_quality = _clamp(60.0 + 40.0 * clean_ratio * min(1.0, med_beats / 45.0), 30.0, 100.0)

        score = int(round(0.50 * comp_hrv + 0.25 * comp_rhr + 0.15 * comp_sleep + 0.10 * comp_quality))
        score = int(_clamp(score, 0, 100))
        if score >= 80:
            score_level, score_label = "optimal", "恢复极佳 · 适合高强度"
        elif score >= 65:
            score_level, score_label = "good", "状态良好 · 常规训练"
        elif score >= 50:
            score_level, score_label = "moderate", "轻度疲劳 · 建议有氧控强度"
        else:
            score_level, score_label = "low", "恢复不足 · 优先休息"

    # 7. Actionable Chinese Advice
    advice: list[dict] = []
    if not clean_filtered:
        advice.append({
            "category": "暂无有效数据",
            "badge": "等待采集",
            "tone": "neutral",
            "text": "当前筛选条件下没有有效的 HRV 测量记录，请佩戴手表静息测量或放宽筛选范围。",
        })
    else:
        # Card 1: Overall autonomic balance
        swc_lo = baseline.get("swcLow")
        swc_hi = baseline.get("swcHigh")
        if cur_rmssd is not None and swc_lo is not None and swc_hi is not None:
            if cur_rmssd >= swc_lo and cur_rmssd <= swc_hi:
                band_desc = f"稳态处于个人正常区间（SWC {swc_lo}–{swc_hi} ms）内，自主神经平衡。"
                tone1 = "good"
                badge1 = "基线稳定"
            elif cur_rmssd > swc_hi:
                band_desc = f"高于个人正常上沿（{swc_hi} ms），副交感恢复活跃。"
                tone1 = "optimal"
                badge1 = "恢复充沛"
            else:
                band_desc = f"低于个人正常下沿（{swc_lo} ms），交感负荷偏高或疲劳尚未完全消退。"
                tone1 = "warn"
                badge1 = "负荷偏高"
            rhr_txt = (
                f"，静息心率 {cur_rhr} bpm（较基线 {'+' if rhr_delta >= 0 else ''}{rhr_delta} bpm）"
                if cur_rhr is not None and rhr_delta is not None
                else ""
            )
            advice.append({
                "category": "自主神经状态",
                "badge": badge1,
                "tone": tone1,
                "text": f"当前窗口 RMSSD 中位数 {cur_rmssd} ms{rhr_txt}。{band_desc}",
            })

        # Card 2: Training / cycling intensity advice
        if score is not None:
            if score >= 80:
                train_txt = "心脏副交感准备度高，可安排节奏骑行、间歇或较长距离耐力训练，运动后注意补水与放松。"
                badge2, tone2 = "适宜进阶强度", "optimal"
            elif score >= 65:
                train_txt = "恢复处于正常稳态，适合 Zone 2 有氧骑行或常规中等负荷训练，保持心率稳定在有氧区间即可。"
                badge2, tone2 = "适合 Zone 2 / 常规", "good"
            elif score >= 50:
                train_txt = "检测到一定恢复压力，今日建议以轻松低心率有氧骑行（Zone 1–2）或缩短时长为主，避免高强度冲刺。"
                badge2, tone2 = "建议低强度恢复", "warn"
            else:
                train_txt = "HRV 显著偏离常态或伴随心率抬升，建议暂停高强度训练，改为主动拉伸、散步并提前入睡。"
                badge2, tone2 = "优先休整", "alert"
            advice.append({
                "category": "骑行与训练建议",
                "badge": badge2,
                "tone": tone2,
                "text": train_txt,
            })

        # Card 3: Overnight recovery trajectory
        if latest_night and latest_night.get("recoveryPct") is not None:
            pct = latest_night["recoveryPct"]
            f_val = latest_night["firstHalfRmssd"]
            s_val = latest_night["secondHalfRmssd"]
            hr_d = latest_night.get("hrDrop") or 0.0
            sdnn_med = latest_night.get("sdnnMedian")
            hr_phrase = (
                f"心率回落 {hr_d:.1f} bpm"
                if hr_d >= 0
                else f"心率微升 {abs(hr_d):.1f} bpm（接近清晨清醒段）"
            )
            if pct >= 5:
                slp_badge, slp_tone = f"后半夜回升 +{pct}%", "optimal"
                slp_msg = f"前半夜 RMSSD {f_val} ms -> 后半夜 {s_val} ms，{hr_phrase}，夜间副交感修复良好。"
            elif pct >= -8:
                slp_badge, slp_tone = f"整夜平稳 ({pct:+.1f}%)", "good"
                slp_msg = f"前半夜 {f_val} ms -> 后半夜 {s_val} ms，{hr_phrase}，整夜自律神经维持较稳水平。"
            else:
                slp_badge, slp_tone = f"后半夜偏低 ({pct:+.1f}%)", "warn"
                slp_msg = f"前半夜 {f_val} ms -> 后半夜 {s_val} ms，{hr_phrase}，清晨段副交感偏低或出现浅睡唤醒，留意睡前作息或酒精/咖啡因影响。"
            if sdnn_med is not None and cur_rmssd and sdnn_med > 1.35 * cur_rmssd:
                slp_msg += f" 夜间 SDNN 中位数 {sdnn_med} ms 高于 RMSSD，反映睡眠阶段切换与自然心率慢波。"
            advice.append({
                "category": "夜间恢复结构",
                "badge": slp_badge,
                "tone": slp_tone,
                "text": slp_msg,
            })

        # Card 4: Baseline maturity & data hygiene
        n_clean = len(clean_all)
        n_nights = len({ _night_key(r["ts"], tz) for r in clean_sleep_all })
        anomalies = sum(1 for r in filtered if not r.get("isClean"))
        if n_nights < 7:
            hygiene = (
                f"当前共累积 {n_clean} 条干净样本（覆盖 {n_nights} 个睡眠夜，已自动屏蔽 {anomalies} 条早期异常/松动记录）。"
                f"个人 lnRMSSD 常模在连续积累 7 晚后会更稳健，当前基线随夜间持续采集自动校准。"
            )
            badge4, tone4 = f"基线校准中 ({n_nights}/7 晚)", "neutral"
        else:
            hygiene = (
                f"已积累 {n_clean} 条干净样本（覆盖 {n_nights} 个睡眠夜，当前视图屏蔽 {anomalies} 条异常记录），"
                f"个人 SWC 稳态带宽已稳定收敛，可重点关注连续 3 天以上的趋势变化。"
            )
            badge4, tone4 = "基线已成熟", "good"
        advice.append({
            "category": "数据质量与基线提示",
            "badge": badge4,
            "tone": tone4,
            "text": hygiene,
        })

    # Table-friendly newest-first list + chart-friendly oldest-first series
    chart_series = [
        {
            "ts": r["ts"],
            "timeShort": r["datetimeLocal"][5:16],
            "datetimeLocal": r["datetimeLocal"],
            "mode": r["mode"],
            "sleepState": r["sleepState"],
            "rmssd": r["rmssd"],
            "sdnn": r["sdnn"],
            "pnn50": r["pnn50"],
            "bpm": r["bpm"],
            "validBeats": r["validBeats"],
            "hz": r["hz"],
            "hasRaw": r["hasRaw"],
            "isClean": r["isClean"],
        }
        for r in filtered
    ]

    span_start = all_records[0]["datetimeLocal"][:16] if all_records else "--"
    span_end = all_records[-1]["datetimeLocal"][:16] if all_records else "--"

    result = {
        "meta": {
            "totalRecords": len(all_records),
            "cleanRecords": len(clean_all),
            "rawRecords": sum(1 for r in all_records if r.get("hasRaw")),
            "filteredCount": len(filtered),
            "filteredCleanCount": len(clean_filtered),
            "spanStart": span_start,
            "spanEnd": span_end,
            "sourceCount": len(all_records),
        },
        "summary": {
            "score": score,
            "scoreLevel": score_level,
            "scoreLabel": score_label,
            "focusLabel": focus_label,
            "rmssd": cur_rmssd,
            "rhr": cur_rhr,
            "sdnn": cur_sdnn,
            "pnn50": cur_pnn50,
            "rhrDelta": rhr_delta,
            "zRmssd": round(z_rmssd, 2) if z_rmssd is not None else None,
            "overnightPct": latest_night.get("recoveryPct") if latest_night else None,
            "overnightText": (
                f"{latest_night['firstHalfRmssd']}->{latest_night['secondHalfRmssd']} ms"
                if latest_night and latest_night.get("firstHalfRmssd") is not None
                else "--"
            ),
        },
        "baseline": baseline,
        "advice": advice,
        "series": chart_series,
        "nights": nights,
        "daily": daily,
        "hourly": hourly,
    }
    resolved_snapshots: list[dict] = []
    if isinstance(sleep_snapshots, list):
        resolved_snapshots = [dict(s) for s in sleep_snapshots if isinstance(s, dict)]
    else:
        resolved_snapshots = [
            dict(r["sleepSummary"]) for r in filtered if isinstance(r.get("sleepSummary"), dict)
        ]
    if resolved_snapshots:
        result["sleepSnapshots"] = sorted(
            resolved_snapshots,
            key=lambda s: str(s.get("date") or s.get("endTs") or s.get("startTs") or ""),
        )
    return result


_SLEEP_ANIMAL_LABELS: dict[str, tuple[str, str, str]] = {
    "koala": ("Koala", "Early / Steady Sleeper", "#34d399"),
    "sheep": ("Sheep", "Balanced Sleeper", "#60a5fa"),
    "penguin": ("Penguin", "Cool / Calm Sleeper", "#38bdf8"),
    "shark": ("Shark", "Short / Alert Sleeper", "#fb7185"),
    "bear": ("Bear", "Solar / Classic Sleeper", "#f5b041"),
    "owl": ("Owl", "Night / Late Sleeper", "#a78bfa"),
    "none": ("None", "Unclassified", "#8ea0b8"),
}


def _esc(val: object) -> str:
    return html.escape(str(val), quote=True)


def _format_duration_hm(minutes: object) -> str:
    val = _to_int(minutes)
    if val is None or val < 0:
        return "--"
    return f"{val // 60}h {val % 60:02d}m"


def _normalize_sleep_snapshots(raw: object) -> list[dict]:
    if not isinstance(raw, list):
        return []
    items = [s for s in raw if isinstance(s, dict)]
    return sorted(
        items,
        key=lambda s: str(s.get("date") or s.get("endTs") or s.get("startTs") or ""),
    )


def render_sleep_snapshots_section(sleep_snapshots: list[dict] | None) -> str:
    """Render self-contained HTML/CSS/SVG section for `sleep_h4` v2.1.0 V6 `sleepSnapshots`.

    Returns an empty string when `sleep_snapshots` is missing or empty so callers
    remain 100% backward compatible with legacy datasets.
    """
    snaps = _normalize_sleep_snapshots(sleep_snapshots)
    if not snaps:
        return ""

    recent7 = snaps[-7:]
    latest = recent7[-1]

    dur_vals = [_to_int(s.get("durationMin")) or 0 for s in recent7]
    eff_vals = [_to_int(s.get("efficiencyPct")) for s in recent7]
    eff_clean = [v for v in eff_vals if v is not None]
    avg_dur = round(sum(dur_vals) / len(dur_vals)) if dur_vals else 0
    avg_eff = round(sum(eff_clean) / len(eff_clean)) if eff_clean else None

    latest_date = _esc(latest.get("date") or "--")
    latest_dur = _to_int(latest.get("durationMin")) or 0
    latest_eff = _to_int(latest.get("efficiencyPct"))
    latest_wakes = _to_int(latest.get("wakeCount"))

    animal_raw = str(latest.get("animal") or "none").strip().lower()
    animal_label, animal_desc, animal_color = _SLEEP_ANIMAL_LABELS.get(
        animal_raw, (animal_raw.title() or "None", "Chronotype", "#8ea0b8")
    )

    stages = latest.get("stages") if isinstance(latest.get("stages"), dict) else {}
    deep_min = max(0, _to_int(stages.get("deepMin")) or 0)
    light_min = max(0, _to_int(stages.get("lightMin")) or 0)
    rem_min = max(0, _to_int(stages.get("remMin")) or 0)
    awake_min = max(0, _to_int(stages.get("awakeMin")) or 0)
    stage_total = deep_min + light_min + rem_min + awake_min

    def _pct(part: int) -> float:
        return (part * 100.0 / stage_total) if stage_total > 0 else 0.0

    deep_pct = _pct(deep_min)
    light_pct = _pct(light_min)
    rem_pct = _pct(rem_min)
    awake_pct = _pct(awake_min)

    noct = latest.get("nocturnalHrv") if isinstance(latest.get("nocturnalHrv"), dict) else {}
    has_noct = bool(noct.get("hasNight")) and _to_float(noct.get("avgRmssd")) is not None
    noct_rmssd = _to_float(noct.get("avgRmssd")) if has_noct else None
    noct_sdnn = _to_float(noct.get("avgSdnn")) if has_noct else None
    noct_bpm = _to_float(noct.get("avgBpm")) if has_noct else None
    noct_score = _to_int(noct.get("recoveryScore")) if has_noct else None
    noct_n = _to_int(noct.get("sampleCount")) or 0
    noct_fb = bool(noct.get("usedFallbackCluster")) if has_noct else False

    # Build 7-day SVG bar chart for sleep duration trend
    svg_w = 640
    svg_h = 200
    pad_l, pad_r, pad_t, pad_b = 44, 18, 22, 42
    plot_w = svg_w - pad_l - pad_r
    plot_h = svg_h - pad_t - pad_b
    max_dur = max(480, max(dur_vals, default=0), 60)
    target_y = pad_t + plot_h * (1.0 - min(1.0, 480.0 / max_dur))
    slot_w = plot_w / max(1, len(recent7))
    bar_w = min(56.0, slot_w * 0.58)

    bar_parts: list[str] = [
        f'<svg class="sleep-trend-svg" viewBox="0 0 {svg_w} {svg_h}" role="img" '
        f'aria-label="7-day sleep duration trend">',
        f'<line x1="{pad_l}" y1="{target_y:.1f}" x2="{svg_w - pad_r}" y2="{target_y:.1f}" '
        f'stroke="#2c3e55" stroke-dasharray="4 4" stroke-width="1"/>',
        f'<text x="{pad_l - 6}" y="{target_y + 4:.1f}" text-anchor="end" '
        f'fill="#8ea0b8" font-size="10">8h</text>',
        f'<line x1="{pad_l}" y1="{pad_t + plot_h:.1f}" x2="{svg_w - pad_r}" y2="{pad_t + plot_h:.1f}" '
        f'stroke="#233044" stroke-width="1"/>',
    ]
    for idx, snap in enumerate(recent7):
        dur = max(0, _to_int(snap.get("durationMin")) or 0)
        eff = _to_int(snap.get("efficiencyPct"))
        d_str = str(snap.get("date") or "")
        short_d = _esc(d_str[5:] if len(d_str) >= 10 else (d_str or f"D{idx + 1}"))
        bar_h = (dur / max_dur) * plot_h if max_dur > 0 else 0.0
        cx = pad_l + slot_w * idx + slot_w / 2.0
        bx = cx - bar_w / 2.0
        by = pad_t + plot_h - bar_h
        fill = "#20d3b6" if dur >= 420 else ("#60a5fa" if dur >= 360 else "#f5b041")
        dur_label = _esc(_format_duration_hm(dur))
        eff_label = f"{eff}%" if eff is not None else "--"
        bar_parts.append(
            f'<rect x="{bx:.1f}" y="{by:.1f}" width="{bar_w:.1f}" height="{max(bar_h, 2.0):.1f}" '
            f'rx="6" fill="{fill}" fill-opacity="0.88">'
            f'<title>{_esc(d_str)}: {dur} min ({dur_label}), Efficiency {eff_label}</title>'
            f'</rect>'
            f'<text x="{cx:.1f}" y="{max(12.0, by - 6):.1f}" text-anchor="middle" '
            f'fill="#e7eef7" font-size="10" font-weight="600">{dur_label}</text>'
            f'<text x="{cx:.1f}" y="{pad_t + plot_h + 16:.1f}" text-anchor="middle" '
            f'fill="#8ea0b8" font-size="11">{short_d}</text>'
            f'<text x="{cx:.1f}" y="{pad_t + plot_h + 31:.1f}" text-anchor="middle" '
            f'fill="#6b809b" font-size="10">{_esc(eff_label)}</text>'
        )
    bar_parts.append("</svg>")
    trend_svg = "\n".join(bar_parts)

    # Stacked sleep stages bar SVG
    stage_segments: list[str] = []
    if stage_total > 0:
        cursor = 0.0
        for cls_name, color, label, mins, pct in (
            ("stage-deep", "#4f46e5", "Deep", deep_min, deep_pct),
            ("stage-light", "#38bdf8", "Light", light_min, light_pct),
            ("stage-rem", "#a78bfa", "REM", rem_min, rem_pct),
            ("stage-awake", "#f59e0b", "Awake", awake_min, awake_pct),
        ):
            if mins <= 0:
                continue
            w = (mins / stage_total) * 100.0
            stage_segments.append(
                f'<rect class="{cls_name}" x="{cursor:.2f}%" y="0" width="{w:.2f}%" height="18" fill="{color}">'
                f'<title>{label}: {mins} min ({pct:.1f}%)</title></rect>'
            )
            cursor += w
    stages_bar_svg = (
        f'<svg class="sleep-stages-bar" viewBox="0 0 100 18" preserveAspectRatio="none" '
        f'width="100%" height="18" role="img" aria-label="Sleep stages breakdown">'
        f'<rect x="0" y="0" width="100" height="18" fill="#17202e"/>'
        f'{"".join(stage_segments)}</svg>'
    )

    if has_noct and noct_rmssd is not None:
        sdnn_txt = f"{noct_sdnn:.1f} ms" if noct_sdnn is not None else "--"
        bpm_txt = f"{noct_bpm:.1f} bpm" if noct_bpm is not None else "--"
        score_txt = f"{noct_score}" if noct_score is not None else "--"
        fb_badge = (
            ' <span class="sleep-chip sleep-chip-warn">fallback cluster</span>'
            if noct_fb
            else ""
        )
        noct_html = (
            f'<div class="sleep-kpi-val">{noct_rmssd:.1f}<span class="sleep-kpi-unit">ms</span></div>'
            f'<div class="sleep-kpi-sub">SDNN {_esc(sdnn_txt)} · HR {_esc(bpm_txt)} · '
            f'Score {_esc(score_txt)} · n={noct_n}{fb_badge}</div>'
        )
    else:
        noct_html = (
            '<div class="sleep-kpi-val sleep-muted">--</div>'
            '<div class="sleep-kpi-sub">No nocturnal HRV recorded</div>'
        )

    rows_html: list[str] = []
    for snap in reversed(recent7):
        d_str = _esc(snap.get("date") or "--")
        dur_m = _to_int(snap.get("durationMin"))
        dur_txt = f"{_format_duration_hm(dur_m)} ({dur_m}m)" if dur_m is not None else "--"
        eff_v = _to_int(snap.get("efficiencyPct"))
        eff_txt = f"{eff_v}%" if eff_v is not None else "--"
        st = snap.get("stages") if isinstance(snap.get("stages"), dict) else {}
        d_m = _to_int(st.get("deepMin")) or 0
        l_m = _to_int(st.get("lightMin")) or 0
        r_m = _to_int(st.get("remMin")) or 0
        a_m = _to_int(st.get("awakeMin")) or 0
        an_raw = str(snap.get("animal") or "none").strip().lower()
        an_label, _, an_color = _SLEEP_ANIMAL_LABELS.get(an_raw, (an_raw.title() or "None", "", "#8ea0b8"))
        nh = snap.get("nocturnalHrv") if isinstance(snap.get("nocturnalHrv"), dict) else {}
        if nh.get("hasNight") and _to_float(nh.get("avgRmssd")) is not None:
            rm_val = _to_float(nh.get("avgRmssd"))
            sc_val = _to_int(nh.get("recoveryScore"))
            sc_str = f" · Score {sc_val}" if sc_val is not None else ""
            nh_txt = f"RMSSD {rm_val:.1f} ms{sc_str}"
        else:
            nh_txt = "--"
        rows_html.append(
            f"<tr>"
            f"<td>{d_str}</td>"
            f"<td>{_esc(dur_txt)}</td>"
            f"<td>{_esc(eff_txt)}</td>"
            f"<td>{d_m} / {l_m} / {r_m} / {a_m} m</td>"
            f'<td><span class="sleep-animal-pill" style="border-color:{an_color};color:{an_color}">'
            f"{_esc(an_label)}</span></td>"
            f"<td>{_esc(nh_txt)}</td>"
            f"</tr>"
        )

    avg_eff_txt = f"{avg_eff}%" if avg_eff is not None else "--"
    latest_eff_txt = f"{latest_eff}%" if latest_eff is not None else "--"
    wakes_txt = f"{latest_wakes} wakes" if latest_wakes is not None else "--"

    return f"""
<section class="sleep-v6-section card" id="sleepSnapshotsSection" data-snapshot-count="{len(snaps)}">
  <div class="sleep-section-head">
    <div>
      <h2>Sleep V6 Snapshots <span class="sleep-tag">sleep_h4 v2.1.0</span></h2>
      <p class="sleep-section-sub">Showing latest {len(recent7)} of {len(snaps)} night(s) · Latest: {latest_date} · 7-day avg: {_esc(_format_duration_hm(avg_dur))} ({_esc(avg_eff_txt)} eff.)</p>
    </div>
    <div class="sleep-animal-badge" data-animal="{_esc(animal_raw)}" style="border-color:{animal_color};color:{animal_color}">
      <span class="sleep-animal-name">{_esc(animal_label)}</span>
      <span class="sleep-animal-desc">{_esc(animal_desc)}</span>
    </div>
  </div>

  <div class="sleep-kpi-grid">
    <div class="sleep-kpi-card">
      <div class="sleep-kpi-label">Sleep Duration</div>
      <div class="sleep-kpi-val">{_esc(_format_duration_hm(latest_dur))}</div>
      <div class="sleep-kpi-sub">{latest_dur} min total</div>
    </div>
    <div class="sleep-kpi-card">
      <div class="sleep-kpi-label">Sleep Efficiency</div>
      <div class="sleep-kpi-val">{_esc(latest_eff_txt)}</div>
      <div class="sleep-kpi-sub">{_esc(wakes_txt)}</div>
    </div>
    <div class="sleep-kpi-card">
      <div class="sleep-kpi-label">Chronotype / Animal</div>
      <div class="sleep-kpi-val" style="color:{animal_color}">{_esc(animal_label)}</div>
      <div class="sleep-kpi-sub">{_esc(animal_desc)}</div>
    </div>
    <div class="sleep-kpi-card">
      <div class="sleep-kpi-label">Nocturnal HRV</div>
      {noct_html}
    </div>
  </div>

  <div class="sleep-charts-grid">
    <div class="sleep-panel">
      <h3>7-Day Sleep Duration Trend</h3>
      {trend_svg}
    </div>
    <div class="sleep-panel">
      <h3>Sleep Stages Breakdown ({latest_date})</h3>
      {stages_bar_svg}
      <div class="sleep-stages-legend">
        <div class="sleep-stage-item"><span class="sleep-dot" style="background:#4f46e5"></span><span>Deep</span><strong>{deep_min}m ({deep_pct:.0f}%)</strong></div>
        <div class="sleep-stage-item"><span class="sleep-dot" style="background:#38bdf8"></span><span>Light</span><strong>{light_min}m ({light_pct:.0f}%)</strong></div>
        <div class="sleep-stage-item"><span class="sleep-dot" style="background:#a78bfa"></span><span>REM</span><strong>{rem_min}m ({rem_pct:.0f}%)</strong></div>
        <div class="sleep-stage-item"><span class="sleep-dot" style="background:#f59e0b"></span><span>Awake</span><strong>{awake_min}m ({awake_pct:.0f}%)</strong></div>
      </div>
    </div>
  </div>

  <div class="sleep-table-wrap">
    <table class="sleep-table">
      <thead>
        <tr>
          <th>Date</th>
          <th>Duration</th>
          <th>Efficiency</th>
          <th>Stages (D / L / R / A)</th>
          <th>Animal</th>
          <th>Nocturnal HRV</th>
        </tr>
      </thead>
      <tbody>
        {"".join(rows_html)}
      </tbody>
    </table>
  </div>
</section>
""".strip()


def render_dashboard_html(
    analytics: dict,
    *,
    title: str = "HRV & Sleep V6 Dashboard · REDMI Watch 5 eSIM",
    sleep_snapshots: list[dict] | None = None,
) -> str:
    """Render a self-contained static HTML dashboard from analytics or export JSON payload."""
    data = analytics if isinstance(analytics, dict) else {}
    summary = data.get("summary") if isinstance(data.get("summary"), dict) else {}
    meta = data.get("meta") if isinstance(data.get("meta"), dict) else {}

    if sleep_snapshots is not None:
        resolved_snaps = sleep_snapshots
    elif isinstance(data.get("sleepSnapshots"), list):
        resolved_snaps = data.get("sleepSnapshots")
    elif isinstance(data.get("records"), list):
        resolved_snaps = [
            r["sleepSummary"] for r in data["records"]
            if isinstance(r, dict) and isinstance(r.get("sleepSummary"), dict)
        ]
    else:
        resolved_snaps = []

    sleep_section = render_sleep_snapshots_section(resolved_snaps)

    score = summary.get("score")
    score_txt = _esc(score) if score is not None else "--"
    score_label = _esc(summary.get("scoreLabel") or "No data")
    rmssd = _to_float(summary.get("rmssd"))
    rhr = _to_float(summary.get("rhr"))
    sdnn = _to_float(summary.get("sdnn"))
    total_records = _to_int(meta.get("totalRecords")) or 0
    clean_records = _to_int(meta.get("cleanRecords")) or 0
    span_start = _esc(meta.get("spanStart") or "--")
    span_end = _esc(meta.get("spanEnd") or "--")

    return f"""<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8" />
  <meta name="viewport" content="width=device-width, initial-scale=1.0" />
  <title>{_esc(title)}</title>
  <style>
    :root {{
      --bg: #080c12;
      --surface: #111823;
      --surface-2: #17202e;
      --border: #233044;
      --text: #e7eef7;
      --muted: #8ea0b8;
      --teal: #20d3b6;
      --blue: #60a5fa;
      --amber: #f5b041;
    }}
    * {{ box-sizing: border-box; margin: 0; padding: 0; }}
    body {{
      font-family: -apple-system, BlinkMacSystemFont, "SF Pro Text", "Helvetica Neue", sans-serif;
      background: radial-gradient(circle at 18% -10%, #132238 0%, var(--bg) 52%);
      color: var(--text);
      min-height: 100vh;
      padding: 20px 24px 40px;
      line-height: 1.5;
    }}
    .container {{ max-width: 1280px; margin: 0 auto; display: flex; flex-direction: column; gap: 18px; }}
    .card {{
      background: var(--surface);
      border: 1px solid var(--border);
      border-radius: 16px;
      padding: 18px;
    }}
    .topbar {{ display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: 12px; }}
    .topbar h1 {{ font-size: 20px; font-weight: 700; }}
    .meta-line {{ font-size: 13px; color: var(--muted); }}
    .kpi-grid {{ display: grid; grid-template-columns: repeat(4, minmax(0, 1fr)); gap: 12px; }}
    @media (max-width: 900px) {{ .kpi-grid {{ grid-template-columns: repeat(2, 1fr); }} }}
    .kpi-card {{
      background: var(--surface);
      border: 1px solid var(--border);
      border-radius: 14px;
      padding: 14px 16px;
    }}
    .kpi-label {{ font-size: 12px; color: var(--muted); font-weight: 600; }}
    .kpi-val {{ font-size: 26px; font-weight: 800; font-variant-numeric: tabular-nums; margin-top: 2px; }}
    .kpi-unit {{ font-size: 13px; font-weight: 500; color: var(--muted); margin-left: 3px; }}
    .kpi-sub {{ font-size: 12px; color: var(--muted); margin-top: 2px; }}
    .sleep-v6-section {{ display: flex; flex-direction: column; gap: 16px; }}
    .sleep-section-head {{ display: flex; flex-wrap: wrap; justify-content: space-between; align-items: center; gap: 12px; }}
    .sleep-section-head h2 {{ font-size: 18px; font-weight: 700; display: flex; align-items: center; gap: 8px; }}
    .sleep-tag {{
      font-size: 11px; font-weight: 600; color: var(--teal);
      background: rgba(32, 211, 182, 0.14); border: 1px solid rgba(32, 211, 182, 0.35);
      border-radius: 999px; padding: 2px 8px;
    }}
    .sleep-section-sub {{ font-size: 12px; color: var(--muted); margin-top: 2px; }}
    .sleep-animal-badge {{
      display: flex; flex-direction: column; align-items: flex-end;
      border: 1px solid var(--border); border-radius: 12px; padding: 6px 12px;
      background: var(--surface-2);
    }}
    .sleep-animal-name {{ font-size: 14px; font-weight: 700; }}
    .sleep-animal-desc {{ font-size: 11px; color: var(--muted); }}
    .sleep-kpi-grid {{ display: grid; grid-template-columns: repeat(4, minmax(0, 1fr)); gap: 12px; }}
    @media (max-width: 900px) {{ .sleep-kpi-grid {{ grid-template-columns: repeat(2, 1fr); }} }}
    .sleep-kpi-card {{
      background: var(--surface-2); border: 1px solid var(--border);
      border-radius: 12px; padding: 12px 14px;
    }}
    .sleep-kpi-label {{ font-size: 12px; color: var(--muted); font-weight: 600; }}
    .sleep-kpi-val {{ font-size: 22px; font-weight: 800; margin-top: 2px; font-variant-numeric: tabular-nums; }}
    .sleep-kpi-unit {{ font-size: 12px; font-weight: 500; color: var(--muted); margin-left: 2px; }}
    .sleep-kpi-sub {{ font-size: 12px; color: var(--muted); margin-top: 2px; }}
    .sleep-muted {{ color: var(--muted); }}
    .sleep-chip {{ font-size: 10px; border-radius: 999px; padding: 1px 6px; border: 1px solid var(--border); }}
    .sleep-chip-warn {{ color: var(--amber); border-color: rgba(245, 176, 65, 0.5); }}
    .sleep-charts-grid {{ display: grid; grid-template-columns: 1.4fr 1fr; gap: 14px; }}
    @media (max-width: 900px) {{ .sleep-charts-grid {{ grid-template-columns: 1fr; }} }}
    .sleep-panel {{
      background: var(--surface-2); border: 1px solid var(--border);
      border-radius: 12px; padding: 14px;
    }}
    .sleep-panel h3 {{ font-size: 14px; font-weight: 600; margin-bottom: 10px; }}
    .sleep-trend-svg {{ width: 100%; height: auto; display: block; }}
    .sleep-stages-bar {{ border-radius: 8px; overflow: hidden; display: block; margin-bottom: 12px; }}
    .sleep-stages-legend {{ display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 8px; }}
    .sleep-stage-item {{ display: flex; align-items: center; gap: 6px; font-size: 12px; color: var(--muted); }}
    .sleep-stage-item strong {{ margin-left: auto; color: var(--text); }}
    .sleep-dot {{ width: 10px; height: 10px; border-radius: 3px; flex-shrink: 0; }}
    .sleep-table-wrap {{ overflow-x: auto; }}
    .sleep-table {{ width: 100%; border-collapse: collapse; font-size: 13px; }}
    .sleep-table th, .sleep-table td {{
      padding: 8px 10px; border-bottom: 1px solid var(--border); text-align: left; white-space: nowrap;
    }}
    .sleep-table th {{ color: var(--muted); font-size: 12px; font-weight: 600; }}
    .sleep-animal-pill {{
      display: inline-block; font-size: 11px; font-weight: 600;
      padding: 1px 8px; border-radius: 999px; border: 1px solid var(--border);
    }}
  </style>
</head>
<body>
  <div class="container">
    <header class="card topbar">
      <div>
        <h1>{_esc(title)}</h1>
        <p class="meta-line">{total_records} records ({clean_records} clean) · {span_start} to {span_end}</p>
      </div>
      <div class="meta-line">{score_label}</div>
    </header>

    <section class="kpi-grid">
      <div class="kpi-card">
        <div class="kpi-label">Readiness Score</div>
        <div class="kpi-val">{score_txt}</div>
        <div class="kpi-sub">{score_label}</div>
      </div>
      <div class="kpi-card">
        <div class="kpi-label">RMSSD</div>
        <div class="kpi-val">{f"{rmssd:.1f}" if rmssd is not None else "--"}<span class="kpi-unit">ms</span></div>
        <div class="kpi-sub">HRV baseline trend</div>
      </div>
      <div class="kpi-card">
        <div class="kpi-label">Resting HR</div>
        <div class="kpi-val">{f"{rhr:.1f}" if rhr is not None else "--"}<span class="kpi-unit">bpm</span></div>
        <div class="kpi-sub">Overnight median</div>
      </div>
      <div class="kpi-card">
        <div class="kpi-label">SDNN</div>
        <div class="kpi-val">{f"{sdnn:.1f}" if sdnn is not None else "--"}<span class="kpi-unit">ms</span></div>
        <div class="kpi-sub">Overall variability</div>
      </div>
    </section>

    {sleep_section}
  </div>
</body>
</html>
"""


def make_handler(store: ExportsStore, html_path: str):
    class DashboardHandler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt: str, *args) -> None:
            pass

        def _send_bytes(
            self,
            code: int,
            content_type: str,
            body: bytes,
            extra_headers: dict[str, str] | None = None,
        ) -> None:
            self.send_response(code)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            if extra_headers:
                for k, v in extra_headers.items():
                    self.send_header(k, v)
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)

        def _send_json(self, code: int, obj: dict) -> None:
            body = json.dumps(obj, ensure_ascii=False).encode("utf-8")
            self._send_bytes(code, "application/json; charset=utf-8", body)

        def do_GET(self) -> None:
            parsed = urllib.parse.urlparse(self.path)
            path = parsed.path

            if path == "/" or path == "/index.html":
                try:
                    with open(html_path, "rb") as f:
                        self._send_bytes(200, "text/html; charset=utf-8", f.read())
                except OSError as exc:
                    self._send_json(500, {"error": f"dashboard html missing: {exc}"})
                return

            if path == "/api/overview":
                qs = urllib.parse.parse_qs(parsed.query)
                time_range = (qs.get("range") or ["all"])[0]
                state_filter = (qs.get("state") or ["all"])[0]
                records, files = store.get_records()
                sleep_snapshots = store.get_sleep_snapshots()
                result = compute_analytics(
                    records,
                    time_range=time_range,
                    state_filter=state_filter,
                    sleep_snapshots=sleep_snapshots or None,
                )
                result["meta"]["exportFiles"] = len(files)
                self._send_json(200, result)
                return

            if path == "/api/export":
                try:
                    from scripts import hrv_open_export
                except ImportError:
                    import hrv_open_export  # type: ignore[no-redef]
                qs = urllib.parse.parse_qs(parsed.query)
                fmt = ((qs.get("format") or [""])[0]).strip().lower()
                time_range = (qs.get("range") or ["all"])[0]
                state_filter = (qs.get("state") or ["all"])[0]
                clean_only = ((qs.get("clean") or ["0"])[0]).strip().lower() in ("1", "true", "yes")
                tz_offset = (qs.get("tz") or [None])[0]
                if fmt not in hrv_open_export.SUPPORTED_FORMATS:
                    self._send_json(
                        400,
                        {
                            "error": f"unsupported format: {fmt!r}",
                            "supported": list(hrv_open_export.SUPPORTED_FORMATS.keys()),
                        },
                    )
                    return
                records, _ = store.get_records()
                try:
                    body, content_type, filename = hrv_open_export.render_export(
                        records,
                        fmt,
                        time_range=time_range,
                        state_filter=state_filter,
                        clean_only=clean_only,
                        tz_offset=tz_offset,
                    )
                except ValueError as exc:
                    self._send_json(400, {"error": str(exc)})
                    return
                self._send_bytes(
                    200,
                    content_type,
                    body,
                    extra_headers={
                        "Content-Disposition": f'attachment; filename="{filename}"',
                    },
                )
                return

            if path.startswith("/api/session/"):
                ts_str = path.rsplit("/", 1)[-1]
                try:
                    ts = int(ts_str)
                except ValueError:
                    self._send_json(400, {"error": "invalid timestamp"})
                    return
                detail = store.get_session_detail(ts)
                if detail is None:
                    self._send_json(404, {"error": "raw session not found"})
                    return
                self._send_json(200, detail)
                return

            self._send_json(404, {"error": "not found"})

    return DashboardHandler


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--host", default=DEFAULT_HOST, help=f"Bind host (default: {DEFAULT_HOST})")
    ap.add_argument("--port", type=int, default=DEFAULT_PORT, help=f"Listen port (default: {DEFAULT_PORT})")
    ap.add_argument("--exports-dir", default=DEFAULT_EXPORTS_DIR, help="Exports directory")
    ap.add_argument("--html-path", default=DEFAULT_HTML_PATH, help="Dashboard HTML path")
    ap.add_argument("--open", action="store_true", help="Open dashboard URL in default browser")
    args = ap.parse_args()

    store = ExportsStore(args.exports_dir)
    records, files = store.get_records()
    server = ThreadingHTTPServer((args.host, args.port), make_handler(store, args.html_path))
    url = f"http://{args.host}:{args.port}"
    print(f"HRV 趋势分析看板已启动：{url}")
    print(f"数据目录：{args.exports_dir}（{len(files)} 个导出文件，合并共 {len(records)} 条唯一记录）")
    if args.open:
        threading.Timer(0.4, lambda: webbrowser.open(url)).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n已停止 HRV 趋势分析看板。")


if __name__ == "__main__":
    main()
