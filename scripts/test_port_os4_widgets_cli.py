#!/usr/bin/env python3
"""Unit tests for scripts/port_os4_widgets.py and build_hybrid_private.py CLI flags."""

from __future__ import annotations

import json
import subprocess
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest.mock import patch

SCRIPTS_DIR = Path(__file__).resolve().parent
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import port_os4_widgets  # noqa: E402
from egmi_res_tool import (  # noqa: E402
    DATA_ALIGN,
    IMAGE_PAD_ALIGN,
    O65M_STOCK_APP_MAX_SIZE,
    RomfsDir,
    RomfsFile,
    build_romfs,
    parse_romfs,
)


def _make_synthetic_romfs(vol_name: str, files: dict[str, bytes]) -> bytes:
    entries = [RomfsFile(name, data) for name, data in sorted(files.items())]
    root = RomfsDir("", entries=entries)
    return build_romfs(vol_name, root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)


def _fake_port_module(res_name: str, extra_bytes: int, replaced_count: int):
    def _port_fn(o65m_root: RomfsDir, grasslte_root: RomfsDir, groups=None, dry_run=False):
        target = o65m_root.get_file(res_name)
        if target is not None:
            o65m_root.set_file(res_name, target.data + (b"\x42" * extra_bytes))
        return {
            "res_stats": {
                res_name: {
                    "replaced": replaced_count,
                    "groups": list(groups or []),
                    "dry_run": dry_run,
                }
            }
        }

    return _port_fn


class TestPortOs4WidgetsCli(unittest.TestCase):
    def setUp(self) -> None:
        self._td = tempfile.TemporaryDirectory(prefix="test_os4_widgets_")
        self.tmp = Path(self._td.name)
        self.o65m_app = self.tmp / "o65m_vela_app.bin"
        self.grasslte_app = self.tmp / "grasslte_vela_app.bin"
        self.out_app = self.tmp / "out_vela_app.bin"
        self.stats_json = self.tmp / "stats.json"

        self.o65m_app.write_bytes(
            _make_synthetic_romfs(
                "o65m_app",
                {
                    "heartrate.res": b"EGMI" + b"\x00" * 60,
                    "weather.res": b"EGMI" + b"\x01" * 60,
                    "sports.res": b"EGMI" + b"\x02" * 60,
                },
            )
        )
        self.grasslte_app.write_bytes(
            _make_synthetic_romfs(
                "grasslte_app",
                {
                    "heartrate.res": b"EGMI" + b"\x10" * 60,
                    "weather.res": b"EGMI" + b"\x11" * 60,
                    "sports.res": b"EGMI" + b"\x12" * 60,
                },
            )
        )

    def tearDown(self) -> None:
        self._td.cleanup()

    def _build_mock_modules(self, extra_bytes: int = 128) -> dict[str, types.ModuleType]:
        m_health = types.ModuleType("port_os4_widgets_health")
        m_health.port_health_widgets = _fake_port_module("heartrate.res", extra_bytes, 3)

        m_wm = types.ModuleType("port_os4_widgets_weather_media")
        m_wm.port_weather_media_widgets = _fake_port_module("weather.res", extra_bytes, 5)

        m_st = types.ModuleType("port_os4_widgets_sports_time")
        m_st.port_sports_time_widgets = _fake_port_module("sports.res", extra_bytes, 2)

        return {
            "port_os4_widgets_health": m_health,
            "port_os4_widgets_weather_media": m_wm,
            "port_os4_widgets_sports_time": m_st,
        }

    def test_arg_parser_defaults(self) -> None:
        parser = port_os4_widgets.build_arg_parser()
        args = parser.parse_args(
            [
                "--o65m-app",
                str(self.o65m_app),
                "--grasslte-app",
                str(self.grasslte_app),
                "--output",
                str(self.out_app),
            ]
        )
        self.assertEqual(args.widgets, "all")
        self.assertFalse(args.dry_run)
        self.assertIsNone(args.stats_json)
        self.assertEqual(args.max_app_size, O65M_STOCK_APP_MAX_SIZE)

    def test_parse_widget_groups(self) -> None:
        self.assertEqual(
            port_os4_widgets.parse_widget_groups("all"),
            ["health", "weather", "media", "sports", "time"],
        )
        self.assertEqual(
            port_os4_widgets.parse_widget_groups("weather,media,weather"),
            ["weather", "media"],
        )
        with self.assertRaises(ValueError):
            port_os4_widgets.parse_widget_groups("unknown_group")
        with self.assertRaises(ValueError):
            port_os4_widgets.parse_widget_groups(" , ")

    def test_group_selection_and_stats_json(self) -> None:
        fake_mods = self._build_mock_modules(extra_bytes=128)
        with patch.dict(sys.modules, fake_mods):
            rc = port_os4_widgets.main(
                [
                    "--o65m-app",
                    str(self.o65m_app),
                    "--grasslte-app",
                    str(self.grasslte_app),
                    "--output",
                    str(self.out_app),
                    "--widgets",
                    "health,weather",
                    "--stats-json",
                    str(self.stats_json),
                ]
            )
        self.assertEqual(rc, 0)
        self.assertTrue(self.out_app.is_file())
        self.assertTrue(self.stats_json.is_file())

        # Verify rebuilt output is a valid ROMFS
        vol, root, _ = parse_romfs(self.out_app.read_bytes(), verify_checksums=True)
        self.assertEqual(vol, "o65m_app")
        self.assertEqual(len(root.get_file("heartrate.res").data), 64 + 128)
        self.assertEqual(len(root.get_file("weather.res").data), 64 + 128)
        self.assertEqual(len(root.get_file("sports.res").data), 64)

        stats = json.loads(self.stats_json.read_text(encoding="utf-8"))
        self.assertEqual(stats["widgets"], ["health", "weather"])
        self.assertTrue(stats["within_budget"])
        self.assertFalse(stats["dry_run"])
        self.assertEqual(stats["total_replaced"], 8)
        statuses = {m["module"]: m["status"] for m in stats["modules"]}
        self.assertEqual(statuses["port_os4_widgets_health"], "ok")
        self.assertEqual(statuses["port_os4_widgets_weather_media"], "ok")
        self.assertEqual(statuses["port_os4_widgets_sports_time"], "skipped_by_filter")

    def test_dry_run_skips_output_write(self) -> None:
        fake_mods = self._build_mock_modules(extra_bytes=64)
        with patch.dict(sys.modules, fake_mods):
            rc = port_os4_widgets.main(
                [
                    "--o65m-app",
                    str(self.o65m_app),
                    "--grasslte-app",
                    str(self.grasslte_app),
                    "--output",
                    str(self.out_app),
                    "--widgets",
                    "all",
                    "--dry-run",
                    "--stats-json",
                    str(self.stats_json),
                ]
            )
        self.assertEqual(rc, 0)
        self.assertFalse(self.out_app.exists())
        stats = json.loads(self.stats_json.read_text(encoding="utf-8"))
        self.assertTrue(stats["dry_run"])
        self.assertEqual(stats["total_replaced"], 10)

    def test_flash_budget_enforcement_fail_and_pass(self) -> None:
        fake_mods = self._build_mock_modules(extra_bytes=2048)
        tiny_budget = 512

        # Fail case: exceeds budget -> non-zero exit code, no output written
        with patch.dict(sys.modules, fake_mods):
            rc_fail = port_os4_widgets.main(
                [
                    "--o65m-app",
                    str(self.o65m_app),
                    "--grasslte-app",
                    str(self.grasslte_app),
                    "--output",
                    str(self.out_app),
                    "--widgets",
                    "all",
                    "--max-app-size",
                    str(tiny_budget),
                    "--stats-json",
                    str(self.stats_json),
                ]
            )
        self.assertNotEqual(rc_fail, 0)
        self.assertFalse(self.out_app.exists())
        stats = json.loads(self.stats_json.read_text(encoding="utf-8"))
        self.assertFalse(stats["within_budget"])

        # Pass case: generous budget -> exit code 0, output written
        with patch.dict(sys.modules, fake_mods):
            rc_pass = port_os4_widgets.main(
                [
                    "--o65m-app",
                    str(self.o65m_app),
                    "--grasslte-app",
                    str(self.grasslte_app),
                    "--output",
                    str(self.out_app),
                    "--widgets",
                    "all",
                    "--max-app-size",
                    str(1024 * 1024),
                ]
            )
        self.assertEqual(rc_pass, 0)
        self.assertTrue(self.out_app.is_file())

    def test_missing_sister_modules_handled_gracefully(self) -> None:
        missing_mods = {
            "port_os4_widgets_health": None,
            "port_os4_widgets_weather_media": None,
            "port_os4_widgets_sports_time": None,
        }
        with patch.dict(sys.modules, missing_mods):
            rc = port_os4_widgets.main(
                [
                    "--o65m-app",
                    str(self.o65m_app),
                    "--grasslte-app",
                    str(self.grasslte_app),
                    "--output",
                    str(self.out_app),
                    "--widgets",
                    "all",
                    "--stats-json",
                    str(self.stats_json),
                ]
            )
        self.assertEqual(rc, 0)
        stats = json.loads(self.stats_json.read_text(encoding="utf-8"))
        for m in stats["modules"]:
            self.assertEqual(m["status"], "unavailable")

    def test_build_hybrid_private_help_exposes_widget_flags(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(SCRIPTS_DIR / "build_hybrid_private.py"), "--help"],
            check=True,
            capture_output=True,
            text=True,
        )
        self.assertIn("--port-os4-widgets", proc.stdout)
        self.assertIn("--os4-widgets-groups", proc.stdout)


    def test_build_release_workflow_enables_port_os4_widgets_for_both_variants(self) -> None:
        wf_path = Path(__file__).resolve().parent.parent / ".github" / "workflows" / "build-release.yml"
        self.assertTrue(wf_path.is_file(), f"Missing {wf_path}")
        raw = wf_path.read_text(encoding="utf-8")
        self.assertGreaterEqual(
            raw.count("--port-os4-widgets"),
            2,
            "build-release.yml must enable --port-os4-widgets for both os4 and os4_private variants",
        )


if __name__ == "__main__":
    unittest.main()
