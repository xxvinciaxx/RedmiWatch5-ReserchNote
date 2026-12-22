import hashlib
import json
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

from scripts import reuse_hrv_rpk as hrv


class TestHrvRelease(unittest.TestCase):
    def setUp(self):
        td = tempfile.TemporaryDirectory()
        self.addCleanup(td.cleanup)
        self.out = Path(td.name) / "dist"
        self.manifest = {"package": hrv.PACKAGE, "versionName": "2.0.10", "versionCode": 20010}
        self.rpk = Path(td.name) / "com.hrv.o65m.release.2.0.10.rpk"
        with zipfile.ZipFile(self.rpk, "w") as z:
            z.writestr("manifest.json", json.dumps(self.manifest))
        self.asset = {"name": self.rpk.name, "size": self.rpk.stat().st_size,
                      "digest": "sha256:" + hashlib.sha256(self.rpk.read_bytes()).hexdigest()}

        def fetch(args, check):
            dest = Path(args[args.index("-D") + 1]) / self.rpk.name
            dest.write_bytes(self.rpk.read_bytes())

        download = patch("scripts.release_ota.subprocess.run", side_effect=fetch)
        self.addCleanup(download.stop)
        download.start()

    def run_reuse(self, **kwargs):
        return hrv.reuse("v2.0.10", self.asset, {**self.manifest, **kwargs}, self.out)

    def test_previous_tag_synced_app_reused_byte_for_byte(self):
        legacy = dict(self.manifest, versionCode=25, versionName="1.2.0")
        with patch("subprocess.check_output", side_effect=[json.dumps(legacy), b""]):
            self.assertTrue(self.run_reuse())
        self.assertEqual((self.out / self.rpk.name).read_bytes(), self.rpk.read_bytes())

    def test_source_or_config_changes_require_independent_version_bump(self):
        for old, files in [(self.manifest, b"hrv_quickapp/src/app.ux"),
                           (dict(self.manifest, name="previous"), b"")]:
            with patch("subprocess.check_output", side_effect=[json.dumps(old), files]):
                with self.assertRaisesRegex(ValueError, "Bump HRV"):
                    self.run_reuse()
        self.assertFalse(self.run_reuse(versionCode=20011, versionName="2.0.11"))
        self.assertFalse(self.out.exists())
        with self.assertRaisesRegex(ValueError, "Bump HRV"):
            self.run_reuse(versionCode=25, versionName="1.2.0")

    def test_corrupt_asset_is_not_reused(self):
        self.asset["digest"] = "sha256:" + "0" * 64
        with self.assertRaisesRegex(ValueError, "Release asset mismatch"):
            self.run_reuse()
        self.assertFalse(self.out.exists())
