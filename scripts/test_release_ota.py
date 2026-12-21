"""End-to-end release tests with deliberately distinct resource partitions."""

import json
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

from scripts import generate_release_notes, release_ota
from scripts.stage_pages_ota import stage_ota_for_pages
from scripts.test_build_incremental_ota import _make_fake_ota_zip


class TestReleaseOta(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.stock = self.root / "stock.zip"
        self.out = self.root / "out"
        self.prev = self.root / "previous"
        self.out.mkdir()
        self.prev.mkdir()
        _make_fake_ota_zip(self.stock, {"vela_ap.bin": b"stock"})
        self.names = []
        for i, variant in enumerate(release_ota.VARIANTS):
            name = f"3.110.078_o65m_{variant}.zip"
            parts = {key: bytes([65 + i]) * 8192 for key in release_ota.RESOURCES}
            _make_fake_ota_zip(self.prev / name, parts)
            if variant == "os4":
                parts["vela_app.bin"] = b"changed" + b"A" * 8185
            _make_fake_ota_zip(self.out / name, {**parts, "vela_ap.bin": b"target"})
            self.names.append(name.replace(".zip", "_code_slim.zip"))

    def stage(self, report):
        return stage_ota_for_pages(self.out, self.root / "pages", "v2.0.1", "owner/repo",
                                   "https://example.com", resource_report=report)

    def test_baselines_and_published_metadata(self):
        report = release_ota.build_packages(self.stock, self.out, self.prev, "v2.0.0")
        self.assertEqual(set(report), set(self.names))
        self.assertEqual([report[n]["resource_mode"] for n in self.names], ["delta", "unchanged"])
        for i, name in enumerate(self.names):
            with zipfile.ZipFile(self.out / name) as z:
                self.assertEqual("vela_app.patch" in z.namelist(), i == 0)
        manifest = self.stage(report)
        notes = generate_release_notes.resource_notes(manifest, "v2.0.1")
        for text in ("含资源差分", "沿用同档 v2.0.0"):
            self.assertIn(text, notes)
        # Missing previous baseline yields unverified mode
        (self.prev / "3.110.078_o65m_os4_private.zip").unlink()
        report_unv = release_ota.build_packages(self.stock, self.out, self.prev, "v2.0.0")
        self.assertEqual(report_unv[self.names[1]]["resource_mode"], "unverified")
        self.assertIsNone(report_unv[self.names[1]]["resource_base_tag"])
        self.assertIn("基线未核实", generate_release_notes.resource_notes(self.stage(report_unv), "v2.0.1"))
        with self.assertRaisesRegex(ValueError, "tag mismatch"):
            generate_release_notes.resource_notes(manifest, "v2.0.2")
        (self.out / self.names[1]).write_bytes(b"other package")
        with self.assertRaisesRegex(ValueError, "Stale OTA"):
            self.stage(report)

    def test_oversize_fallback_is_visible(self):
        report = release_ota.build_packages(self.stock, self.out, self.prev, "v2.0.0")
        size = (self.out / self.names[0]).stat().st_size
        with patch.object(release_ota, "CF_PAGES_MAX_FILE_BYTES", size):
            report = release_ota.build_packages(self.stock, self.out, self.prev, "v2.0.0")
        self.assertEqual(report[self.names[0]]["resource_mode"], "omitted")
        self.assertIn("差分超限", generate_release_notes.resource_notes(self.stage(report), "v2.0.1"))

    def test_incomplete_previous_zip_cannot_claim_unchanged(self):
        _make_fake_ota_zip(self.prev / "3.110.078_o65m_os4.zip", {"vela_app.bin": b"A"})
        with self.assertRaisesRegex(RuntimeError, "missing from base or target"):
            release_ota.build_packages(self.stock, self.out, self.prev, "v2.0.0")

    def test_published_and_reachable_only(self):
        published = [{"tagName": tag} for tag in ["stock-3.110.078", "v3.0.0", "v2.0.1", "v1.9.9"]]
        with patch("subprocess.check_output", side_effect=["v2.0.1\nv2.0.0\nv1.9.9\n", json.dumps(published)]):
            self.assertEqual(release_ota.previous_release("v2.0.1"), "v1.9.9")

    def test_multi_version_v2_compatible_range_and_stops_at_mismatch(self):
        base_zip = self.prev / "3.110.078_o65m_os4.zip"
        base_fp = release_ota.zip_resource_fingerprint(base_zip)
        self.assertIsNotNone(base_fp)
        # Also verify pure-Python Central Directory parser matches ZipFile metadata
        raw_zip = base_zip.read_bytes()
        eocd = raw_zip.rfind(b"PK\x05\x06")
        import struct
        cd_size, cd_off = struct.unpack_from("<II", raw_zip, eocd + 12)
        self.assertEqual(
            release_ota.parse_zip_cd_resource_fingerprint(raw_zip[cd_off : cd_off + cd_size]),
            base_fp,
        )

        # Simulate v2.0.4 (base), v2.0.3 & v2.0.2 & v2.0.1 identical to v2.0.4, v2.0.0 different, v1.6.3 ignored
        diff_fp = {**base_fp, "vela_app.bin": (base_fp["vela_app.bin"][0], base_fp["vela_app.bin"][1] ^ 1)}
        fp_map = {
            ("v2.0.3", "3.110.078_o65m_os4.zip"): base_fp,
            ("v2.0.2", "3.110.078_o65m_os4.zip"): base_fp,
            ("v2.0.1", "3.110.078_o65m_os4.zip"): base_fp,
            ("v2.0.0", "3.110.078_o65m_os4.zip"): diff_fp,
            ("v1.6.3", "3.110.078_o65m_os4.zip"): base_fp,
        }
        priv_fp = release_ota.zip_resource_fingerprint(self.prev / "3.110.078_o65m_os4_private.zip")
        for t in ("v2.0.3", "v2.0.2", "v2.0.1", "v2.0.0", "v1.6.3"):
            fp_map[(t, "3.110.078_o65m_os4_private.zip")] = priv_fp

        report = release_ota.build_packages(
            self.stock,
            self.out,
            self.prev,
            "v2.0.4",
            prior_tags=["v2.0.3", "v2.0.2", "v2.0.1", "v2.0.0", "v1.6.3"],
            fingerprint_fn=lambda tag, asset: fp_map.get((tag, asset)),
        )
        self.assertEqual(
            report["3.110.078_o65m_os4_code_slim.zip"]["compatible_from_tags"],
            ["v2.0.1", "v2.0.2", "v2.0.3", "v2.0.4"],
        )
        # Private matches all the way back to v2.0.0, and stops before v1.6.3 (< v2.0.0)
        self.assertEqual(
            report["3.110.078_o65m_os4_private_code_slim.zip"]["compatible_from_tags"],
            ["v2.0.0", "v2.0.1", "v2.0.2", "v2.0.3", "v2.0.4"],
        )
        manifest = stage_ota_for_pages(
            self.out, self.root / "pages_multi", "v2.0.5", "owner/repo",
            "https://example.com", resource_report=report,
        )
        notes = generate_release_notes.resource_notes(manifest, "v2.0.5")
        self.assertIn("v2.0.1 ~ v2.0.4", notes)
        self.assertIn("v2.0.0 ~ v2.0.4", notes)
