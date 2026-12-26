#!/usr/bin/env python3
"""Unit and HTTP integration tests for scripts/hrv_open_export.py and /api/export."""

from __future__ import annotations

import csv
from datetime import datetime, timezone, timedelta
from http.server import ThreadingHTTPServer
import io
import json
import os
import tempfile
import threading
import unittest
import urllib.error
import urllib.request
import xml.etree.ElementTree as ET

from scripts import hrv_dashboard
from scripts import hrv_open_export


TZ_CST = timezone(timedelta(hours=8))


def _ts_ms(year: int, month: int, day: int, hour: int, minute: int = 0) -> int:
    dt = datetime(year, month, day, hour, minute, 0, tzinfo=TZ_CST)
    return int(dt.timestamp() * 1000)


def _sample_records() -> list[dict]:
    """Build deterministic multi-day sleep, awake, manual, and anomaly records."""
    rows = [
        # Night 1 (2026-04-10 23:30 -> belongs to wake-up morning 2026-04-11)
        (_ts_ms(2026, 4, 10, 23, 30), "auto", "sleep", 52.0, 60.0, 25.0, 58.0, 48),
        (_ts_ms(2026, 4, 11, 2, 0), "auto", "sleep", 56.0, 64.0, 28.0, 56.0, 50),
        (_ts_ms(2026, 4, 11, 5, 30), "auto", "sleep", 60.0, 68.0, 31.0, 55.0, 52),
        # Day 1 manual check
        (_ts_ms(2026, 4, 11, 9, 15), "manual", "awake", 45.0, 54.0, 20.0, 66.0, 45),
        # Anomaly record (loose strap: bpm=180, rmssd=310, validBeats=8)
        (_ts_ms(2026, 4, 11, 14, 0), "auto", "awake", 310.0, 320.0, 90.0, 180.0, 8),
        # Night 2 (2026-04-12 early morning)
        (_ts_ms(2026, 4, 12, 1, 0), "auto", "sleep", 64.0, 72.0, 35.0, 54.0, 54),
        (_ts_ms(2026, 4, 12, 4, 30), "auto", "sleep", 68.0, 76.0, 38.0, 53.0, 55),
        # Day 3 daytime only (no sleep records -> fallback to morning/day clean)
        (_ts_ms(2026, 4, 13, 8, 30), "manual", "awake", 49.5, 58.5, 22.0, 62.0, 46),
    ]
    out: list[dict] = []
    for ts, mode, slp, rmssd, sdnn, pnn50, bpm, beats in rows:
        dt = datetime.fromtimestamp(ts / 1000.0, tz=TZ_CST)
        rec = {
            "ts": ts,
            "datetimeLocal": dt.strftime("%Y-%m-%d %H:%M:%S"),
            "date": dt.strftime("%Y-%m-%d"),
            "hour": dt.hour,
            "mode": mode,
            "sleepState": slp,
            "rmssd": rmssd,
            "sdnn": sdnn,
            "pnn50": pnn50,
            "bpm": bpm,
            "validBeats": beats,
            "hz": 25.0,
            "rrCount": beats - 1,
            "ppgSamples": 1500,
            "hasRaw": False,
        }
        rec["isClean"] = hrv_dashboard._is_clean_record(rec)
        out.append(rec)
    return out


class TestHrvOpenExport(unittest.TestCase):
    def test_parse_watch_jsonl_seconds_and_fields(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p = os.path.join(td, "hrv_history.jsonl")
            ts_sec = _ts_ms(2026, 4, 12, 3, 15) // 1000
            lines = [
                json.dumps({
                    "ts": ts_sec,
                    "ch": 12,
                    "rmssd": 58.4,
                    "sdnn": 66.2,
                    "pnn50": 30.1,
                    "bpm": 56.2,
                    "beats": 48,
                    "pairs": 46,
                    "slp": 1,
                    "man": 0,
                    "temp": 32.4,
                }),
                json.dumps({
                    "ts": ts_sec + 1800,
                    "rmssd": 42.0,
                    "sdnn": 50.0,
                    "bpm": 68.0,
                    "beats": 40,
                    "slp": 0,
                    "man": 1,
                }),
                "{not valid json",
            ]
            with open(p, "w", encoding="utf-8") as f:
                f.write("\n".join(lines) + "\n")

            recs = hrv_open_export.load_records_from_path(p, tz_offset="+08:00")
            self.assertEqual(len(recs), 2)
            self.assertEqual(recs[0]["ts"], ts_sec * 1000)
            self.assertEqual(recs[0]["sleepState"], "sleep")
            self.assertEqual(recs[0]["mode"], "auto")
            self.assertEqual(recs[0]["validBeats"], 48)
            self.assertEqual(recs[0]["rrCount"], 46)
            self.assertAlmostEqual(recs[0]["tempC"], 32.4)
            self.assertTrue(recs[0]["isClean"])
            self.assertEqual(recs[1]["mode"], "manual")
            self.assertEqual(recs[1]["sleepState"], "awake")

    def test_standard_csv_and_clean_only(self) -> None:
        recs = _sample_records()
        raw_all, ct, fname = hrv_open_export.render_export(recs, "csv", tz_offset="+08:00")
        self.assertEqual(ct, "text/csv; charset=utf-8")
        self.assertEqual(fname, "o65m_hrv_csv_all.csv")
        rows_all = list(csv.DictReader(io.StringIO(raw_all.decode("utf-8"))))
        self.assertEqual(len(rows_all), len(recs))
        self.assertTrue(rows_all[0]["iso8601"].endswith("+08:00"))

        raw_clean, _, _ = hrv_open_export.render_export(recs, "csv", clean_only=True, tz_offset="+08:00")
        rows_clean = list(csv.DictReader(io.StringIO(raw_clean.decode("utf-8"))))
        self.assertEqual(len(rows_clean), len(recs) - 1)
        self.assertTrue(all(r["is_clean"] == "1" for r in rows_clean))

    def test_single_csv_and_raw_json_match_directory(self) -> None:
        ts = _ts_ms(2026, 4, 11, 2)
        with tempfile.TemporaryDirectory() as td:
            summary = os.path.join(td, "hrv_summary_one.csv")
            raw = os.path.join(td, "hrv_raw_one.json")
            with open(summary, "wb") as f:
                f.write(hrv_open_export.export_standard_csv([_sample_records()[1]], tz_offset="+08:00"))
            with open(raw, "w", encoding="utf-8-sig") as f:
                json.dump({"sessions": [{
                    "ts": ts, "mode": "auto", "sleepState": "sleep",
                    "metrics": {"rmssd": 56, "sdnn": 64, "beats": 50, "bpm": 56, "hz": 25},
                    "hasRaw": True, "rrMs": [980, 1000],
                }]}, f)
            for path in (raw, summary, td):
                with self.subTest(path=path):
                    rows = hrv_open_export.load_records_from_path(path, tz_offset="+08:00")
                    self.assertEqual(len(rows), 1)
                    self.assertEqual(rows[0]["hz"], 25)
                    self.assertTrue(rows[0]["isClean"])
                    self.assertEqual(rows[0]["hour"], 2)
                    self.assertEqual(rows[0]["hasRaw"], path != summary)
                    body, _, _ = hrv_open_export.render_export(rows, "json", clean_only=True, tz_offset="Z")
                    exported = json.loads(body)
                    self.assertEqual(exported["records"][0]["date"], "2026-04-10")
                    self.assertEqual(exported["nights"][0]["night"], "2026-04-10")
                    self.assertEqual(exported["records"][0]["hour"], 18)
                    self.assertEqual(rows[0]["date"], "2026-04-11")
                    self.assertEqual(rows[0]["hour"], 2)

    def test_standard_json_schema(self) -> None:
        recs = _sample_records()
        data, ct, fname = hrv_open_export.render_export(recs, "json", time_range="7d", state_filter="sleep", tz_offset="+08:00")
        self.assertEqual(ct, "application/json; charset=utf-8")
        self.assertEqual(fname, "o65m_hrv_json_7d_sleep.json")
        obj = json.loads(data.decode("utf-8"))
        self.assertEqual(obj["schema"], hrv_open_export.EXPORT_SCHEMA_VERSION)
        self.assertEqual(obj["filters"]["range"], "7d")
        self.assertEqual(obj["filters"]["state"], "sleep")
        self.assertEqual(len(obj["records"]), 5)
        self.assertIn("summary", obj)
        self.assertIn("baseline", obj)
        self.assertIn("nights", obj)
        self.assertIn("daily", obj)

    def test_intervals_icu_wellness_csv(self) -> None:
        recs = _sample_records()
        data, ct, fname = hrv_open_export.render_export(recs, "intervals", tz_offset="+08:00")
        self.assertEqual(ct, "text/csv; charset=utf-8")
        self.assertEqual(fname, "o65m_hrv_intervals_all.csv")

        text = data.decode("utf-8")
        lines = text.strip().splitlines()
        self.assertEqual(lines[0], "date,hrv,hrvSDNN,restingHR,readiness")

        rows = {r["date"]: r for r in csv.DictReader(io.StringIO(text))}
        # 2026-04-10 23:30 is attributed to wake-up morning 2026-04-11
        self.assertNotIn("2026-04-10", rows)
        self.assertIn("2026-04-11", rows)
        # Median of [52.0, 56.0, 60.0] = 56.0, SDNN median = 64.0, RHR median = 56
        self.assertEqual(rows["2026-04-11"]["hrv"], "56.0")
        self.assertEqual(rows["2026-04-11"]["hrvSDNN"], "64.0")
        self.assertEqual(rows["2026-04-11"]["restingHR"], "56")
        self.assertTrue(0 <= int(rows["2026-04-11"]["readiness"]) <= 100)

        # 2026-04-12 median of [64.0, 68.0] = 66.0
        self.assertEqual(rows["2026-04-12"]["hrv"], "66.0")
        # 2026-04-13 daytime fallback
        self.assertEqual(rows["2026-04-13"]["hrv"], "49.5")
        self.assertEqual(rows["2026-04-13"]["restingHR"], "62")

    def test_apple_health_xml_well_formed(self) -> None:
        recs = _sample_records()
        data, ct, fname = hrv_open_export.render_export(recs, "apple_health", tz_offset="+08:00")
        self.assertEqual(ct, "application/xml; charset=utf-8")
        self.assertEqual(fname, "o65m_hrv_apple_health_all.xml")

        text = data.decode("utf-8")
        self.assertTrue(text.startswith('<?xml version="1.0" encoding="UTF-8"?>'))
        self.assertIn("<!DOCTYPE HealthData>", text)

        root = ET.fromstring(data)
        self.assertEqual(root.tag, "HealthData")
        self.assertEqual(root.attrib.get("locale"), "zh_CN")

        records = root.findall("Record")
        sdnn_recs = [e for e in records if e.attrib.get("type") == "HKQuantityTypeIdentifierHeartRateVariabilitySDNN"]
        hr_recs = [e for e in records if e.attrib.get("type") == "HKQuantityTypeIdentifierHeartRate"]
        # 7 clean records (anomaly excluded)
        self.assertEqual(len(sdnn_recs), 7)
        self.assertEqual(len(hr_recs), 7)
        self.assertEqual(sdnn_recs[0].attrib["sourceName"], hrv_open_export.SOURCE_DEVICE_NAME)
        self.assertEqual(sdnn_recs[0].attrib["unit"], "ms")
        self.assertTrue(sdnn_recs[0].attrib["startDate"].endswith("+0800"))
        meta_keys = {m.attrib["key"]: m.attrib["value"] for m in sdnn_recs[0].findall("MetadataEntry")}
        self.assertEqual(meta_keys.get("HKWasUserEntered"), "0")
        self.assertEqual(meta_keys.get("o65m_rmssd_ms"), "52.0")

    def test_health_connect_json_schema(self) -> None:
        recs = _sample_records()
        data, ct, fname = hrv_open_export.render_export(recs, "health_connect", tz_offset="+08:00")
        self.assertEqual(ct, "application/json; charset=utf-8")
        self.assertEqual(fname, "o65m_hrv_health_connect_all.json")

        obj = json.loads(data.decode("utf-8"))
        self.assertEqual(obj["schema"], hrv_open_export.HEALTH_CONNECT_SCHEMA_VERSION)
        self.assertEqual(len(obj["heartRateVariabilityRmssdRecords"]), 7)
        self.assertEqual(len(obj["heartRateRecords"]), 7)

        first_hrv = obj["heartRateVariabilityRmssdRecords"][0]
        self.assertEqual(first_hrv["zoneOffset"], "+08:00")
        self.assertEqual(first_hrv["heartRateVariabilityMillis"], 52.0)
        self.assertEqual(first_hrv["metadata"]["recordingMethod"], "RECORDING_METHOD_AUTOMATICALLY_RECORDED")

        manual_hrv = [x for x in obj["heartRateVariabilityRmssdRecords"] if x["heartRateVariabilityMillis"] == 45.0][0]
        self.assertEqual(manual_hrv["metadata"]["recordingMethod"], "RECORDING_METHOD_ACTIVELY_RECORDED")

    def test_cli_offline_export_from_jsonl(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            src = os.path.join(td, "hrv_history.jsonl")
            out_file = os.path.join(td, "out", "wellness.csv")
            with open(src, "w", encoding="utf-8") as f:
                f.write(json.dumps({
                    "ts": _ts_ms(2026, 4, 15, 2, 0) // 1000,
                    "rmssd": 61.5,
                    "sdnn": 70.0,
                    "pnn50": 33.0,
                    "bpm": 55.0,
                    "beats": 50,
                    "slp": 1,
                    "man": 0,
                }) + "\n")
            rc = hrv_open_export.main(["-i", src, "-f", "intervals", "-o", out_file, "--tz-offset", "+08:00"])
            self.assertEqual(rc, 0)
            self.assertTrue(os.path.isfile(out_file))
            with open(out_file, "r", encoding="utf-8") as f:
                content = f.read()
            self.assertIn("2026-04-15,61.5,70.0,55,", content)

    def test_http_api_export_endpoint(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            csv_path = os.path.join(td, "hrv_summary_test.csv")
            with open(csv_path, "w", encoding="utf-8", newline="") as f:
                w = csv.writer(f)
                w.writerow([
                    "timestamp_ms", "datetime_local", "mode", "sleep_state",
                    "rmssd_ms", "sdnn_ms", "pnn50_pct", "bpm", "valid_beats", "sample_rate_hz",
                ])
                for r in _sample_records():
                    w.writerow([
                        r["ts"], r["datetimeLocal"], r["mode"], r["sleepState"],
                        r["rmssd"], r["sdnn"], r["pnn50"], r["bpm"], r["validBeats"], r["hz"],
                    ])

            store = hrv_dashboard.ExportsStore(td)
            html_path = os.path.join(os.path.dirname(os.path.dirname(__file__)), "dashboard", "index.html")
            server = ThreadingHTTPServer(("127.0.0.1", 0), hrv_dashboard.make_handler(store, html_path))
            port = server.server_address[1]
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                for fmt, expected_ext in [
                    ("csv", ".csv"),
                    ("json", ".json"),
                    ("intervals", ".csv"),
                    ("apple_health", ".xml"),
                    ("health_connect", ".json"),
                ]:
                    url = f"http://127.0.0.1:{port}/api/export?format={fmt}&range=all&state=all&tz=%2B08:00"
                    with urllib.request.urlopen(url, timeout=5) as resp:
                        self.assertEqual(resp.status, 200)
                        disp = resp.headers.get("Content-Disposition") or ""
                        self.assertIn("attachment;", disp)
                        self.assertIn(expected_ext, disp)
                        body = resp.read()
                        self.assertGreater(len(body), 20)

                for invalid in ("range=1h", "state=slepp"):
                    with self.assertRaises(urllib.error.HTTPError) as ctx:
                        urllib.request.urlopen(f"http://127.0.0.1:{port}/api/export?format=csv&{invalid}", timeout=5)
                    self.assertEqual(ctx.exception.code, 400)

                # Invalid format -> 400 JSON
                bad_url = f"http://127.0.0.1:{port}/api/export?format=fit"
                with self.assertRaises(urllib.error.HTTPError) as ctx:
                    urllib.request.urlopen(bad_url, timeout=5)
                self.assertEqual(ctx.exception.code, 400)
                err_payload = json.loads(ctx.exception.read().decode("utf-8"))
                self.assertIn("supported", err_payload)
                self.assertIn("intervals", err_payload["supported"])

                # Dashboard HTML includes export controls
                with urllib.request.urlopen(f"http://127.0.0.1:{port}/", timeout=5) as resp:
                    html = resp.read().decode("utf-8")
                    self.assertIn('id="exportFormat"', html)
                    self.assertIn('id="exportBtn"', html)
                    self.assertIn("/api/export?", html)
            finally:
                server.shutdown()
                server.server_close()

    def test_parse_sleep_h4_v6_jsonl_exact_format(self) -> None:
        """Exact byte format emitted by sleep_h4_format_export_jsonl() in sleep_parser.h."""
        start_sec = _ts_ms(2026, 4, 14, 23, 15) // 1000
        end_sec = _ts_ms(2026, 4, 15, 7, 5) // 1000
        # Exact C formatter output (no spaces, key order matches sleep_parser.h lines 901-939)
        line_with_hrv = (
            f'{{"v":6,"date":20260415,"dur":455,"start":{start_sec},"end":{end_sec},'
            f'"eff":96,"deep":95,"light":265,"rem":95,"awake":15,"wk":2,"animal":1,'
            f'"hrv_rmssd":62,"hrv_sdnn":74,"hrv_bpm":53,"hrv_n":14,"hrv_score":80,"hrv_fb":0}}\n'
        )
        start2 = _ts_ms(2026, 4, 16, 0, 10) // 1000
        end2 = _ts_ms(2026, 4, 16, 6, 40) // 1000
        line_no_hrv = (
            f'{{"v":6,"date":20260416,"dur":370,"start":{start2},"end":{end2},'
            f'"eff":94,"deep":70,"light":220,"rem":80,"awake":20,"wk":3,"animal":2,"hrv_n":0}}\n'
        )
        with tempfile.TemporaryDirectory() as td:
            p = os.path.join(td, hrv_open_export.SLEEP_H4_SNAPSHOT_FILENAME)
            with open(p, "w", encoding="utf-8") as f:
                f.write(line_with_hrv + line_no_hrv)

            recs = hrv_open_export.load_records_from_path(p, tz_offset="+08:00")
            self.assertEqual(len(recs), 2)

            r0 = recs[0]
            self.assertEqual(r0["ts"], end_sec * 1000)
            self.assertEqual(r0["source"], "sleep_h4_v6")
            self.assertEqual(r0["mode"], "auto")
            self.assertEqual(r0["sleepState"], "sleep")
            self.assertEqual(r0["rmssd"], 62.0)
            self.assertEqual(r0["sdnn"], 74.0)
            self.assertEqual(r0["bpm"], 53.0)
            self.assertTrue(r0["isClean"])

            s0 = r0["sleepSummary"]
            self.assertEqual(s0["schemaVersion"], 6)
            self.assertEqual(s0["date"], "2026-04-15")
            self.assertEqual(s0["dateYyyymmdd"], 20260415)
            self.assertEqual(s0["durationMin"], 455)
            self.assertEqual(s0["efficiencyPct"], 96)
            self.assertEqual(s0["wakeCount"], 2)
            self.assertEqual(s0["animalCode"], 1)
            self.assertEqual(s0["animal"], "koala")
            self.assertEqual(s0["stages"], {
                "deepMin": 95, "lightMin": 265, "remMin": 95, "awakeMin": 15,
            })
            self.assertEqual(s0["nocturnalHrv"], {
                "hasNight": True,
                "sampleCount": 14,
                "avgRmssd": 62.0,
                "avgSdnn": 74.0,
                "avgBpm": 53.0,
                "recoveryScore": 80,
                "usedFallbackCluster": False,
            })

            r1 = recs[1]
            self.assertEqual(r1["ts"], end2 * 1000)
            self.assertIsNone(r1["rmssd"])
            self.assertIsNone(r1["bpm"])
            self.assertFalse(r1["isClean"])
            self.assertEqual(r1["sleepSummary"]["animal"], "sheep")
            self.assertFalse(r1["sleepSummary"]["nocturnalHrv"]["hasNight"])
            self.assertEqual(r1["sleepSummary"]["nocturnalHrv"]["sampleCount"], 0)

    def test_sleep_v6_malformed_and_partial_lines(self) -> None:
        start_sec = _ts_ms(2026, 4, 17, 23, 0) // 1000
        end_sec = _ts_ms(2026, 4, 18, 6, 30) // 1000
        good_line = (
            f'{{"v":6,"date":20260418,"dur":430,"start":{start_sec},"end":{end_sec},'
            f'"eff":95,"deep":85,"light":255,"rem":90,"awake":20,"wk":1,"animal":3,'
            f'"hrv_rmssd":55,"hrv_sdnn":65,"hrv_bpm":56,"hrv_n":10,"hrv_score":75,"hrv_fb":1}}'
        )
        lines = [
            "",
            "   ",
            "{truncated",
            '{"v":6,"date":20260418,"dur":400',
            "[]",
            '"just a string"',
            '{"v":5,"date":20260418,"dur":400}',
            '{"v":6,"date":99999999,"dur":0,"start":0,"end":0,"hrv_n":0}',
            good_line,
            '{"v":6,"date":20260419,"dur":300,"hrv_n":0}',  # valid date-only fallback
        ]
        with tempfile.TemporaryDirectory() as td:
            p = os.path.join(td, hrv_open_export.SLEEP_H4_SNAPSHOT_FILENAME)
            with open(p, "w", encoding="utf-8") as f:
                f.write("\n".join(lines) + "\n")

            v6_recs = hrv_open_export.parse_sleep_v6_jsonl(p, tz=TZ_CST)
            self.assertEqual(len(v6_recs), 2)
            self.assertEqual(v6_recs[0]["sleepSummary"]["animal"], "penguin")
            self.assertTrue(v6_recs[0]["sleepSummary"]["nocturnalHrv"]["usedFallbackCluster"])
            self.assertEqual(v6_recs[1]["date"], "2026-04-19")
            self.assertEqual(v6_recs[1]["sleepSummary"]["durationMin"], 300)

            all_recs = hrv_open_export.load_records_from_path(p, tz_offset="+08:00")
            self.assertEqual(len(all_recs), 2)

    def test_sleep_v6_mixed_directory_and_exports(self) -> None:
        s_start = _ts_ms(2026, 4, 19, 23, 0) // 1000
        s_end = _ts_ms(2026, 4, 20, 6, 45) // 1000
        legacy_ts = _ts_ms(2026, 4, 20, 9, 0) // 1000
        with tempfile.TemporaryDirectory() as td:
            snap_path = os.path.join(td, hrv_open_export.SLEEP_H4_SNAPSHOT_FILENAME)
            hist_path = os.path.join(td, "hrv_history.jsonl")
            with open(snap_path, "w", encoding="utf-8") as f:
                f.write(
                    f'{{"v":6,"date":20260420,"dur":450,"start":{s_start},"end":{s_end},'
                    f'"eff":97,"deep":100,"light":250,"rem":100,"awake":15,"wk":1,"animal":1,'
                    f'"hrv_rmssd":68,"hrv_sdnn":80,"hrv_bpm":52,"hrv_n":16,"hrv_score":85,"hrv_fb":0}}\n'
                )
            with open(hist_path, "w", encoding="utf-8") as f:
                f.write(json.dumps({
                    "ts": legacy_ts, "rmssd": 48.0, "sdnn": 55.0, "bpm": 64.0, "beats": 46, "slp": 0, "man": 1,
                }) + "\n")

            recs = hrv_open_export.load_records_from_path(td, tz_offset="+08:00")
            self.assertEqual(len(recs), 2)

            # Standard JSON preserves sleepSnapshots + round-trips cleanly
            json_bytes, _, _ = hrv_open_export.render_export(recs, "json", tz_offset="+08:00")
            exported = json.loads(json_bytes.decode("utf-8"))
            self.assertIn("sleepSnapshots", exported)
            self.assertEqual(len(exported["sleepSnapshots"]), 1)
            self.assertEqual(exported["sleepSnapshots"][0]["stages"]["deepMin"], 100)

            rt_path = os.path.join(td, "exported.json")
            with open(rt_path, "wb") as f:
                f.write(json_bytes)
            rt_recs = hrv_open_export.load_records_from_path(rt_path, tz_offset="+08:00")
            self.assertEqual(len(rt_recs), 2)
            self.assertEqual(rt_recs[0]["sleepSummary"]["nocturnalHrv"]["avgRmssd"], 68.0)

            # Legacy-only export omits sleepSnapshots for backwards compatibility
            legacy_json, _, _ = hrv_open_export.render_export(_sample_records(), "json", tz_offset="+08:00")
            self.assertNotIn("sleepSnapshots", json.loads(legacy_json.decode("utf-8")))

            # Downstream formats work seamlessly
            iv_bytes, _, _ = hrv_open_export.render_export(recs, "intervals", tz_offset="+08:00")
            self.assertIn("2026-04-20,68.0,80.0,52,", iv_bytes.decode("utf-8"))
            ah_bytes, _, _ = hrv_open_export.render_export(recs, "apple_health", tz_offset="+08:00")
            ET.fromstring(ah_bytes)
            hc_bytes, _, _ = hrv_open_export.render_export(recs, "health_connect", tz_offset="+08:00")
            hc_obj = json.loads(hc_bytes.decode("utf-8"))
            self.assertEqual(len(hc_obj["heartRateVariabilityRmssdRecords"]), 2)


if __name__ == "__main__":
    unittest.main()
