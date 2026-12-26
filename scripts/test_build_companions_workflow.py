#!/usr/bin/env python3
"""Verify .github/workflows/build-companions.yml structure, Node 24 pins, and test coverage."""

from __future__ import annotations

from pathlib import Path
import unittest

try:
    import yaml
except ImportError:
    yaml = None

from scripts.test_build_canopus_store_manifest import DEPRECATED_NODE20_ACTIONS

REPO_ROOT = Path(__file__).resolve().parent.parent
WORKFLOW_PATH = REPO_ROOT / ".github" / "workflows" / "build-companions.yml"

EXPECTED_PYTHON_TESTS = (
    "scripts/test_build_canopus_store_manifest.py",
    "scripts/test_build_companions_workflow.py",
    "scripts/test_build_docs_site.py",
    "scripts/test_build_incremental_ota.py",
    "scripts/test_canopus_mpu_patch.py",
    "scripts/test_generate_release_notes.py",
    "scripts/test_gnss_patches.py",
    "scripts/test_h4_frontend.py",
    "scripts/test_hrv_dashboard.py",
    "scripts/test_hrv_open_export.py",
    "scripts/test_pack_mass_module.py",
    "scripts/test_patch_quickapp_romfs.py",
    "scripts/test_port_hyperos4_assets.py",
    "scripts/test_preflight_o65m.py",
    "scripts/test_push_mass_module.py",
    "scripts/test_port_q65_media_icons.py",
    "scripts/test_port_q65_watchfaces.py",
    "scripts/test_port_q65_weather_bg.py",
    "scripts/test_release_ota.py",
    "scripts/test_reuse_hrv_rpk.py",
    "scripts/test_rfcomm_console.py",
    "scripts/test_stage_pages_ota.py",
    "scripts/test_svg2vmot.py",
    "scripts/test_os4_widgets_health.py",
    "scripts/test_os4_widgets_sports_time.py",
    "scripts/test_os4_widgets_weather_media.py",
    "scripts/test_port_os4_widgets_cli.py",
    "scripts/test_wamr_multi_instance_patch.py",
)

EXPECTED_HOST_C_TESTS = (
    "scripts/test_store_bridge.c",
    "scripts/test_boot_init.c",
    "scripts/test_ui_boost.c",
    "scripts/test_widget_glass_hook.c",
)


class TestBuildCompanionsWorkflow(unittest.TestCase):
    def setUp(self) -> None:
        self.assertTrue(WORKFLOW_PATH.is_file(), f"Missing {WORKFLOW_PATH}")
        self.raw = WORKFLOW_PATH.read_text(encoding="utf-8")
        self.data = yaml.safe_load(self.raw) if yaml is not None else None

    def _job_run_text(self) -> str:
        if self.data is not None:
            job = self.data["jobs"]["test-host-c-and-rec-server"]
            return "\n".join(str(step.get("run", "")) for step in job.get("steps", []))
        return self.raw

    def test_valid_yaml_structure(self) -> None:
        if self.data is not None:
            self.assertIsInstance(self.data, dict)
            self.assertIn("jobs", self.data)
            self.assertIsInstance(self.data["jobs"], dict)
            self.assertIn("test-host-c-and-rec-server", self.data["jobs"])
        else:
            self.assertIn("jobs:", self.raw)
            self.assertIn("test-host-c-and-rec-server:", self.raw)
            self.assertNotIn("\t", self.raw)

    def test_no_deprecated_node20_actions(self) -> None:
        for deprecated in DEPRECATED_NODE20_ACTIONS:
            self.assertNotIn(
                deprecated,
                self.raw,
                f"Deprecated Node 20 action {deprecated} found in {WORKFLOW_PATH.name}",
            )

    def test_references_all_sprint_python_unit_tests(self) -> None:
        run_text = self._job_run_text()
        for test_file in EXPECTED_PYTHON_TESTS:
            self.assertIn(
                test_file,
                run_text,
                f"Expected Python test suite {test_file} to be run in {WORKFLOW_PATH.name}",
            )
        self.assertIn("rec_export_server/test_rec_server.py", run_text)

    def test_references_host_c_tests(self) -> None:
        run_text = self._job_run_text()
        for c_test in EXPECTED_HOST_C_TESTS:
            self.assertIn(
                c_test,
                run_text,
                f"Expected host C test {c_test} to be run in {WORKFLOW_PATH.name}",
            )


if __name__ == "__main__":
    unittest.main()
