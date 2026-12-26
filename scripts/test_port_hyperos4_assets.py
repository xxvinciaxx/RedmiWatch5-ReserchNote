#!/usr/bin/env python3
"""Unit tests for Sprint 2 HyperOS 4 (grasslte) asset porting flags in port_hyperos4_assets.py."""

from __future__ import annotations

import io
import json
import struct
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from patch_quickapp_romfs import (  # noqa: E402
    DATA_ALIGN,
    IMAGE_PAD_ALIGN,
    STOCK_QUICKAPP_MAX_SIZE,
    RomfsDir,
    RomfsFile,
    build_romfs,
    parse_romfs,
    verify_quickapp_romfs,
)
from port_hyperos4_assets import (  # noqa: E402
    CALC_RPK_NAME,
    COMMON_SYSTEM_SOUNDS,
    LV_COLOR_FORMAT_I8,
    LVGL_V9_MAGIC,
    O65M_STOCK_APP_MAX_SIZE,
    O65M_STOCK_MISC_MAX_SIZE,
    OPTIONAL_NEW_OS4_SOUNDS,
    extract_os40anim,
    main as port_main,
    patch_app_os40anim,
    patch_misc_sounds,
    patch_quickapp_calculator_rpk,
)

REAL_O65M_DIR = Path("/working_dir/c_815e110fddb7e3d5/o65m_stock")
REAL_GRASSLTE_DIR = Path("/working_dir/c_815e110fddb7e3d5/grasslte/bins")


def _make_lvgl_i8_rle_frame(w: int = 480, h: int = 480, payload: bytes = b"\x00" * 64) -> bytes:
    hdr = struct.pack("<BBHHHHH", LVGL_V9_MAGIC, LV_COLOR_FORMAT_I8, 8, w, h, w, 0)
    return hdr + payload


def _make_rpk(pkg: str, name: str, version_name: str, version_code: int, extra: bytes = b"") -> bytes:
    buf = io.BytesIO()
    manifest = {
        "package": pkg,
        "name": name,
        "versionName": version_name,
        "versionCode": version_code,
        "minPlatformVersion": 1000,
        "config": {"designWidth": 466},
    }
    with zipfile.ZipFile(buf, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("manifest.json", json.dumps(manifest))
        if extra:
            zf.writestr("payload.bin", extra)
    return buf.getvalue()


def _make_synthetic_fixtures(base: Path) -> tuple[Path, Path]:
    o65m_dir = base / "o65m"
    grass_dir = base / "grasslte"
    o65m_dir.mkdir(parents=True, exist_ok=True)
    grass_dir.mkdir(parents=True, exist_ok=True)

    # Synthetic grasslte vela_misc.bin with media/ + activities/os40anim/
    g_misc_root = RomfsDir(name="")
    g_media = RomfsDir(name="media")
    for sname in COMMON_SYSTEM_SOUNDS:
        g_media.entries.append(RomfsFile(name=sname, data=b"OS4:" + sname.encode("utf-8")))
    for sname in OPTIONAL_NEW_OS4_SOUNDS:
        g_media.entries.append(RomfsFile(name=sname, data=b"NEW:" + b"X" * 2048))
    g_misc_root.entries.append(g_media)

    g_act = RomfsDir(name="activities")
    g_os40 = RomfsDir(name="os40anim")
    for i in range(4):
        g_os40.entries.append(
            RomfsFile(name=f"blue{i + 1}.bin", data=_make_lvgl_i8_rle_frame(payload=bytes([i]) * 256))
        )
    g_act.entries.append(g_os40)
    g_misc_root.entries.append(g_act)
    (grass_dir / "vela_misc.bin").write_bytes(
        build_romfs("misc", g_misc_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    )

    # Synthetic o65m vela_misc.bin with common sounds + preserved o65m-only audio
    o_misc_root = RomfsDir(name="")
    o_media = RomfsDir(name="media")
    for sname in COMMON_SYSTEM_SOUNDS:
        o_media.entries.append(RomfsFile(name=sname, data=b"OLD:" + sname.encode("utf-8")))
    for keep in ("yogo.mp3", "pink_noise.wav", "abdominal.mp3", "box.mp3", "buzz.mp3"):
        o_media.entries.append(RomfsFile(name=keep, data=b"KEEP:" + keep.encode("utf-8")))
    o_misc_root.entries.append(o_media)
    (o65m_dir / "vela_misc.bin").write_bytes(
        build_romfs("misc", o_misc_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    )

    # Synthetic o65m vela_app.bin
    o_app_root = RomfsDir(name="")
    o_app_root.entries.append(RomfsFile(name="dummy.bin", data=b"APP" * 64))
    (o65m_dir / "vela_app.bin").write_bytes(
        build_romfs("image", o_app_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    )

    # Synthetic grasslte vela_quickapp.bin with com.example.calculator.vela.rpk
    calc_rpk = _make_rpk("com.example.calculator.vela", "科学计算器", "1.6.1", 8, extra=b"C" * 512)
    g_qa_root = RomfsDir(name="")
    g_qa_root.entries.append(RomfsFile(name=CALC_RPK_NAME, data=calc_rpk))
    (grass_dir / "vela_quickapp.bin").write_bytes(
        build_romfs("quickapp", g_qa_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    )

    # Synthetic o65m vela_quickapp.bin with stock calc + orphaned duplicate RPK
    stock_calc = _make_rpk("com.vela.calculator", "计算器", "1.0.9", 10)
    orphan_rpk = _make_rpk("com.orphan.dup", "Orphan", "1.0.0", 1, extra=b"O" * 1024)
    o_qa_root = RomfsDir(name="")
    o_qa_root.entries.append(RomfsFile(name="com.vela.calculator.release.1.0.9.rpk", data=stock_calc))
    o_qa_root.entries.append(RomfsFile(name="com.orphan.dup.rpk", data=orphan_rpk))
    rpk_info = {
        "appList": [
            {
                "fileName": "com.vela.calculator.release.1.0.9.rpk",
                "package": "com.vela.calculator",
                "versionName": "1.0.9",
                "versionCode": 10,
            }
        ]
    }
    o_qa_root.entries.append(RomfsFile(name="rpk_info.json", data=json.dumps(rpk_info).encode("utf-8")))
    (o65m_dir / "vela_quickapp.bin").write_bytes(
        build_romfs("quickapp", o_qa_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    )

    return o65m_dir, grass_dir


class TestPortHyperOS4AssetsSynthetic(unittest.TestCase):
    def test_extract_os40anim_and_invalid_header(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            _, grass_dir = _make_synthetic_fixtures(base)
            out_dir, stats = extract_os40anim(grass_dir, base / "out_os40")
            self.assertEqual(stats["count"], 4)
            self.assertEqual(len(list(out_dir.glob("*.bin"))), 4)

            # Corrupt LVGL header must raise ValueError
            bad_root = RomfsDir(name="")
            act = RomfsDir(name="activities")
            os40 = RomfsDir(name="os40anim")
            os40.entries.append(RomfsFile(name="bad.bin", data=b"\x00" * 32))
            act.entries.append(os40)
            bad_root.entries.append(act)
            bad_grass = base / "bad_grass"
            bad_grass.mkdir()
            (bad_grass / "vela_misc.bin").write_bytes(build_romfs("misc", bad_root))
            with self.assertRaisesRegex(ValueError, "unexpected LVGL header"):
                extract_os40anim(bad_grass, base / "bad_out")

    def test_patch_app_os40anim_success_and_ceiling_enforcement(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            o65m_dir, grass_dir = _make_synthetic_fixtures(base)
            out_bin = base / "vela_app.bin"
            patch_app_os40anim(o65m_dir, grass_dir, out_bin, export_dir=base / "exported")
            self.assertTrue(out_bin.is_file())
            self.assertEqual(len(list((base / "exported").glob("*.bin"))), 4)

            _, root, stats = parse_romfs(out_bin.read_bytes(), verify_checksums=True)
            self.assertEqual(stats["unaligned_files"], 0)
            os40 = root.get_dir("activities").get_dir("os40anim")
            self.assertIsNotNone(os40)
            self.assertEqual(len(os40.entries), 4)

            # Strict ceiling enforcement must raise ValueError
            with self.assertRaisesRegex(ValueError, "exceeds ceiling"):
                patch_app_os40anim(o65m_dir, grass_dir, base / "too_small.bin", max_size=2048)

    def test_patch_quickapp_calculator_rpk_and_ceiling_enforcement(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            o65m_dir, grass_dir = _make_synthetic_fixtures(base)
            out_bin = base / "vela_quickapp.bin"
            patch_quickapp_calculator_rpk(o65m_dir, grass_dir, out_bin, export_dir=base / "rpk")
            info = verify_quickapp_romfs(out_bin.read_bytes())
            self.assertIn("com.example.calculator.vela", info["packages"])
            self.assertIn("com.vela.calculator", info["packages"])
            # Orphaned RPK must be pruned
            _, root, _ = parse_romfs(out_bin.read_bytes(), verify_checksums=True)
            self.assertIsNone(root.get_file("com.orphan.dup.rpk"))

            with self.assertRaisesRegex(ValueError, "exceeds stock ceiling"):
                patch_quickapp_calculator_rpk(o65m_dir, grass_dir, base / "too_small.bin", max_size=1024)

    def test_cli_opt_in_flags(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            o65m_dir, grass_dir = _make_synthetic_fixtures(base)
            out_dir = base / "cli_out"
            rc = port_main(
                [
                    "--grasslte",
                    str(grass_dir),
                    "--o65m",
                    str(o65m_dir),
                    "--out-dir",
                    str(out_dir),
                    "--include-extra-sounds",
                    "--include-os40anim",
                    "--include-calculator-rpk",
                ]
            )
            self.assertEqual(rc, 0)
            self.assertTrue((out_dir / "patched_bins" / "vela_misc.bin").is_file())
            self.assertTrue((out_dir / "patched_bins" / "vela_app.bin").is_file())
            self.assertTrue((out_dir / "patched_bins" / "vela_quickapp.bin").is_file())

            # Verify extra sounds actually landed in patched vela_misc.bin
            _, misc_root, _ = parse_romfs(
                (out_dir / "patched_bins" / "vela_misc.bin").read_bytes(), verify_checksums=True
            )
            media = misc_root.get_dir("media")
            for fname in OPTIONAL_NEW_OS4_SOUNDS:
                self.assertIsNotNone(media.get_file(fname))

            # Missing --o65m must fail with argparse exit code 2
            with self.assertRaises(SystemExit) as ctx:
                port_main(["--grasslte", str(grass_dir), "--include-os40anim"])
            self.assertEqual(ctx.exception.code, 2)


@unittest.skipUnless(
    REAL_O65M_DIR.is_dir() and REAL_GRASSLTE_DIR.is_dir(),
    "Real o65m/grasslte firmware bins not present",
)
class TestPortHyperOS4AssetsRealBins(unittest.TestCase):
    def test_real_calculator_rpk_fits_quickapp(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            out_bin = Path(td) / "vela_quickapp.bin"
            patch_quickapp_calculator_rpk(REAL_O65M_DIR, REAL_GRASSLTE_DIR, out_bin)
            size = out_bin.stat().st_size
            self.assertLessEqual(size, STOCK_QUICKAPP_MAX_SIZE)
            info = verify_quickapp_romfs(out_bin.read_bytes())
            self.assertIn("com.example.calculator.vela", info["packages"])

    def test_real_os40anim_exceeds_stock_app_ceiling(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            export_dir = Path(td) / "os40anim"
            with self.assertRaisesRegex(ValueError, "exceeds ceiling"):
                patch_app_os40anim(
                    REAL_O65M_DIR,
                    REAL_GRASSLTE_DIR,
                    Path(td) / "vela_app.bin",
                    max_size=O65M_STOCK_APP_MAX_SIZE,
                    export_dir=export_dir,
                )
            exported = list(export_dir.glob("*.bin"))
            self.assertEqual(len(exported), 240)
            self.assertEqual(sum(p.stat().st_size for p in exported), 22_272_733)

    def test_real_extra_sounds_exceed_stock_misc_ceiling(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            with self.assertRaisesRegex(ValueError, "exceeds stock ceiling"):
                patch_misc_sounds(
                    REAL_O65M_DIR,
                    REAL_GRASSLTE_DIR,
                    Path(td) / "vela_misc.bin",
                    include_new_sounds=True,
                )


if __name__ == "__main__":
    unittest.main()
