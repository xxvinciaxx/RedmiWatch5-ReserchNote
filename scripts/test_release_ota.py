"""Release tests cover both the code and resource baseline."""
import io
import json
import random
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

from scripts import check_ota_base, generate_release_notes, release_ota as ota
from scripts.stage_pages_ota import stage_ota_for_pages
from scripts.test_build_incremental_ota import _make_fake_ota_zip as write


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
        self.parts = {key: b"A" * 8192 for key in ota.TRACKED}
        self.parts["vela_quickapp.bin"] = random.Random(1).randbytes(16384)
        write(self.stock, {k: b"stock" for k in self.parts})
        self.names = []
        for i, variant in enumerate(ota.VARIANTS):
            name = f"3.110.078_o65m_{variant}.zip"
            parts = dict(self.parts, **{"vela_ap.bin": bytes([65 + i]) * 8192})
            write(self.prev / name, parts)
            parts["vela_quickapp.bin"] = b"!" + parts["vela_quickapp.bin"][1:]
            if i == 0:
                parts["vela_app.bin"] = b"changed" + b"A" * 8185
            write(self.out / name, parts)
            self.names.append(name.replace(".zip", "_code_slim.zip"))
        self.full = self.names[0].replace("_code_slim.zip", ".zip")

    def build(self, **kwargs):
        return ota.build_packages(self.stock, self.out, self.prev, "v2.0.4", **kwargs)

    def stage(self, report):
        return stage_ota_for_pages(self.out, self.root / "pages", "v2.0.5", "owner/repo",
                                   "https://example.com", resource_report=report)

    def test_baselines_and_published_metadata(self):
        report = self.build()
        self.assertEqual([report[n]["resource_mode"] for n in self.names], ["delta", "unchanged"])
        for i, n in enumerate(self.names):
            with zipfile.ZipFile(self.out / n) as z:
                self.assertEqual("vela_app.patch" in z.namelist(), i == 0)
                self.assertIn("vela_quickapp.patch", z.namelist())
                self.assertFalse(set(z.namelist()) & ota.CODE)
                self.assertNotIn(b"dd if=", z.read("ota.sh"))
            self.assertEqual(report[n]["code_mode"], "delta")
        manifest = self.stage(report)
        notes = generate_release_notes.resource_notes(manifest, "v2.0.5")
        for text in ("含资源差分", "仅代码更新", "v2.0.4"):
            self.assertIn(text, notes)
        with self.assertRaisesRegex(ValueError, "tag mismatch"):
            generate_release_notes.resource_notes(manifest, "v2.0.2")
        (self.out / self.names[1]).write_bytes(b"other package")
        with self.assertRaisesRegex(ValueError, "Stale OTA"):
            self.stage(report)

    def test_noop_missing_base_and_oversize_never_ship_partial_updates(self):
        self.build()
        size = (self.out / self.names[0]).stat().st_size
        with patch.object(ota, "CF_PAGES_MAX_FILE_BYTES", size):
            report = self.build()
        self.assertEqual(report[self.names[0]]["status"], "oversize")
        self.assertFalse((self.out / self.names[0]).exists())
        self.assertIn("差分超限", generate_release_notes.resource_notes(self.stage(report), "v2.0.5"))
        (self.prev / self.full).unlink()
        for file in self.prev.glob("*.zip"):
            (self.out / file.name).write_bytes(file.read_bytes())
        manifest = self.stage(self.build())
        self.assertEqual(manifest["packages"], [])
        self.assertEqual([e["status"] for e in manifest["skipped"]], ["no_base", "unchanged"])
        self.assertFalse(list(self.out.glob("*slim*")))
        notes = generate_release_notes.render_release_notes("v2.0.5", prev_tag="v2.0.4",
            changed_files=[], commits=[], ota_manifest=manifest)
        self.assertIn("基线未核实", notes)
        self.assertIn("无需刷机", notes)
        self.assertNotIn(self.names[1], notes)

    def test_unchanged_release_does_not_offer_nonexistent_packages(self):
        for previous in self.prev.glob("*.zip"):
            (self.out / previous.name).write_bytes(previous.read_bytes())
        manifest = self.stage(self.build())
        notes = generate_release_notes.render_release_notes(
            "v2.0.5", prev_tag="v2.0.4", changed_files=["scripts/release_ota.py"],
            commits=[], ota_manifest=manifest)
        self.assertIn("无固件改动", notes)
        self.assertNotIn("_code_slim.zip", notes)
        self.assertEqual(manifest["hosted_count"], 0)

    def test_incomplete_or_unmanaged_partitions_fail_closed(self):
        write(self.prev / self.full, {"vela_app.bin": b"A"})
        with self.assertRaisesRegex(ValueError, "missing partition"):
            self.build()
        write(self.prev / self.full, dict(self.parts, **{"vela_sbl.bin": b"A"}))
        write(self.out / self.full, dict(self.parts, **{"vela_sbl.bin": b"B"}))
        with self.assertRaisesRegex(ValueError, "Unmanaged"):
            self.build()

    def test_code_revert_to_stock_and_smaller_raw_quickapp(self):
        write(self.out / self.full, {**self.parts, "vela_ap.bin": b"stock",
              "vela_sensor.bin": b"new sensor", "vela_quickapp.bin": bytes(16384)})
        result = self.build()[self.names[0]]
        self.assertEqual(result["partitions"], dict.fromkeys(ota.CODE, "slim"))
        with zipfile.ZipFile(self.out / self.names[0]) as z:
            self.assertEqual(z.read("vela_ap.bin"), b"stock")
            self.assertNotIn("vela_app.patch", z.namelist())

    def test_resource_only_and_partial_writes_order(self):
        write(self.out / self.full, dict(self.parts, **{"vela_font.bin": b"new font"}))
        self.assertEqual(self.build()[self.names[0]]["code_mode"], "unchanged")
        write(self.out / self.full, {**self.parts, "vela_ap.bin": b"new AP",
              "vela_quickapp.bin": self.parts["vela_quickapp.bin"] + b"!", "vela_app.bin": b"res"})
        self.build()
        with zipfile.ZipFile(self.out / self.names[0]) as z:
            script = z.read("ota.sh")
            self.assertLess(script.rindex(b"time \"ddelta_apply"), script.index(b"dd if="))

    def test_intersection_and_preflight_reject_wrong_or_modified_source(self):
        def probe(tag, name):
            with zipfile.ZipFile(self.prev / name) as z:
                fp = {i.filename: (i.file_size, i.CRC) for i in z.infolist()}
            if tag == "v2.0.1":
                return None
            if tag == "v2.0.2":
                fp["vela_app.bin" if "private" in name else "vela_ap.bin"] = (1, 42)
            return fp
        report = self.build(prior_tags=["v2.0.3", "v2.0.2", "v2.0.1", "v2.0.0"], fingerprint_fn=probe)
        manifest = self.stage(report)
        for n in self.names:
            self.assertEqual(report[n]["compatible_from_tags"], ["v2.0.3", "v2.0.4"])
            longer = "code" if "private" in n else "resource"
            self.assertEqual(report[n][longer + "_compatible_from_tags"][0], "v2.0.2")
        slim = self.out / self.names[0]
        source = self.prev / self.full
        check_ota_base.verify(manifest, slim, source, "v2.0.3", "os4")
        with self.assertRaisesRegex(ValueError, "not verified"):
            check_ota_base.verify(manifest, slim, source, "v2.0.2", "os4")
        with self.assertRaisesRegex(ValueError, "vela_ap.bin"):
            check_ota_base.verify(manifest, slim, self.prev / self.names[1].replace("_code_slim", ""),
                                  "v2.0.4", "os4")
        for name, data in self.parts.items():
            (self.root / name).write_bytes(data + b"trailing flash bytes")
        check_ota_base.verify(manifest, slim, self.root, "v2.0.4", "os4")
        (self.root / "vela_font.bin").write_bytes(b"damaged")
        with self.assertRaisesRegex(ValueError, "vela_font.bin"):
            check_ota_base.verify(manifest, slim, self.root, "v2.0.4", "os4")
        report[self.names[0]]["compatible_from_tags"].insert(0, "v2.0.2")
        with self.assertRaisesRegex(ValueError, "Inconsistent"):
            self.stage(report)

    def test_explicit_range_and_invalid_responses(self):
        path = self.prev / self.full
        raw = path.read_bytes()
        url = "https://example.org/full.zip"
        asset = {"size": len(raw), "name": path.name, "url": url}
        with patch.object(ota, "github_assets", return_value=[asset]):
            with patch.object(ota.urllib.request, "urlopen") as get:
                for status, size, body, expected in [
                    (206, len(raw), raw, True), (200, len(raw), raw, False),
                    (206, len(raw)+1, raw, False), (206, len(raw), raw[:-2], False)
                ]:
                    resp = io.BytesIO(body)
                    resp.status = status
                    resp.headers = {"Content-Range": f"bytes 0-{len(raw)-1}/{size}"}
                    get.return_value = resp
                    self.assertEqual(bool(ota.remote_fingerprint("v2.0.3", path.name)), expected)
                    self.assertEqual(get.call_args.args[0].get_header("Range"), f"bytes=0-{len(raw)-1}")

    def test_published_and_reachable_only(self):
        published = [{"tagName": tag} for tag in ["stock-3.110.078", "v3.0.0", "v2.0.1", "v1.9.9"]]
        with patch("subprocess.check_output", side_effect=["v2.0.1\nv2.0.0\nv1.9.9\n", json.dumps(published)]):
            self.assertEqual(ota.previous_release("v2.0.1"), "v1.9.9")

    def _make_romfs(self, *, fw_tag=None, fw_variant=None, extra=b""):
        root = ota.parse_romfs(
            ota.build_romfs(
                "quickapp",
                __import__("scripts.patch_quickapp_romfs", fromlist=["RomfsDir", "RomfsFile"]).RomfsDir(
                    name="",
                    entries=[],
                ),
            ),
            verify_checksums=True,
        )[1]
        from scripts.patch_quickapp_romfs import RomfsFile
        root.entries.append(RomfsFile(name="rpk_info.json", data=b'{\n    "appList": []\n}\n', executable=True))
        if extra:
            root.entries.append(RomfsFile(name="marker.bin", data=extra, executable=False))
        if fw_tag:
            root.set_file(".fw_version", ota.format_fw_version(fw_tag, fw_variant), executable=False)
        return ota.build_romfs("quickapp", root)

    def test_fw_version_stamping_preserves_unchanged_and_tracks_changes(self):
        # 1) Unchanged firmware keeps prev_fw_tag and emits no slim OTA
        for variant in ota.VARIANTS:
            name = f"3.110.078_o65m_{variant}.zip"
            qa = self._make_romfs(fw_tag="v2.0.4", fw_variant=variant)
            parts = dict(self.parts)
            parts["vela_quickapp.bin"] = qa
            write(self.prev / name, parts)
            # Simulate fresh build without .fw_version yet
            write(self.out / name, dict(parts, **{"vela_quickapp.bin": self._make_romfs()}))
        report = ota.build_packages(self.stock, self.out, self.prev, "v2.0.4", current_fw_tag="v2.0.5")
        for i, variant in enumerate(ota.VARIANTS):
            self.assertEqual(report[self.names[i]]["status"], "unchanged")
            self.assertEqual(report[self.names[i]]["fw_tag"], "v2.0.4")
            self.assertEqual(ota.read_fw_version_tag(self.out / f"3.110.078_o65m_{variant}.zip"), "v2.0.4")
            self.assertFalse((self.out / self.names[i]).exists())

        # 2) Single-variant change stamps only changed variant (os4_private)
        priv_name = "3.110.078_o65m_os4_private.zip"
        priv_parts = dict(self.parts, **{"vela_quickapp.bin": self._make_romfs(), "vela_ap.bin": b"P" * 8192})
        write(self.out / priv_name, priv_parts)
        report = ota.build_packages(self.stock, self.out, self.prev, "v2.0.4", current_fw_tag="v2.0.5")
        self.assertEqual(report[self.names[0]]["status"], "unchanged")
        self.assertEqual(report[self.names[0]]["fw_tag"], "v2.0.4")
        self.assertEqual(report[self.names[1]]["status"], "ready")
        self.assertEqual(report[self.names[1]]["fw_tag"], "v2.0.5")
        self.assertEqual(ota.read_fw_version_tag(self.out / "3.110.078_o65m_os4.zip"), "v2.0.4")
        self.assertEqual(ota.read_fw_version_tag(self.out / priv_name), "v2.0.5")

        # 3) Resource-only change stamps current_fw_tag and emits slim OTA with vela_quickapp.patch
        os4_name = "3.110.078_o65m_os4.zip"
        os4_parts = dict(self.parts, **{"vela_quickapp.bin": self._make_romfs(), "vela_app.bin": b"R" * 8192})
        write(self.out / os4_name, os4_parts)
        report = ota.build_packages(self.stock, self.out, self.prev, "v2.0.4", current_fw_tag="v2.0.5")
        self.assertEqual(report[self.names[0]]["status"], "ready")
        self.assertEqual(report[self.names[0]]["fw_tag"], "v2.0.5")
        self.assertEqual(report[self.names[0]]["resource_mode"], "delta")
        self.assertEqual(ota.read_fw_version_tag(self.out / os4_name), "v2.0.5")
        with zipfile.ZipFile(self.out / self.names[0]) as z:
            self.assertIn("vela_app.patch", z.namelist())
            self.assertIn("vela_quickapp.patch", z.namelist())

        # 4) Legacy base without .fw_version gets stamped with current_fw_tag and emits slim OTA
        write(self.prev / os4_name, dict(self.parts, **{"vela_quickapp.bin": self._make_romfs()}))
        write(self.out / os4_name, dict(self.parts, **{"vela_quickapp.bin": self._make_romfs()}))
        report = ota.build_packages(self.stock, self.out, self.prev, "v2.0.4", current_fw_tag="v2.0.5")
        self.assertEqual(report[self.names[0]]["status"], "ready")
        self.assertEqual(report[self.names[0]]["fw_tag"], "v2.0.5")
        self.assertEqual(ota.read_fw_version_tag(self.out / os4_name), "v2.0.5")
