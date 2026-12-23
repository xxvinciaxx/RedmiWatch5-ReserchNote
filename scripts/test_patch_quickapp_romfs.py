#!/usr/bin/env python3
"""Unit tests for scripts/patch_quickapp_romfs.py (no stock firmware required)."""

import io
import json
import os
import tempfile
import unittest
import zipfile

import patch_quickapp_romfs as pq


def make_rpk_bytes(pkg: str, ver_name: str, ver_code: int, payload_size: int = 256) -> bytes:
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        manifest = {
            "package": pkg,
            "name": pkg.split(".")[-1],
            "versionName": ver_name,
            "versionCode": ver_code,
        }
        zf.writestr("manifest.json", json.dumps(manifest))
        zf.writestr("app.js", b"console.log('ok');\n" + (b"x" * payload_size))
    return buf.getvalue()


def make_fixture_romfs() -> bytes:
    root = pq.RomfsDir(name="")
    app_list = [
        {
            "fileName": "com.vela.calculator.release.1.0.9.rpk",
            "package": "com.vela.calculator",
            "versionName": "1.0.9",
            "versionCode": 10,
        },
        {
            "fileName": "com.application.vela.woodenfish.rpk",
            "package": "com.application.vela.woodenfish",
            "versionName": "1.0.3",
            "versionCode": 4,
        },
        {
            "fileName": "com.tencent.wechatrtos.release.1.1.0.rpk",
            "package": "com.tencent.wechatrtos",
            "versionName": "1.1.0",
            "versionCode": 2,
        },
    ]
    root.set_file("rpk_info.json", (json.dumps({"appList": app_list}, indent=4) + "\n").encode(), executable=True)
    for item in app_list:
        root.set_file(
            item["fileName"],
            make_rpk_bytes(item["package"], item["versionName"], item["versionCode"]),
        )
    # Add an orphaned duplicate RPK not listed in rpk_info.json
    root.set_file(
        "com.ximalaya.wearsmart.release.5.1.0.rpk",
        make_rpk_bytes("com.ximalaya.wearsmart", "5.1.0", 51, payload_size=2048),
    )
    # Add framework-patches/wchat_65
    fp = pq.RomfsDir(name="framework-patches")
    fp.set_file(
        "config.json",
        json.dumps({"com.tencent.wechatrtos": {"file_list": {"pages/pay/index": "wchat_65/"}}}).encode(),
    )
    wc = pq.RomfsDir(name="wchat_65")
    wc.set_file("index.jsc", b"FAKE_JSC_DATA")
    fp.entries.append(wc)
    root.entries.append(fp)

    return pq.build_romfs("quickapp", root)


class TestPatchQuickappRomfs(unittest.TestCase):
    def test_roundtrip_alignment_and_checksums(self) -> None:
        raw = make_fixture_romfs()
        summary = pq.verify_quickapp_romfs(raw)
        self.assertEqual(summary["vol_name"], "quickapp")
        self.assertEqual(summary["app_count"], 3)
        self.assertEqual(len(raw) % pq.IMAGE_PAD_ALIGN, 0)

    def test_debloat_and_inject_custom_rpk(self) -> None:
        raw = make_fixture_romfs()
        custom_rpk = make_rpk_bytes("com.hrv.o65m", "0.7.0", 13, payload_size=512)
        with tempfile.TemporaryDirectory() as td:
            rpk_path = os.path.join(td, "com.hrv.o65m.release.0.7.0.rpk")
            with open(rpk_path, "wb") as f:
                f.write(custom_rpk)

            patched, notes = pq.transform_quickapp_romfs(
                raw,
                debloat=True,
                inject_paths=[rpk_path],
            )

        summary = pq.verify_quickapp_romfs(patched)
        pkgs = set(summary["packages"])
        self.assertIn("com.vela.calculator", pkgs)
        self.assertIn("com.tencent.wechatrtos", pkgs)
        self.assertIn("com.hrv.o65m", pkgs)
        self.assertNotIn("com.application.vela.woodenfish", pkgs)
        # Orphaned RPK should be pruned
        _, root, _ = pq.parse_romfs(patched)
        self.assertIsNone(root.get_file("com.ximalaya.wearsmart.release.5.1.0.rpk"))
        # WeChat kept -> framework-patches kept
        self.assertIsNotNone(root.get_dir("framework-patches"))
        self.assertTrue(any("Injected custom RPK: com.hrv.o65m" in n for n in notes))

    def test_aggressive_debloat_cleans_framework_patches(self) -> None:
        raw = make_fixture_romfs()
        patched, _ = pq.transform_quickapp_romfs(raw, debloat_aggressive=True)
        summary = pq.verify_quickapp_romfs(patched)
        self.assertEqual(summary["packages"], ["com.vela.calculator"])
        _, root, _ = pq.parse_romfs(patched)
        self.assertIsNone(root.get_dir("framework-patches"))

    def test_inject_ui_boost(self) -> None:
        raw = make_fixture_romfs()
        fake_wasm = b"\x00asm\x01\x00\x00\x00" + b"\x00" * 64
        with tempfile.TemporaryDirectory() as td:
            wasm_path = os.path.join(td, "ui_boost.wasm")
            with open(wasm_path, "wb") as f:
                f.write(fake_wasm)
            patched, notes = pq.transform_quickapp_romfs(
                raw,
                debloat=True,
                ui_boost_wasm_path=wasm_path,
            )

            bad_path = os.path.join(td, "bad.wasm")
            with open(bad_path, "wb") as f:
                f.write(b"NOT_WASM")
            with self.assertRaises(ValueError):
                pq.transform_quickapp_romfs(raw, ui_boost_wasm_path=bad_path)

        summary = pq.verify_quickapp_romfs(patched)
        self.assertIn("com.vela.calculator", summary["packages"])
        _, root, _ = pq.parse_romfs(patched, verify_checksums=True)
        wf = root.get_file("ui_boost.wasm")
        sf = root.get_file("u.sh")
        self.assertIsNotNone(wf)
        self.assertIsNotNone(sf)
        self.assertEqual(wf.data, fake_wasm)
        self.assertTrue(sf.executable)
        self.assertEqual(sf.data, b"sleep 12\niwasm --interp --heap-size=16384 /quickapp/ui_boost.wasm &\n")
        self.assertIn(b"/quickapp/ui_boost.wasm", sf.data)
        self.assertTrue(any("Embedded UI Boost daemon" in n for n in notes))

    @staticmethod
    def _max_nsh_if_depth(script: str) -> int:
        depth = 0
        max_depth = 0
        for raw in script.splitlines():
            line = raw.strip()
            if line.startswith("if "):
                depth += 1
                if depth > max_depth:
                    max_depth = depth
            elif line == "fi":
                depth -= 1
        assert depth == 0, f"unbalanced if/fi: depth={depth}"
        return max_depth

    def test_inject_canopus_with_and_without_ui_boost(self) -> None:
        raw = make_fixture_romfs()
        fake_wasm = b"\x00asm\x01\x00\x00\x00" + b"\x00" * 64
        fake_elf = b"\x7fELF" + b"\x00" * 64
        fake_icon = bytes([0x19, 0x10, 0x00, 0x00]) + b"\x00" * 32
        fake_init = b"\x00asm\x01\x00\x00\x00" + b"\x01" * 32

        with tempfile.TemporaryDirectory() as td:
            ui_path = os.path.join(td, "ui_boost.wasm")
            elf_path = os.path.join(td, "canopus_supervisor.elf")
            icon_path = os.path.join(td, "manager_icon.bin")
            init_path = os.path.join(td, "cpc_boot_init.wasm")
            bad_path = os.path.join(td, "bad.bin")
            for p_path, data in [
                (ui_path, fake_wasm),
                (elf_path, fake_elf),
                (icon_path, fake_icon),
                (init_path, fake_init),
                (bad_path, b"BAD_MAGIC_BYTES_1234567890123456789012345678901234567890"),
            ]:
                with open(p_path, "wb") as f:
                    f.write(data)

            # Combined with UI boost
            patched_both, _ = pq.transform_quickapp_romfs(
                raw,
                debloat=True,
                ui_boost_wasm_path=ui_path,
                canopus_supervisor_path=elf_path,
                canopus_icon_path=icon_path,
                canopus_init_wasm_path=init_path,
            )
            pq.verify_quickapp_romfs(patched_both)
            _, root_both, _ = pq.parse_romfs(patched_both, verify_checksums=True)
            self.assertEqual(root_both.get_file("ui_boost.wasm").data, fake_wasm)
            self.assertEqual(root_both.get_file("canopus_supervisor.elf").data, fake_elf)
            self.assertEqual(root_both.get_file("manager_icon.bin").data, fake_icon)
            self.assertEqual(root_both.get_file("cpc_boot_init.wasm").data, fake_init)
            u_both = root_both.get_file("u.sh").data.decode("utf-8")
            self.assertLessEqual(self._max_nsh_if_depth(u_both), 2)
            self.assertNotIn("2>&1", u_both)
            self.assertNotIn("&&", u_both)
            self.assertIn("echo 1 > /tmp/.canopus_started", u_both)
            self.assertIn("/tmp/.u_canopus_go", u_both)
            self.assertNotIn("/tmp/.canopus_go", u_both)
            self.assertIn("/quickapp/ui_boost.wasm", u_both)
            self.assertIn("/quickapp/canopus_supervisor.elf", u_both)
            self.assertIn("/quickapp/cpc_boot_init.wasm", u_both)
            self.assertIn("if cmp /quickapp/.rom_rev /data/.rom_rev > /dev/null; then", u_both)
            self.assertIn("rm /data/canopus/supervisor.elf", u_both)
            self.assertIn("rm /data/canopus/canopus_store_bridge.wasm", u_both)
            self.assertIn("rm /data/canopus/manager_icon.bin", u_both)
            self.assertIn("rm /data/quickapp/files/com.hrv.o65m/hrv_daemon.override.wasm", u_both)
            self.assertIn("cp /quickapp/.rom_rev /data/.rom_rev", u_both)
            rev_both = root_both.get_file(".rom_rev")
            self.assertIsNotNone(rev_both)
            self.assertEqual(len(rev_both.data), 17)
            self.assertTrue(rev_both.data.endswith(b"\n"))

            # Canopus without UI boost
            patched_only, _ = pq.transform_quickapp_romfs(
                raw,
                canopus_supervisor_path=elf_path,
                canopus_icon_path=icon_path,
                canopus_init_wasm_path=init_path,
            )
            pq.verify_quickapp_romfs(patched_only)
            _, root_only, _ = pq.parse_romfs(patched_only, verify_checksums=True)
            self.assertIsNone(root_only.get_file("ui_boost.wasm"))
            u_only = root_only.get_file("u.sh").data.decode("utf-8")
            self.assertLessEqual(self._max_nsh_if_depth(u_only), 2)
            self.assertIn("sleep 15", u_only)
            self.assertNotIn("ui_boost.wasm", u_only)
            rev_only = root_only.get_file(".rom_rev")
            self.assertIsNotNone(rev_only)
            self.assertNotEqual(rev_both.data, rev_only.data)

            # Header validation checks
            with self.assertRaises(ValueError):
                pq.transform_quickapp_romfs(raw, canopus_icon_path=icon_path)
            with self.assertRaises(ValueError):
                pq.transform_quickapp_romfs(raw, canopus_supervisor_path=bad_path)
            with self.assertRaises(ValueError):
                pq.transform_quickapp_romfs(raw, canopus_supervisor_path=elf_path, canopus_icon_path=bad_path)
            with self.assertRaises(ValueError):
                pq.transform_quickapp_romfs(raw, canopus_supervisor_path=elf_path, canopus_init_wasm_path=bad_path)

            # .fw_version stamp is deterministic and does not affect .rom_rev
            stamped, _ = pq.transform_quickapp_romfs(
                patched_only,
                prune_orphans=False,
                fw_tag="v2.1.10",
                fw_variant="os4_private",
            )
            pq.verify_quickapp_romfs(stamped)
            _, root_stamped, _ = pq.parse_romfs(stamped, verify_checksums=True)
            fw_file = root_stamped.get_file(".fw_version")
            self.assertIsNotNone(fw_file)
            self.assertEqual(fw_file.data, b"tag=v2.1.10\nvariant=os4_private\n")
            self.assertEqual(
                pq.parse_fw_version(fw_file.data),
                {"tag": "v2.1.10", "variant": "os4_private"},
            )
            self.assertEqual(root_stamped.get_file(".rom_rev").data, rev_only.data)


if __name__ == "__main__":
    unittest.main()
