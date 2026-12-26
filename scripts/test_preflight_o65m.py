#!/usr/bin/env python3
"""Unit tests for scripts/preflight_o65m.py."""

from __future__ import annotations

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import preflight_o65m  # noqa: E402


REPO_ROOT = Path(__file__).resolve().parent.parent
PREFLIGHT_SCRIPT = Path(__file__).resolve().parent / "preflight_o65m.py"


class TestManifestValidation(unittest.TestCase):
    def test_valid_manifest_passes(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            mod_dir = Path(tmp) / "demo-o65m"
            (mod_dir / "src").mkdir(parents=True)
            (mod_dir / "resources").mkdir(parents=True)
            (mod_dir / "src" / "demo.c").write_text("int main(void) { return 0; }\n", encoding="utf-8")
            (mod_dir / "resources" / "icon.bin").write_bytes(b"\x00\x01")
            manifest = mod_dir / "Canopus.toml"
            manifest.write_text(
                """schema = 1

[module]
id = "demo"
version = "1.0.0"
kind = "target"
language = "c"
canopus_abi = "2"
description = "Demo module"

[build]
sources = ["src/demo.c"]

[resources]
files = ["resources/icon.bin"]

[targets]
include = ["redmi-watch-5-esim-3.110.078"]
""",
                encoding="utf-8",
            )
            self.assertEqual(preflight_o65m.validate_manifest(manifest), [])

    def test_broken_toml_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            manifest = Path(tmp) / "Canopus.toml"
            manifest.write_text("[module\nid = \"bad\"\n", encoding="utf-8")
            errors = preflight_o65m.validate_manifest(manifest)
            self.assertTrue(any("invalid TOML" in e for e in errors))

    def test_missing_required_fields_and_empty_version_fail(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            mod_dir = Path(tmp) / "broken"
            mod_dir.mkdir()
            (mod_dir / "a.c").write_text("", encoding="utf-8")
            manifest = mod_dir / "Canopus.toml"
            manifest.write_text(
                """schema = 1

[module]
id = "broken"
version = ""
kind = "target"
language = "c"
canopus_abi = "2"

[build]
sources = ["a.c"]

[targets]
include = ["redmi-watch-5-esim-3.110.078"]
""",
                encoding="utf-8",
            )
            errors = preflight_o65m.validate_manifest(manifest)
            self.assertTrue(any("version" in e for e in errors))
            self.assertTrue(any("description" in e for e in errors))

    def test_missing_resource_file_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            mod_dir = Path(tmp) / "missing_res"
            mod_dir.mkdir()
            (mod_dir / "a.c").write_text("", encoding="utf-8")
            manifest = mod_dir / "Canopus.toml"
            manifest.write_text(
                """schema = 1

[module]
id = "missing_res"
version = "1.0.0"
kind = "target"
language = "c"
canopus_abi = "2"
description = "Missing resource"

[build]
sources = ["a.c"]

[resources]
files = ["resources/does_not_exist.bin"]

[targets]
include = ["redmi-watch-5-esim-3.110.078"]
""",
                encoding="utf-8",
            )
            errors = preflight_o65m.validate_manifest(manifest)
            self.assertTrue(any("does_not_exist.bin" in e for e in errors))


class TestWorkflowValidation(unittest.TestCase):
    def test_passing_node24_workflow(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            wf = Path(tmp) / "ci.yml"
            wf.write_text(
                """name: CI
on: [push]
jobs:
  test:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v5
      - uses: actions/setup-python@v6
      - uses: actions/setup-node@v6
      - uses: actions/upload-artifact@v6
      - uses: actions/cache@v5
""",
                encoding="utf-8",
            )
            self.assertEqual(preflight_o65m.validate_workflow(wf), [])

    def test_deprecated_node20_actions_fail(self) -> None:
        deprecated_cases = [
            "actions/checkout@v4",
            "actions/setup-python@v5",
            "actions/setup-node@v4",
            "actions/upload-artifact@v4",
            "actions/cache@v4",
        ]
        with tempfile.TemporaryDirectory() as tmp:
            for action in deprecated_cases:
                with self.subTest(action=action):
                    wf = Path(tmp) / "bad.yml"
                    wf.write_text(
                        f"""name: Bad CI
on: [push]
jobs:
  test:
    runs-on: ubuntu-latest
    steps:
      - uses: {action}
""",
                        encoding="utf-8",
                    )
                    errors = preflight_o65m.validate_workflow(wf)
                    self.assertTrue(any(action in e for e in errors))

    def test_invalid_yaml_tabs_fail(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            wf = Path(tmp) / "tabs.yml"
            wf.write_text("name: Bad\njobs:\n\ttest:\n\t\truns-on: ubuntu-latest\n", encoding="utf-8")
            errors = preflight_o65m.validate_workflow(wf)
            self.assertTrue(any("invalid YAML" in e for e in errors))


class TestPreflightCLI(unittest.TestCase):
    def test_cli_json_skip_py_skip_c(self) -> None:
        proc = subprocess.run(
            [
                sys.executable,
                str(PREFLIGHT_SCRIPT),
                "--repo-root",
                str(REPO_ROOT),
                "--json",
                "--skip-py",
                "--skip-c",
            ],
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(proc.returncode, 0, msg=proc.stdout + proc.stderr)
        payload = json.loads(proc.stdout)
        self.assertTrue(payload["ok"])
        names = [c["name"] for c in payload["checks"]]
        self.assertEqual(names, ["manifests", "workflows"])


if __name__ == "__main__":
    unittest.main()
