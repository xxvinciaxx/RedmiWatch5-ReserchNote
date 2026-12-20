#!/usr/bin/env python3
"""Unit tests for ROMFS tail-placement and slim + resource DDELTA50 incremental OTA."""

from __future__ import annotations

import os
import tempfile
import unittest
import zipfile
from pathlib import Path

from scripts import build_incremental_ota as ota
from scripts import egmi_res_tool as egmi
from scripts.patch_quickapp_romfs import DATA_ALIGN, IMAGE_PAD_ALIGN, RomfsDir, RomfsFile, build_romfs


def _make_fake_ota_zip(path: Path, parts: dict[str, bytes]) -> None:
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=1) as zf:
        zf.writestr("vela_ota.bin", b"OTA_BIN_HEADER" + b"\x00" * 1024)
        zf.writestr("version.txt", b"3.110.078\n")
        for k, v in parts.items():
            zf.writestr(k, v)


class TestIncrementalResourceDelta(unittest.TestCase):
    def test_reorder_romfs_keeps_front_offsets_stable_when_tail_grows(self) -> None:
        def build_img(oxy_len: int) -> bytes:
            root = RomfsDir(
                name="",
                entries=[
                    RomfsFile(name="oxygen.res", data=b"O" * oxy_len),
                    RomfsFile(name="alpha.res", data=b"A" * 65536),
                    RomfsFile(name="pressure.res", data=b"P" * 4096),
                    RomfsFile(name="zeta.res", data=b"Z" * 65536),
                ],
            )
            egmi.reorder_romfs_for_delta(root)
            names = [e.name for e in root.entries]
            self.assertEqual(names, ["alpha.res", "zeta.res", "oxygen.res", "pressure.res"])
            return build_romfs("image", root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)

        img_v1 = build_img(4096)
        img_v2 = build_img(24576)
        # After the 16-byte ROMFS superblock (total_size + checksum), alpha.res + zeta.res
        # must remain byte-for-byte identical at the exact same offsets.
        prefix_len = 131072
        self.assertEqual(img_v1[16:prefix_len], img_v2[16:prefix_len])
        patch, st = ota.ddelta_encode(img_v1, img_v2, block_size=65536)
        self.assertGreater(st["total_blocks"], 2)
        self.assertLess(st["changed_blocks"], st["total_blocks"])
        self.assertTrue(patch.startswith(ota.DDELTA_MAGIC))

    def test_slim_with_res_ddelta_embeds_patch_before_dd_and_falls_back_on_oversize(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            stock_ap = b"S" * 16384
            mod_ap = b"M" * 16384
            shared_font = b"F" * 16384
            # Tail-changed vela_app.bin (first 128 KiB identical, last 16 KiB modified)
            rng_front = bytes((i * 73 + 19) & 0xFF for i in range(131072))
            prev_app = rng_front + (b"\x11" * 16384)
            next_app = rng_front + (b"\x22" * 16384)

            stock_zip = root / "stock.zip"
            prev_zip = root / "prev_os4.zip"
            next_zip = root / "next_os4.zip"
            _make_fake_ota_zip(stock_zip, {"vela_ap.bin": stock_ap, "vela_app.bin": b"\x00" * 147456, "vela_font.bin": b"\x00" * 16384})
            _make_fake_ota_zip(prev_zip, {"vela_ap.bin": mod_ap, "vela_app.bin": prev_app, "vela_font.bin": shared_font})
            _make_fake_ota_zip(next_zip, {"vela_ap.bin": mod_ap, "vela_app.bin": next_app, "vela_font.bin": shared_font})

            out_ok = root / "code_slim_ok.zip"
            res = ota.build_incremental_ota(
                base_zip=stock_zip,
                target_zip=next_zip,
                output_zip=out_ok,
                mode="slim",
                block_size=65536,
                verify=True,
                exclude_partitions={"vela_app.bin", "vela_font.bin"},
                res_delta_base=prev_zip,
                max_bytes=2 * 1024 * 1024,
            )
            self.assertEqual(res["mode"], "slim+res_ddelta")
            self.assertTrue(res["res_delta_included"])
            self.assertFalse(res["res_delta_dropped_oversize"])
            # Unchanged vela_font.bin must be skipped; vela_app.patch must run BEFORE vela_ap.bin dd
            self.assertIn("ddelta_apply /dev/app /data/ota_tmp /ota/vela_app.patch", res["ota_sh"])
            self.assertNotIn("vela_font", res["ota_sh"])
            self.assertLess(
                res["ota_sh"].index("ddelta_apply /dev/app"),
                res["ota_sh"].index("dd if=/ota/vela_ap.bin"),
            )

            # Tight max_bytes triggers automatic fallback to code-only slim
            out_fb = root / "code_slim_fb.zip"
            res_fb = ota.build_incremental_ota(
                base_zip=stock_zip,
                target_zip=next_zip,
                output_zip=out_fb,
                mode="slim",
                block_size=65536,
                verify=True,
                exclude_partitions={"vela_app.bin", "vela_font.bin"},
                res_delta_base=prev_zip,
                max_bytes=res["output_zip_bytes"] - 1,
            )
            self.assertEqual(res_fb["mode"], "slim")
            self.assertFalse(res_fb["res_delta_included"])
            self.assertTrue(res_fb["res_delta_dropped_oversize"])
            self.assertNotIn("ddelta_apply", res_fb["ota_sh"])
            self.assertIn("dd if=/ota/vela_ap.bin", res_fb["ota_sh"])


if __name__ == "__main__":
    unittest.main()
