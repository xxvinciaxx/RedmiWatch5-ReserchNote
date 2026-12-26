#!/usr/bin/env python3
"""Unit tests for diff-driven GitHub Release notes generator."""

from __future__ import annotations

import unittest
from pathlib import Path

from scripts import generate_release_notes as grn

REPO_ROOT = Path(__file__).resolve().parent.parent


class TestGenerateReleaseNotes(unittest.TestCase):
    def test_non_firmware_canopus_module_update(self) -> None:
        notes = grn.render_release_notes(
            tag="v1.4.11",
            repo_root=REPO_ROOT,
            prev_tag="v1.4.10",
            changed_files=[
                "canopus/modules/o65m-core-o65m/o65m_core.c",
                "canopus/modules/o65m-core-o65m/Canopus.toml",
                "canopus/modules/video-player-o65m/video_player.c",
                "canopus/modules/video-player-o65m/Canopus.toml",
            ],
            commits=[("51c18d1", "feat(o65m_core): intercept system notifications into Watch HyperIsland")],
        )
        self.assertIn("无固件改动", notes)
        self.assertIn("无需重新刷机", notes)
        self.assertIn("No Firmware Changes in This Release", notes)
        self.assertIn("`o65m_core`", notes)
        self.assertIn("`video_player`", notes)
        self.assertIn("51c18d1", notes)
        self.assertNotIn("仅更新 Canopus 原生模块 **`video_player", notes)

    def test_non_firmware_quickapp_and_debug_bridge_update(self) -> None:
        notes = grn.render_release_notes(
            tag="v1.4.11",
            repo_root=REPO_ROOT,
            prev_tag="v1.4.10",
            changed_files=[
                "canopus_store/src/pages/index/index.ux",
                "debug_quickapp/src/pages/index/index.ux",
                "debug_bridge/debug_server.py",
                "docs/USER_GUIDE.md",
            ],
            commits=[("9dc3d26", "fix(debug-bridge,store): persist boot.sh & versions")],
        )
        self.assertIn("无固件改动", notes)
        self.assertIn("「模块商店」快应用", notes)
        self.assertIn("「调试桥」快应用", notes)
        self.assertIn("debug_bridge/", notes)
        self.assertIn("docs/", notes)

    def test_firmware_change_detected_accurately(self) -> None:
        notes = grn.render_release_notes(
            tag="v1.5.0",
            repo_root=REPO_ROOT,
            prev_tag="v1.4.10",
            changed_files=[
                "tools/o65m-pack/src/main.rs",
                "debug_bridge/ui_boost.c",
            ],
            commits=[("abc1234", "feat(firmware): improve ui_boost wake latency")],
        )
        self.assertIn("含固件改动", notes)
        self.assertIn("Firmware Changes Included", notes)
        self.assertIn("o65m-pack", notes)
        self.assertIn("ui_boost.wasm", notes)
        self.assertNotIn("本次更新说明（无固件改动）", notes)

    def test_real_repo_head_smoke(self) -> None:
        notes = grn.render_release_notes(tag="v1.4.11", repo_root=REPO_ROOT)
        self.assertIn("构建版本 v1.4.11", notes)
        self.assertNotIn("__TAG__", notes)
        self.assertNotIn("__MOTION_VG_VER__", notes)
        for _folder, mod_id in grn.PUBLISHED_MODULE_DIRS:
            self.assertIn(f"{mod_id}-", notes)
        self.assertIn("3.110.078_o65m_os4.zip", notes)
        self.assertIn("o65m_dev_runtime.zip", notes)
        self.assertNotIn("vglite_demo-", notes)

    def test_shared_h4_header_updates_all_h4_modules(self) -> None:
        notes = grn.render_release_notes(
            tag="v2.1.15",
            repo_root=REPO_ROOT,
            prev_tag="v2.1.14",
            changed_files=[grn.SHARED_H4_HEADER],
            commits=[("1234567", "refactor(h4): update shared UI header")],
        )
        for mod_id in ("sleep_h4", "pressure_h4", "breath_h4"):
            self.assertIn(f"`{mod_id}`", notes)
            self.assertIn(f"{mod_id}-", notes)


if __name__ == "__main__":
    unittest.main()
