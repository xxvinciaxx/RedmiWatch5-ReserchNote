#!/usr/bin/env python3
"""Unit and integration tests for Sleep V6 dashboard rendering in scripts/hrv_dashboard.py."""

from __future__ import annotations

from datetime import datetime, timedelta, timezone
from http.server import ThreadingHTTPServer
import json
import os
import tempfile
import threading
import unittest
import urllib.request

from scripts import hrv_dashboard
from scripts import hrv_export_server
from scripts import hrv_open_export


TZ_CST = timezone(timedelta(hours=8))


def _ts_ms(year: int, month: int, day: int, hour: int, minute: int = 0) -> int:
    return int(datetime(year, month, day, hour, minute, 0, tzinfo=TZ_CST).timestamp() * 1000)


def _sample_sleep_snapshot(
    day: int,
    *,
    dur: int = 455,
    eff: int = 96,
    deep: int = 95,
    light: int = 265,
    rem: int = 95,
    awake: int = 15,
    wk: int = 2,
    animal_code: int = 1,
    animal: str = "koala",
    has_hrv: bool = True,
    rmssd: float | None = 62.0,
    sdnn: float | None = 74.0,
    bpm: float | None = 53.0,
    score: int | None = 80,
    sample_count: int = 14,
    fallback: bool = False,
) -> dict:
    date_str = f"2026-04-{day:02d}"
    start_ts = _ts_ms(2026, 4, day - 1, 23, 15)
    end_ts = _ts_ms(2026, 4, day, 7, 5)
    return {
        "schemaVersion": 6,
        "date": date_str,
        "dateYyyymmdd": int(f"202604{day:02d}"),
        "durationMin": dur,
        "startTs": start_ts,
        "endTs": end_ts,
        "efficiencyPct": eff,
        "wakeCount": wk,
        "animalCode": animal_code,
        "animal": animal,
        "stages": {
            "deepMin": deep,
            "lightMin": light,
            "remMin": rem,
            "awakeMin": awake,
        },
        "nocturnalHrv": {
            "hasNight": has_hrv,
            "sampleCount": sample_count if has_hrv else 0,
            "avgRmssd": rmssd if has_hrv else None,
            "avgSdnn": sdnn if has_hrv else None,
            "avgBpm": bpm if has_hrv else None,
            "recoveryScore": score if has_hrv else None,
            "usedFallbackCluster": fallback if has_hrv else False,
        },
    }


def _sample_hrv_records() -> list[dict]:
    rows = [
        (_ts_ms(2026, 4, 15, 2, 0), 58.0, 68.0, 54.0, 50),
        (_ts_ms(2026, 4, 15, 5, 0), 64.0, 74.0, 52.0, 52),
        (_ts_ms(2026, 4, 16, 3, 0), 60.0, 70.0, 55.0, 48),
    ]
    out: list[dict] = []
    for ts, rmssd, sdnn, bpm, beats in rows:
        dt = datetime.fromtimestamp(ts / 1000.0, tz=TZ_CST)
        rec = {
            "ts": ts,
            "datetimeLocal": dt.strftime("%Y-%m-%d %H:%M:%S"),
            "date": dt.strftime("%Y-%m-%d"),
            "hour": dt.hour,
            "mode": "auto",
            "sleepState": "sleep",
            "rmssd": rmssd,
            "sdnn": sdnn,
            "pnn50": 30.0,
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


class TestHrvDashboardSleepV6(unittest.TestCase):
    def test_render_populated_sleep_snapshots(self) -> None:
        snaps = [
            _sample_sleep_snapshot(12, dur=410, eff=92, deep=80, light=240, rem=90, awake=22, animal_code=5, animal="bear", rmssd=55.0),
            _sample_sleep_snapshot(13, dur=430, eff=94, deep=88, light=252, rem=90, awake=18, animal_code=2, animal="sheep", rmssd=58.5),
            _sample_sleep_snapshot(
                14,
                dur=455,
                eff=96,
                deep=95,
                light=265,
                rem=95,
                awake=15,
                wk=2,
                animal_code=1,
                animal="koala",
                rmssd=62.0,
                sdnn=74.0,
                bpm=53.0,
                score=80,
                sample_count=14,
                fallback=True,
            ),
        ]
        analytics = hrv_dashboard.compute_analytics(_sample_hrv_records(), tz=TZ_CST, sleep_snapshots=snaps)
        self.assertIn("sleepSnapshots", analytics)
        self.assertEqual(len(analytics["sleepSnapshots"]), 3)

        page = hrv_dashboard.render_dashboard_html(analytics)
        # Structure & SVG trend
        self.assertIn('id="sleepSnapshotsSection"', page)
        self.assertIn('class="sleep-trend-svg"', page)
        self.assertIn('data-snapshot-count="3"', page)
        self.assertIn("7-Day Sleep Duration Trend", page)
        # Duration (455 min = 7h 35m)
        self.assertIn("7h 35m", page)
        self.assertIn("455 min total", page)
        # Sleep efficiency & wake count
        self.assertIn("96%", page)
        self.assertIn("2 wakes", page)
        # Stages breakdown (deep, light, REM, awake)
        self.assertIn("stage-deep", page)
        self.assertIn("stage-light", page)
        self.assertIn("stage-rem", page)
        self.assertIn("stage-awake", page)
        self.assertIn("95m", page)
        self.assertIn("265m", page)
        self.assertIn("15m", page)
        # Chronotype / sleep animal badge
        self.assertIn('data-animal="koala"', page)
        self.assertIn("Koala", page)
        self.assertIn("Bear", page)
        self.assertIn("Sheep", page)
        # Nocturnal HRV & fallback cluster indicator
        self.assertIn("62.0", page)
        self.assertIn("74.0 ms", page)
        self.assertIn("53.0 bpm", page)
        self.assertIn("Score 80", page)
        self.assertIn("n=14", page)
        self.assertIn("fallback cluster", page)

    def test_render_limits_trend_to_latest_seven_nights(self) -> None:
        snaps = [_sample_sleep_snapshot(d, dur=380 + d * 5, animal="owl", animal_code=6) for d in range(10, 19)]
        section = hrv_dashboard.render_sleep_snapshots_section(snaps)
        self.assertIn('data-snapshot-count="9"', section)
        self.assertIn("Showing latest 7 of 9 night(s)", section)
        # Latest 7 are 2026-04-12 through 2026-04-18
        self.assertNotIn("2026-04-10", section)
        self.assertNotIn("2026-04-11", section)
        self.assertIn("2026-04-12", section)
        self.assertIn("2026-04-18", section)

    def test_render_snapshot_without_nocturnal_hrv(self) -> None:
        snaps = [_sample_sleep_snapshot(20, dur=370, eff=94, deep=70, light=220, rem=80, awake=20, animal_code=3, animal="penguin", has_hrv=False)]
        page = hrv_dashboard.render_dashboard_html({"meta": {}, "summary": {}, "sleepSnapshots": snaps})
        self.assertIn('id="sleepSnapshotsSection"', page)
        self.assertIn("No nocturnal HRV recorded", page)
        self.assertIn("Penguin", page)
        self.assertIn("6h 10m", page)
        self.assertIn("94%", page)

    def test_backward_compatibility_missing_or_empty_sleep_snapshots(self) -> None:
        recs = _sample_hrv_records()
        # Missing sleepSnapshots in compute_analytics
        analytics = hrv_dashboard.compute_analytics(recs, tz=TZ_CST)
        self.assertNotIn("sleepSnapshots", analytics)
        html_missing = hrv_dashboard.render_dashboard_html(analytics)
        self.assertIn("Readiness Score", html_missing)
        self.assertNotIn('id="sleepSnapshotsSection"', html_missing)
        self.assertNotIn("Sleep V6 Snapshots", html_missing)

        # Explicit empty list
        self.assertEqual(hrv_dashboard.render_sleep_snapshots_section([]), "")
        self.assertEqual(hrv_dashboard.render_sleep_snapshots_section(None), "")
        html_empty = hrv_dashboard.render_dashboard_html({**analytics, "sleepSnapshots": []})
        self.assertNotIn('id="sleepSnapshotsSection"', html_empty)
        self.assertIn("<!DOCTYPE html>", html_empty)

    def test_html_escaping_prevents_injection(self) -> None:
        evil_snap = _sample_sleep_snapshot(15, animal="<script>alert(1)</script>")
        evil_snap["date"] = '2026-04-15"><img src=x onerror=alert(1)>'
        section = hrv_dashboard.render_sleep_snapshots_section([evil_snap])
        self.assertNotIn("<script>", section)
        self.assertNotIn("<img src=x", section)
        self.assertIn("&lt;script&gt;", section)

    def test_end_to_end_open_export_to_dashboard_html(self) -> None:
        s1_start = _ts_ms(2026, 4, 14, 23, 15) // 1000
        s1_end = _ts_ms(2026, 4, 15, 7, 5) // 1000
        s2_start = _ts_ms(2026, 4, 15, 23, 45) // 1000
        s2_end = _ts_ms(2026, 4, 16, 6, 30) // 1000
        with tempfile.TemporaryDirectory() as td:
            snap_path = os.path.join(td, hrv_open_export.SLEEP_H4_SNAPSHOT_FILENAME)
            with open(snap_path, "w", encoding="utf-8") as f:
                f.write(
                    f'{{"v":6,"date":20260415,"dur":455,"start":{s1_start},"end":{s1_end},'
                    f'"eff":96,"deep":95,"light":265,"rem":95,"awake":15,"wk":2,"animal":1,'
                    f'"hrv_rmssd":62,"hrv_sdnn":74,"hrv_bpm":53,"hrv_n":14,"hrv_score":80,"hrv_fb":0}}\n'
                )
                f.write(
                    f'{{"v":6,"date":20260416,"dur":390,"start":{s2_start},"end":{s2_end},'
                    f'"eff":91,"deep":72,"light":238,"rem":80,"awake":25,"wk":3,"animal":6,'
                    f'"hrv_rmssd":57,"hrv_sdnn":69,"hrv_bpm":56,"hrv_n":11,"hrv_score":74,"hrv_fb":1}}\n'
                )

            records = hrv_open_export.load_records_from_path(snap_path, tz_offset="+08:00")
            json_bytes, _, _ = hrv_open_export.render_export(records, "json", tz_offset="+08:00")
            exported = json.loads(json_bytes.decode("utf-8"))
            self.assertIn("sleepSnapshots", exported)
            self.assertEqual(len(exported["sleepSnapshots"]), 2)

            # Render directly from hrv_open_export JSON payload
            page = hrv_dashboard.render_dashboard_html(exported)
            self.assertIn('id="sleepSnapshotsSection"', page)
            self.assertIn('data-snapshot-count="2"', page)
            self.assertIn("2026-04-15", page)
            self.assertIn("2026-04-16", page)
            self.assertIn("6h 30m", page)
            self.assertIn("91%", page)
            self.assertIn("Owl", page)
            self.assertIn("Koala", page)
            self.assertIn("57.0", page)
            self.assertIn("fallback cluster", page)

            # Also verify compute_analytics auto-extracts sleepSummary when sleep_snapshots omitted
            analytics = hrv_dashboard.compute_analytics(records, tz=TZ_CST)
            self.assertIn("sleepSnapshots", analytics)
            self.assertEqual(len(analytics["sleepSnapshots"]), 2)

    def test_export_server_passthrough_and_api_overview(self) -> None:
        snap = _sample_sleep_snapshot(18, dur=440, eff=95, animal_code=5, animal="bear", rmssd=61.0)
        with tempfile.TemporaryDirectory() as td:
            batch = {
                "device": "o65m",
                "appVersion": "2.1.0",
                "history": [
                    {
                        "ts": _ts_ms(2026, 4, 18, 6, 30),
                        "mode": "auto",
                        "sleep": 1,
                        "rmssd": 61.0,
                        "sdnn": 72.0,
                        "pnn50": 32.0,
                        "bpm": 54.0,
                        "beats": 50,
                        "hz": 25.0,
                    }
                ],
                "rawSessions": {},
                "sleepSnapshots": [snap],
            }
            hrv_export_server.write_export_bundle(batch, td, export_id="test_v6")

            store = hrv_dashboard.ExportsStore(td)
            self.assertEqual(len(store.get_sleep_snapshots()), 1)
            self.assertEqual(store.get_sleep_snapshots()[0]["animal"], "bear")

            html_path = os.path.join(os.path.dirname(os.path.dirname(__file__)), "dashboard", "index.html")
            server = ThreadingHTTPServer(("127.0.0.1", 0), hrv_dashboard.make_handler(store, html_path))
            port = server.server_address[1]
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                with urllib.request.urlopen(f"http://127.0.0.1:{port}/api/overview", timeout=5) as resp:
                    self.assertEqual(resp.status, 200)
                    data = json.loads(resp.read().decode("utf-8"))
                self.assertIn("sleepSnapshots", data)
                self.assertEqual(data["sleepSnapshots"][0]["durationMin"], 440)
            finally:
                server.shutdown()
                server.server_close()


if __name__ == "__main__":
    unittest.main()
