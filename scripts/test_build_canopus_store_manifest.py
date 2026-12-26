#!/usr/bin/env python3
"""Unit tests for Canopus Store manifest generation, module resource integrity, and CI Node 24 pins."""

from __future__ import annotations

import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from scripts import build_canopus_store_manifest as store_manifest


REPO_ROOT = Path(__file__).resolve().parent.parent

DEPRECATED_NODE20_ACTIONS = (
    "actions/checkout@v4",
    "actions/setup-python@v5",
    "actions/setup-node@v4",
    "actions/cache@v4",
    "actions/upload-artifact@v4",
    "actions/download-artifact@v4",
    "cloudflare/wrangler-action@v3",
    "docker/setup-qemu-action@v3",
    "docker/setup-buildx-action@v3",
    "docker/login-action@v3",
    "docker/metadata-action@v5",
    "docker/build-push-action@v6",
)


class TestCanopusStoreManifest(unittest.TestCase):
    def test_all_canopus_modules_have_valid_toml_and_resources_on_disk(self) -> None:
        modules_root = REPO_ROOT / "canopus" / "modules"
        toml_files = sorted(modules_root.glob("*/Canopus.toml"))
        self.assertGreaterEqual(len(toml_files), 10)

        seen_ids: set[str] = set()
        for toml_path in toml_files:
            data = store_manifest.load_canopus_toml(toml_path)
            mod = data.get("module", {})
            mod_id = str(mod.get("id", "")).strip()
            version = str(mod.get("version", "")).strip()
            self.assertTrue(mod_id, f"missing module.id in {toml_path}")
            self.assertTrue(version, f"missing module.version in {toml_path}")
            self.assertNotIn(mod_id, seen_ids, f"duplicate module id {mod_id}")
            seen_ids.add(mod_id)

            res = data.get("resources", {})
            for rel_file in res.get("files", []):
                target = toml_path.parent / rel_file
                self.assertTrue(
                    target.is_file(),
                    f"Declared resource {rel_file} missing on disk for {mod_id} ({target})",
                )

        for required in ("o65m_core", "sleep_h4", "pressure_h4", "breath_h4"):
            self.assertIn(required, seen_ids)

    def test_never_pairs_a_stale_module_with_the_new_version_code(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            (root / "o65m_core-1.2.0.canopus").write_bytes(b"old")
            self.assertIsNone(store_manifest.find_module_binary(root, "o65m_core", "1.3.1"))

    def test_build_manifest_and_write_pages_bundle(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            modules_dir = root / "modules_in"
            pages_dir = root / "pages_out"
            modules_dir.mkdir()

            expected_files: dict[str, bytes] = {}
            for toml_path in sorted((REPO_ROOT / "canopus" / "modules").glob("*/Canopus.toml")):
                mod = store_manifest.load_canopus_toml(toml_path).get("module", {})
                mod_id = str(mod.get("id", "")).strip()
                ver = str(mod.get("version", "")).strip()
                if not mod_id or not ver:
                    continue
                fname = f"{mod_id}-{ver}.canopus"
                payload = f"MOCK-CANOPUS-{mod_id}-{ver}".encode("utf-8")
                (modules_dir / fname).write_bytes(payload)
                if mod_id not in store_manifest.DEPRECATED_MODULE_IDS:
                    expected_files[mod_id] = payload

            manifest, items = store_manifest.build_manifest(
                REPO_ROOT,
                modules_dir,
                "v1.4.8",
                "xxvinciaxx/RedmiWatch5-ReserchNote",
                "https://canopus-store-o65m.pages.dev",
            )

            ids = [m["id"] for m in manifest["modules"]]
            for retired in ("hrv_engine", "frosted_glass", "motion_vg", "notify_bridge", "vglite_demo"):
                self.assertNotIn(retired, ids)
            self.assertIn("o65m_core", ids)
            self.assertEqual(set(ids), set(expected_files.keys()))

            by_id = {m["id"]: m for m in manifest["modules"]}
            for mod_id, payload in expected_files.items():
                entry = by_id[mod_id]
                self.assertEqual(entry["size"], len(payload))
                self.assertEqual(entry["sha256"], hashlib.sha256(payload).hexdigest())
                self.assertTrue(entry["pages_url"].startswith("https://canopus-store-o65m.pages.dev/modules/"))
                self.assertTrue(entry["github_url"].startswith("https://github.com/xxvinciaxx/RedmiWatch5-ReserchNote/releases/download/v1.4.8/"))

            for preview_id in ("sleep_h4", "pressure_h4", "breath_h4"):
                self.assertIn("前端测试", by_id[preview_id]["title"])
                self.assertIn("前端测试", by_id[preview_id]["description"])

            store_manifest.write_pages_bundle(pages_dir, manifest, items)
            self.assertTrue((pages_dir / "manifest.json").is_file())
            self.assertTrue((pages_dir / "_headers").is_file())
            parsed = json.loads((pages_dir / "manifest.json").read_text(encoding="utf-8"))
            self.assertEqual(len(parsed["modules"]), len(expected_files))
            for entry in parsed["modules"]:
                self.assertTrue((pages_dir / "modules" / entry["filename"]).is_file())

    def test_workflows_have_no_deprecated_node20_actions(self) -> None:
        wf_dir = REPO_ROOT / ".github" / "workflows"
        ymls = sorted(wf_dir.glob("*.yml"))
        self.assertGreaterEqual(len(ymls), 2)
        for wf in ymls:
            content = wf.read_text(encoding="utf-8")
            for deprecated in DEPRECATED_NODE20_ACTIONS:
                self.assertNotIn(
                    deprecated,
                    content,
                    f"Deprecated Node 20 action {deprecated} still present in {wf.name}",
                )


if __name__ == "__main__":
    unittest.main()
