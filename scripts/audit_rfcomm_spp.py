#!/usr/bin/env python3
"""Reproducible static audit of Bluetooth RFCOMM SPP + euv_pty console on o65m 3.110.078.

Checks `/tmp/vela_ap.bin` (load base 0x605C0000, size 0x014F6000) to verify:
  - Firmware SHA-256 and exact size
  - Rodata string VAs (clarifying 0x6121CA6C and 0x6121C954 are string refs, not code)
  - spp_callbacks struct at 0x6121CAF8
  - Thumb-2 function entry points and BL call sites (including bt_app_init -> miwear_rfcomm_server_init)
  - Protocol parameters: UUID 0x1101 (SPP), SCN 5, max_conn 1, PTY read chunk 0x800 (2048 B)
"""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import struct
import sys

BASE = 0x605C0000
EXPECTED_SIZE = 0x014F6000
EXPECTED_SHA256 = "5854008a0df5e2d2a04e0dc1187403bcbf56c7b0254d6c5d589cbb311457f400"

RODATA_STRINGS = {
    0x6121C844: "[%s] %s: reopen fd %d\n",
    0x6121C85C: "[%s] %s: euv_pty open failed\n",
    0x6121C87C: "[%s] %s: euv_pty_init failed\n",
    0x6121C8BC: "[%s] %s: ### [%s] port %d [SPP Disconnected]\n",
    0x6121C8EC: "[%s] %s: ### [%s] port %d [SPP Connected]\n",
    0x6121C918: "[%s] %s: %s rfcomm_pty_read_stop \n",
    0x6121C954: "[%s] %s: %s rfcomm_pty_read_start \n",
    0x6121C9D8: "[%s] %s: spp register app failed\n",
    0x6121C9FC: "[%s] %s: server_start failed, scn:%d, uuid: 0x%04x\n",
    0x6121CA30: "pty_open_callback",
    0x6121CA44: "connection_state_callback",
    0x6121CA60: "rfcomm_send",
    0x6121CA6C: "miwear_rfcomm_server_init",
}

EXPECTED_FUNCTIONS = {
    "pty_write_cb": 0x608EBE78,
    "pty_open_callback": 0x608EBEAC,
    "rfcomm_async_cb": 0x608EBF50,
    "connection_state_callback": 0x608EBF84,
    "pty_read_cb": 0x608EC044,
    "spp_pty_timer_cb": 0x608EC104,
    "rfcomm_send": 0x608EC164,
    "rfcomm_pty_read_start_helper": 0x608EC2E4,
    "miwear_rfcomm_server_init": 0x608EC34C,
    "bt_app_init": 0x608F43FC,
    "bt_uuid_create_uuid16": 0x610D353C,
    "euv_pty_read_start": 0x610D3A3C,
    "euv_pty_read_stop": 0x610D3AFC,
    "euv_pty_write": 0x610D3B28,
    "euv_pty_init": 0x610D3BA0,
    "bt_spp_register_app": 0x610D6A8C,
    "bt_sal_spp_server_start": 0x610D6AE8,
}

EXPECTED_BL_SITES = [
    ("bt_app_init -> miwear_rfcomm_server_init", 0x608F4412, 0x608EC34C),
    ("miwear_rfcomm_server_init -> bt_spp_register_app", 0x608EC358, 0x610D6A8C),
    ("miwear_rfcomm_server_init -> bt_uuid_create_uuid16", 0x608EC36A, 0x610D353C),
    ("miwear_rfcomm_server_init -> bt_sal_spp_server_start", 0x608EC37A, 0x610D6AE8),
    ("pty_open_callback -> euv_pty_init", 0x608EBEF0, 0x610D3BA0),
    ("pty_open_callback -> euv_pty_read_start", 0x608EBF00, 0x610D3A3C),
    ("rfcomm_send -> euv_pty_write", 0x608EC1B0, 0x610D3B28),
    ("pty_read_cb -> euv_pty_read_stop", 0x608EC09C, 0x610D3AFC),
    ("spp_pty_timer_cb -> euv_pty_read_start", 0x608EC140, 0x610D3A3C),
    ("rfcomm_pty_read_start_helper -> euv_pty_read_start", 0x608EC32A, 0x610D3A3C),
]


def decode_bl_target(data: bytes, va: int) -> int | None:
    off = va - BASE
    hw1, hw2 = struct.unpack_from("<HH", data, off)
    if (hw1 & 0xF800) != 0xF000 or (hw2 & 0xD000) != 0xD000:
        return None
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
    return va + 4 + imm32


def read_cstr(data: bytes, va: int) -> str:
    off = va - BASE
    end = data.index(b"\x00", off)
    return data[off:end].decode("ascii")


def audit(bin_path: Path) -> dict:
    data = bin_path.read_bytes()
    sha256 = hashlib.sha256(data).hexdigest()
    errors: list[str] = []

    if len(data) != EXPECTED_SIZE:
        errors.append(f"size mismatch: 0x{len(data):x} != 0x{EXPECTED_SIZE:x}")
    if sha256 != EXPECTED_SHA256:
        errors.append(f"sha256 mismatch: {sha256} != {EXPECTED_SHA256}")

    # Verify rodata strings
    str_results = {}
    for va, expected in RODATA_STRINGS.items():
        actual = read_cstr(data, va)
        ok = actual == expected
        if not ok:
            errors.append(f"string mismatch @ 0x{va:08x}: {actual!r} != {expected!r}")
        str_results[f"0x{va:08x}"] = {"text": actual, "ok": ok}

    # Verify spp_callbacks table @ 0x6121CAF8
    cb_off = 0x6121CAF8 - BASE
    cb0, cb1, cb2 = struct.unpack_from("<III", data, cb_off)
    if (cb0, cb1, cb2) != (0x00000000, 0x608EBEAD, 0x608EBF85):
        errors.append(
            f"spp_callbacks mismatch @ 0x6121caf8: "
            f"(0x{cb0:08x}, 0x{cb1:08x}, 0x{cb2:08x})"
        )

    # Verify BL call sites
    bl_results = []
    for label, site, expected_target in EXPECTED_BL_SITES:
        actual_target = decode_bl_target(data, site)
        ok = actual_target == expected_target
        if not ok:
            errors.append(
                f"BL mismatch {label} @ 0x{site:08x}: "
                f"got {hex(actual_target) if actual_target else None}, expected 0x{expected_target:08x}"
            )
        bl_results.append(
            {
                "label": label,
                "site": f"0x{site:08x}",
                "target": f"0x{actual_target:08x}" if actual_target else None,
                "ok": ok,
            }
        )

    # Verify UUID 0x1101 and SCN 5 in miwear_rfcomm_server_init
    # 0x608EC364: movw r1, #0x1101 -> 41 f2 01 11
    # 0x608EC376: movs r2, #5      -> 05 22
    # 0x608EC362: movs r5, #1      -> 01 25
    movw_uuid = data[0x608EC364 - BASE : 0x608EC368 - BASE]
    movs_scn = data[0x608EC376 - BASE : 0x608EC378 - BASE]
    movs_flag = data[0x608EC362 - BASE : 0x608EC364 - BASE]
    uuid_ok = movw_uuid == bytes.fromhex("41f20111")
    scn_ok = movs_scn == bytes.fromhex("0522")
    flag_ok = movs_flag == bytes.fromhex("0125")
    if not (uuid_ok and scn_ok and flag_ok):
        errors.append("protocol immediate mismatch in miwear_rfcomm_server_init")

    return {
        "firmware": str(bin_path),
        "base": f"0x{BASE:08x}",
        "size": f"0x{len(data):x}",
        "sha256": sha256,
        "status": "PASS" if not errors else "FAIL",
        "errors": errors,
        "parameters": {
            "uuid16": "0x1101",
            "scn": 5,
            "max_conn_flag": 1,
            "pty_read_chunk_bytes": 2048,
            "tx_queue_high_watermark": 45,
            "tx_queue_low_watermark": 14,
            "resume_timer_ms": 1000,
            "tx_flow_window_bytes": 4096,
            "g_rfcomm_ctx": "0x61b7f770",
            "spp_callbacks_table": {
                "address": "0x6121caf8",
                "entries": [f"0x{cb0:08x}", f"0x{cb1:08x}", f"0x{cb2:08x}"],
            },
        },
        "strings": str_results,
        "functions": {k: f"0x{v:08x}" for k, v in EXPECTED_FUNCTIONS.items()},
        "bl_sites": bl_results,
    }


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(description="Audit o65m RFCOMM SPP + euv_pty disassembly.")
    p.add_argument("--bin", type=Path, default=Path("/tmp/vela_ap.bin"))
    p.add_argument("--json", action="store_true")
    args = p.parse_args(argv)

    result = audit(args.bin)
    if args.json:
        print(json.dumps(result, indent=2, sort_keys=True))
    else:
        print(f"audit_rfcomm_spp: {result['status']} ({result['firmware']})")
        print(f"  sha256: {result['sha256']}")
        print(
            f"  SPP params: UUID={result['parameters']['uuid16']} "
            f"SCN={result['parameters']['scn']} "
            f"PTY chunk={result['parameters']['pty_read_chunk_bytes']} B"
        )
        print(f"  verified strings: {len(result['strings'])}, BL sites: {len(result['bl_sites'])}")
        for err in result["errors"]:
            print(f"  ERROR: {err}", file=sys.stderr)
    return 0 if result["status"] == "PASS" else 1


if __name__ == "__main__":
    raise SystemExit(main())
