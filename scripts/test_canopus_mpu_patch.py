#!/usr/bin/env python3
"""Unit tests for --enable-canopus MPU Region 1 XN+PXN patch in patch_o65m_3110078.py."""
from __future__ import annotations

import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import patch_o65m_3110078 as p

VELA_AP_CANDIDATES = (
    os.path.abspath(
        os.path.join(os.path.dirname(__file__), "..", "..", "work", "unpacked", "vela_ap.bin")
    ),
    "/tmp/vela_ap.bin",
)
VELA_AP_PATH = next((path for path in VELA_AP_CANDIDATES if os.path.isfile(path)), VELA_AP_CANDIDATES[0])

XR_MPU_INIT_VA = 0x60F5E2D4
XR_MPU_INIT_COLD_PTR_VA = 0x61A91FDC
XR_MPU_INIT_WAKE_BL_VA = 0x60FFA00C
MPU_TABLE_BASE_VA = 0x61A7E480
R1_BASE_VA = 0x61A5F8C0
R1_LIMIT_VA = 0x63D73FFF


class TestCanopusMpuPatch(unittest.TestCase):
    def test_cli_flag_default_off_even_with_all(self):
        args_all = p.parse_args(["in.zip", "--all", "--dry-run"])
        self.assertFalse(args_all.enable_canopus)

        args_canopus = p.parse_args(["in.zip", "--enable-canopus", "--dry-run"])
        self.assertTrue(args_canopus.enable_canopus)

    def test_constants_exact_offsets_and_bytes(self):
        self.assertEqual(p.CANOPUS_MPU_R1_RBAR_OFF, 0x60F5E30C - p.BASE_ADDR)
        self.assertEqual(p.CANOPUS_MPU_R1_RLAR_OFF, 0x60F5E430 - p.BASE_ADDR)
        self.assertEqual(p.CANOPUS_MPU_R1_RBAR_EXPECT, bytes.fromhex("43 f0 03 03"))
        self.assertEqual(p.CANOPUS_MPU_R1_RBAR_NEW, bytes.fromhex("43 f0 02 03"))
        self.assertEqual(p.CANOPUS_MPU_R1_RLAR_EXPECT, struct.pack("<I", 0x63D73FF9))
        self.assertEqual(p.CANOPUS_MPU_R1_RLAR_NEW, struct.pack("<I", 0x63D73FE9))

    @unittest.skipUnless(os.path.isfile(VELA_AP_PATH), "unpacked vela_ap.bin not present")
    def test_apply_enable_canopus_on_real_vela_ap(self):
        with open(VELA_AP_PATH, "rb") as f:
            stock = f.read()

        args = p.parse_args(["in.zip", "--enable-canopus", "--dry-run"])
        patched, notes = p.apply_patches(stock, args)

        self.assertEqual(len(patched), len(stock))
        self.assertEqual(len(notes), 2)

        diffs = [i for i in range(len(stock)) if stock[i] != patched[i]]
        self.assertEqual(diffs, [0x99E30E, 0x99E430])
        self.assertEqual(stock[0x99E30E], 0x03)
        self.assertEqual(patched[0x99E30E], 0x02)
        self.assertEqual(stock[0x99E430], 0xF9)
        self.assertEqual(patched[0x99E430], 0xE9)

        # Verify patched RLAR has PXN=0 (bit 4) while preserving LIMIT, AttrIndx=4, EN=1
        rlar = struct.unpack_from("<I", patched, p.CANOPUS_MPU_R1_RLAR_OFF)[0]
        self.assertEqual(rlar, 0x63D73FE9)
        self.assertEqual(rlar & (1 << 4), 0)
        self.assertEqual(rlar & 0x0F, 0x09)

    @unittest.skipUnless(os.path.isfile(VELA_AP_PATH), "unpacked vela_ap.bin not present")
    def test_deepsleep_wakeup_calls_xr_mpu_init_and_table_regions_stay_pxn_clear(self):
        with open(VELA_AP_PATH, "rb") as f:
            stock = f.read()

        # Cold-boot Thumb pointer at 0x61A91FDC -> xr_mpu_init | 1
        cold_ptr = struct.unpack_from("<I", stock, XR_MPU_INIT_COLD_PTR_VA - p.BASE_ADDR)[0]
        self.assertEqual(cold_ptr, XR_MPU_INIT_VA | 1)

        # Deep-sleep resume BL at 0x60FFA00C -> 0x60F5E2D4 (Thumb-2 f764 f962)
        hw1, hw2 = struct.unpack_from("<HH", stock, XR_MPU_INIT_WAKE_BL_VA - p.BASE_ADDR)
        self.assertEqual((hw1, hw2), (0xF764, 0xF962))
        s = (hw1 >> 10) & 1
        imm10 = hw1 & 0x3FF
        j1 = (hw2 >> 13) & 1
        j2 = (hw2 >> 11) & 1
        imm11 = hw2 & 0x7FF
        i1 = 1 ^ (j1 ^ s)
        i2 = 1 ^ (j2 ^ s)
        imm32 = (s << 24) | (i1 << 23) | (i2 << 22) | (imm10 << 12) | (imm11 << 1)
        if s:
            imm32 -= 1 << 25
        self.assertEqual(XR_MPU_INIT_WAKE_BL_VA + 4 + imm32, XR_MPU_INIT_VA)

        # Literal pool @ 0x60F5E438 points to MPU descriptor table @ 0x61A7E480
        tbl_ptr = struct.unpack_from("<I", stock, 0x60F5E438 - p.BASE_ADDR)[0]
        self.assertEqual(tbl_ptr, MPU_TABLE_BASE_VA)

        # Verify all table-driven entries (Regions 3..14 active, Region 15 skipped)
        for i in range(13):
            entry_off = (MPU_TABLE_BASE_VA + i * 0x14) - p.BASE_ADDR
            idx = stock[entry_off + 0x40]
            base_addr, size = struct.unpack_from("<II", stock, entry_off + 0x44)
            ap_mode = stock[entry_off + 0x4C]
            if i == 12:
                # Slot 12 (Region 15) is empty/skipped
                self.assertEqual(size, 0)
                continue
            self.assertEqual(idx, 3 + i)
            self.assertGreater(size, 0x1F)
            self.assertEqual((base_addr | (base_addr + size)) & 0x1F, 0)
            # ap_mode 2/3 clear both RBAR.XN (bit 0) and RLAR.PXN (bit 4)
            self.assertIn(ap_mode, (2, 3), f"Region {idx} unexpectedly sets XN/PXN (ap_mode={ap_mode})")
            # No table region may overlap patched PSRAM Region 1
            limit_addr = base_addr + size - 1
            overlaps_r1 = not (limit_addr < R1_BASE_VA or base_addr > R1_LIMIT_VA)
            self.assertFalse(overlaps_r1, f"Region {idx} overlaps PSRAM Region 1")


if __name__ == "__main__":
    unittest.main()
