#!/usr/bin/env python3
"""Unit tests for scripts/pack_mass_module.py."""

from __future__ import annotations

import hashlib
import io
import json
from pathlib import Path
import tarfile
import tempfile
import unittest

import sys

SCRIPTS_DIR = Path(__file__).resolve().parent
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import pack_mass_module as pmm  # noqa: E402


def _add_tar_bytes(tf: tarfile.TarFile, name: str, data: bytes) -> None:
    info = tarfile.TarInfo(name=name)
    info.size = len(data)
    info.mode = 0o644
    tf.addfile(info, io.BytesIO(data))


def _make_canopus_pkg(path: Path, mod_id: str, ver: str, *, target: str = pmm.DEFAULT_TARGET_ID) -> None:
    with tarfile.open(path, "w", format=tarfile.USTAR_FORMAT) as tf:
        _add_tar_bytes(tf, "Canopus.toml", f'[module]\nid = "{mod_id}"\nversion = "{ver}"\n'.encode())
        _add_tar_bytes(tf, f"artifacts/{target}/module.elf", b"\x7fELF" + b"\x01" * 124)
        _add_tar_bytes(tf, f"receipts/{target}.cmi", b"CMI2" + b"\x02" * 60)
        _add_tar_bytes(tf, "resources/common/icon.bin", b"\x19" + b"\x10" * 31)
        _add_tar_bytes(tf, f"resources/{target}/bg.bin", b"\x19" + b"\x0a" * 47)


class TestPackMassModule(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def test_pack_verify_unpack_from_canopus(self) -> None:
        pkg = self.tmp / "demo_app-1.2.3.canopus"
        _make_canopus_pkg(pkg, "demo_app", "1.2.3")
        out = self.tmp / "demo_app-1.2.3.mass.tar"

        manifest = pmm.pack_mass_module(out, canopus_pkg=pkg)
        self.assertEqual(manifest["module_id"], "demo_app")
        self.assertEqual(manifest["version"], "1.2.3")
        self.assertEqual(manifest["dest_dir"], "/data/canopus/m.demo_app")
        self.assertEqual(manifest["file_count"], 4)

        dry = pmm.verify_and_unpack_mass(out, unpack_dir=self.tmp / "dst", dry_run=True)
        self.assertTrue(dry["verified"])
        self.assertTrue(dry["dry_run"])
        self.assertFalse((self.tmp / "dst").exists())

        unpacked = pmm.verify_and_unpack_mass(out, unpack_dir=self.tmp / "dst", dry_run=False)
        self.assertTrue(unpacked["verified"])
        m_dir = self.tmp / "dst" / "m.demo_app"
        self.assertTrue((m_dir / "module.elf").is_file())
        self.assertTrue((m_dir / f"{pmm.DEFAULT_TARGET_ID}.cmi").is_file())
        self.assertTrue((m_dir / "icon.bin").is_file())
        self.assertTrue((m_dir / "bg.bin").is_file())
        store_files = (m_dir / ".store_files").read_text(encoding="utf-8").splitlines()
        self.assertEqual(store_files, ["bg.bin", "icon.bin"])

    def test_pack_from_module_dir_and_extra_resource(self) -> None:
        mod_dir = self.tmp / "my_mod"
        mod_dir.mkdir()
        (mod_dir / "module.elf").write_bytes(b"\x7fELF" + b"\xaa" * 64)
        extra = self.tmp / "splash.bin"
        extra.write_bytes(b"\x19" + b"\xbb" * 32)
        out = self.tmp / "my_mod.mass.tar"

        manifest = pmm.pack_mass_module(
            out,
            module_dir=mod_dir,
            extra_resources=[extra],
            module_id="my_mod",
            version="2.0.0",
        )
        self.assertEqual(manifest["file_count"], 2)
        vf = pmm.verify_and_unpack_mass(out, dry_run=True)
        self.assertEqual(vf["module_id"], "my_mod")

    def test_rejects_path_traversal_in_canopus(self) -> None:
        bad = self.tmp / "evil-1.0.0.canopus"
        with tarfile.open(bad, "w", format=tarfile.USTAR_FORMAT) as tf:
            _add_tar_bytes(tf, "resources/common/../../etc/passwd", b"nope")
        with self.assertRaises(pmm.MassPackError):
            pmm.pack_mass_module(self.tmp / "evil.mass.tar", canopus_pkg=bad)

    def test_rejects_absolute_path_in_canopus(self) -> None:
        bad = self.tmp / "abs-1.0.0.canopus"
        with tarfile.open(bad, "w", format=tarfile.USTAR_FORMAT) as tf:
            _add_tar_bytes(tf, "/etc/passwd", b"nope")
        with self.assertRaises(pmm.MassPackError):
            pmm.pack_mass_module(self.tmp / "abs.mass.tar", canopus_pkg=bad)

    def test_rejects_gc_temp_suffix(self) -> None:
        mod_dir = self.tmp / "gcmod"
        mod_dir.mkdir()
        (mod_dir / "asset.bin.part").write_bytes(b"1234")
        with self.assertRaises(pmm.MassPackError):
            pmm.pack_mass_module(self.tmp / "gcmod.mass.tar", module_dir=mod_dir, module_id="gcmod")

        pkg = self.tmp / "ok-1.0.0.canopus"
        _make_canopus_pkg(pkg, "ok", "1.0.0")
        with self.assertRaises(pmm.MassPackError):
            pmm.pack_mass_module(self.tmp / "ok.mass.tmp", canopus_pkg=pkg)

    def test_rejects_size_limit_exceeded(self) -> None:
        pkg = self.tmp / "big-1.0.0.canopus"
        _make_canopus_pkg(pkg, "big", "1.0.0")
        with self.assertRaises(pmm.MassPackError):
            pmm.pack_mass_module(
                self.tmp / "big.mass.tar",
                canopus_pkg=pkg,
                max_file_bytes=64,
            )
        with self.assertRaises(pmm.MassPackError):
            pmm.pack_mass_module(
                self.tmp / "big.mass.tar",
                canopus_pkg=pkg,
                max_total_bytes=100,
            )

    def test_rejects_corrupted_sha256_on_verify(self) -> None:
        pkg = self.tmp / "chk-1.0.0.canopus"
        _make_canopus_pkg(pkg, "chk", "1.0.0")
        good = self.tmp / "chk.mass.tar"
        pmm.pack_mass_module(good, canopus_pkg=pkg)

        tampered = self.tmp / "chk_bad.mass.tar"
        with tarfile.open(good, "r") as src, tarfile.open(tampered, "w", format=tarfile.USTAR_FORMAT) as dst:
            for member in src.getmembers():
                data = src.extractfile(member).read()
                if member.name == "m.chk/icon.bin":
                    data = b"\x00" * len(data)
                _add_tar_bytes(dst, member.name, data)

        with self.assertRaises(pmm.MassPackError):
            pmm.verify_and_unpack_mass(tampered, dry_run=True)

    def test_rejects_bad_module_id_and_version(self) -> None:
        pkg = self.tmp / "valid-1.0.0.canopus"
        _make_canopus_pkg(pkg, "valid", "1.0.0")
        with self.assertRaises(pmm.MassPackError):
            pmm.pack_mass_module(self.tmp / "bad1.mass.tar", canopus_pkg=pkg, module_id="BAD/ID")
        with self.assertRaises(pmm.MassPackError):
            pmm.pack_mass_module(self.tmp / "bad2.mass.tar", canopus_pkg=pkg, version="1.0;rm")

    def test_cli_roundtrip_json(self) -> None:
        pkg = self.tmp / "cli_mod-0.9.1.canopus"
        _make_canopus_pkg(pkg, "cli_mod", "0.9.1")
        out = self.tmp / "cli_mod.mass.tar"
        rc = pmm.main(["pack", "--canopus", str(pkg), "-o", str(out), "--json"])
        self.assertEqual(rc, 0)
        rc = pmm.main(["verify", str(out), "--json"])
        self.assertEqual(rc, 0)
        rc = pmm.main(["unpack", str(out), "-d", str(self.tmp / "cli_out"), "--dry-run", "--json"])
        self.assertEqual(rc, 0)

    def test_deterministic_tar_output(self) -> None:
        pkg = self.tmp / "det-1.0.0.canopus"
        _make_canopus_pkg(pkg, "det", "1.0.0")
        out1 = self.tmp / "det1.mass.tar"
        out2 = self.tmp / "det2.mass.tar"
        pmm.pack_mass_module(out1, canopus_pkg=pkg)
        pmm.pack_mass_module(out2, canopus_pkg=pkg)
        h1 = hashlib.sha256(out1.read_bytes()).hexdigest()
        h2 = hashlib.sha256(out2.read_bytes()).hexdigest()
        self.assertEqual(h1, h2)


if __name__ == "__main__":
    unittest.main()
