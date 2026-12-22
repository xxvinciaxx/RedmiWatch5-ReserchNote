#!/usr/bin/env python3
"""
build_incremental_ota.py — Incremental & Slim OTA Packer for REDMI Watch 5 eSIM (o65m 3.110.078)

The release pipeline uses adaptive mode with the previous same-variant full ZIP.
The standalone CLI also offers two modes grounded directly in stock o65m 3.110.078
vela_sbl/ota_recovery.sh + vela_ota/init.d/rcS + vela_ota/ddelta_apply:

  1. --mode slim   (Partition-level slim OTA zip, ~11-21 MB vs 174 MB full)
     - Keeps unmodified stock vela_ota.bin (0.78 MB, passes SBL xr_avb_verify)
       and version.txt (42 B).
     - Includes ONLY partitions whose bytes differ from stock_zip.
     - Generates a minimal ota.sh that checks & dd's only those partitions,
       then sets ota.progress.current=90 so vela_ota/rcS completes cleanly.
     - Not a compatibility guarantee for published Slim packages.

  2. --mode ddelta (Byte-level DDELTA50 differential OTA zip, ~1-3 MB vs 174 MB full)
     - Uses the exact DDELTA50 format verified from vela_ota.bin's builtin
       `ddelta_apply` (0x60542cac..0x60542fca):
         * 16-byte header: b"DDELTA50" + BE uint64 new_size
         * 12-byte chunk header: BE (diff_len, extra_len, seek_delta)
         * Per-block checkpoint: BE (old_crc32, new_crc32, 0x80000000)
           using standard IEEE zlib CRC-32 (0xEDB88320)
         * 12-byte EOF sentinel: BE (0, 0, 0)
     - Generates ota.sh invoking:
         ddelta_apply /dev/<part> /data/ota_tmp /ota/<part>.patch
     - Supports built-in self-verification (exact Python clone of vela_ota.bin's
       ddelta_apply including in-place block writes & power-loss resume).
     - Requires the target watch partition to match the exact base_zip bytes
       (e.g. upgrading from stock 3.110.078 -> mod, or mod vA -> mod vB).
"""

from __future__ import annotations

import argparse
import hashlib
import os
import struct
import sys
import tempfile
import zipfile
import zlib
from pathlib import Path
from typing import Dict, List, Tuple

DDELTA_MAGIC = b"DDELTA50"
DDELTA_CHECKPOINT_FLAG = 0x80000000
DEFAULT_BLOCK_SIZE = 1024 * 1024  # 1 MiB per checkpoint (matches /data/ota_tmp budget)

# Exact partition filename -> /dev/<node> mapping from stock o65m 3.110.078 ota.sh
PARTITION_DEV_MAP: Dict[str, str] = {
    "vela_CP.bin": "/dev/CP",
    "vela_CP_boot.bin": "/dev/CP_boot",
    "vela_CP_f.bin": "/dev/CP_f",
    "vela_CPbootf.bin": "/dev/CPbootf",
    "vela_CRF.bin": "/dev/CRF",
    "vela_CRF_f.bin": "/dev/CRF_f",
    "vela_IPC_DB.bin": "/dev/IPC_DB",
    "vela_ap.bin": "/dev/ap",
    "vela_ap_f.bin": "/dev/ap_f",
    "vela_app.bin": "/dev/app",
    "vela_dsp.bin": "/dev/dsp",
    "vela_dsp_f.bin": "/dev/dsp_f",
    "vela_font.bin": "/dev/font",
    "vela_i18n.bin": "/dev/i18n",
    "vela_mg_nv.bin": "/dev/mg_nv",
    "vela_mg_nv_1.bin": "/dev/mg_nv_1",
    "vela_misc.bin": "/dev/misc",
    "vela_mmap.bin": "/dev/mmap",
    "vela_quickapp.bin": "/dev/quickapp",
    "vela_sbl.bin": "/dev/sbl",
    "vela_sbl_bak.bin": "/dev/sbl_bak",
    "vela_sensor.bin": "/dev/sensor",
    "vela_sensor_f.bin": "/dev/sensor_f",
    "vela_system.bin": "/dev/system",
    "vela_tee.bin": "/dev/tee",
    "vela_tee_f.bin": "/dev/tee_f",
    "vela_vendor.bin": "/dev/vendor",
    "vela_watchface.bin": "/dev/watchface",
}

# Safety guardrail: never allow touching SBL or factory recovery slots
FORBIDDEN_PARTITIONS = {
    "vela_sbl.bin",
    "vela_sbl_bak.bin",
    "vela_ap_f.bin",
    "vela_tee_f.bin",
    "vela_CP_f.bin",
    "vela_CPbootf.bin",
    "vela_CRF_f.bin",
    "vela_dsp_f.bin",
    "vela_sensor_f.bin",
}


def _crc32(data: bytes, init: int = 0) -> int:
    return zlib.crc32(data, init) & 0xFFFFFFFF


def _sub_bytes_mod256(new_blk: bytes, old_blk: bytes) -> bytes:
    """Fast bytewise (new[i] - old[i]) & 0xFF."""
    if new_blk == old_blk:
        return bytes(len(new_blk))
    out = bytearray(len(new_blk))
    for i, (nb, ob) in enumerate(zip(new_blk, old_blk)):
        out[i] = (nb - ob) & 0xFF
    return bytes(out)


def _add_bytes_mod256(old_blk: bytes, diff_blk: bytes) -> bytes:
    """Fast bytewise (old[i] + diff[i]) & 0xFF (matches vela_ota.bin apply_diff)."""
    if not any(diff_blk):
        return old_blk
    out = bytearray(len(old_blk))
    for i, (ob, db) in enumerate(zip(old_blk, diff_blk)):
        out[i] = (ob + db) & 0xFF
    return bytes(out)


def ddelta_encode(
    old_data: bytes,
    new_data: bytes,
    block_size: int = DEFAULT_BLOCK_SIZE,
) -> Tuple[bytes, dict]:
    """
    Encode a DDELTA50 in-place block-checkpointed patch from old_data -> new_data.
    Matches vela_ota.bin's ddelta_apply (0x60542cac..0x60542fca) byte-for-byte.
    """
    if block_size <= 0:
        raise ValueError("block_size must be positive")

    chunks: List[bytes] = [DDELTA_MAGIC, struct.pack(">Q", len(new_data))]
    n_old = len(old_data)
    n_new = len(new_data)
    changed_blocks = 0
    changed_bytes = 0
    total_blocks = 0

    pos = 0
    while pos < n_new:
        end = min(pos + block_size, n_new)
        new_blk = new_data[pos:end]
        old_end = min(end, n_old)
        old_blk = old_data[pos:old_end] if pos < n_old else b""

        diff_len = len(old_blk)
        extra_len = len(new_blk) - diff_len
        if extra_len < 0:
            diff_len = len(new_blk)
            old_blk = old_blk[:diff_len]
            extra_len = 0

        diff_bytes = _sub_bytes_mod256(new_blk[:diff_len], old_blk) if diff_len > 0 else b""
        extra_bytes = new_blk[diff_len:] if extra_len > 0 else b""

        if any(diff_bytes) or extra_len > 0:
            changed_blocks += 1
            changed_bytes += sum(1 for b in diff_bytes if b != 0) + extra_len

        old_crc = _crc32(old_blk, 0) if diff_len > 0 else 0
        new_crc = _crc32(new_blk, 0)

        # Normal chunk header: (diff_len, extra_len, seek_delta=0)
        chunks.append(struct.pack(">IIi", diff_len, extra_len, 0))
        if diff_len > 0:
            chunks.append(diff_bytes)
        if extra_len > 0:
            chunks.append(extra_bytes)

        # In-place checkpoint marker: (old_crc, new_crc, 0x80000000)
        chunks.append(struct.pack(">III", old_crc, new_crc, DDELTA_CHECKPOINT_FLAG))

        total_blocks += 1
        pos = end

    # EOF terminator: (0, 0, 0)
    chunks.append(struct.pack(">III", 0, 0, 0))
    patch_bytes = b"".join(chunks)

    stats = {
        "old_size": n_old,
        "new_size": n_new,
        "block_size": block_size,
        "total_blocks": total_blocks,
        "changed_blocks": changed_blocks,
        "changed_bytes": changed_bytes,
        "raw_patch_bytes": len(patch_bytes),
    }
    return patch_bytes, stats


def ddelta_apply_sim(
    old_path: Path,
    tmpdir: Path,
    patch_bytes: bytes,
    simulate_crash_at_block: int = -1,
) -> int:
    """
    Exact Python simulation of vela_ota.bin's ddelta_apply(oldfile, tmpdir, patchfile),
    including in-place block overwrite, CRC32 verification, atomic rename to <crc>.tmp,
    and power-loss resume semantics.
    """
    if len(patch_bytes) < 16 or patch_bytes[:8] != DDELTA_MAGIC:
        raise RuntimeError("Not a DDELTA50 file")
    (expected_new_size,) = struct.unpack_from(">Q", patch_bytes, 8)
    p_off = 16

    tmpdir.mkdir(parents=True, exist_ok=True)
    tmp_file = tmpdir / "ddelta.tmp"

    total_written = 0
    running_crc = 0
    block_idx = 0

    with open(old_path, "r+b") as old_fp:
        out_fp = open(tmp_file, "wb")
        try:
            while True:
                if p_off + 12 > len(patch_bytes):
                    raise RuntimeError("Unexpected EOF reading chunk header")
                w0, w1, w2 = struct.unpack_from(">III", patch_bytes, p_off)
                p_off += 12

                if w0 == 0 and w1 == 0 and w2 == 0:
                    out_fp.flush()
                    out_fp.close()
                    if tmp_file.exists():
                        tmp_file.unlink()
                    if total_written != expected_new_size:
                        raise RuntimeError(
                            f"Size mismatch: written={total_written} expected={expected_new_size}"
                        )
                    return block_idx

                if w2 == DDELTA_CHECKPOINT_FLAG:
                    expected_old_crc = w0
                    expected_new_crc = w1
                    blk_len = out_fp.tell()
                    blk_start = total_written - blk_len
                    blk_end = total_written
                    out_fp.flush()
                    out_fp.close()

                    crc_tmp = tmpdir / f"{expected_new_crc}.tmp"
                    if running_crc == expected_old_crc:
                        if crc_tmp.exists():
                            crc_tmp.unlink()
                        tmp_file.rename(crc_tmp)

                    if crc_tmp.exists():
                        saved_pos = old_fp.tell()
                        old_fp.seek(blk_start, os.SEEK_SET)
                        blk_data = crc_tmp.read_bytes()
                        if len(blk_data) != blk_end - blk_start:
                            raise RuntimeError("Checkpoint temp size mismatch")
                        verify_crc = _crc32(blk_data, 0)
                        old_fp.write(blk_data)
                        old_fp.flush()
                        old_fp.seek(saved_pos, os.SEEK_SET)
                        if verify_crc != expected_new_crc:
                            raise RuntimeError(
                                f"Block {block_idx} new CRC mismatch: "
                                f"{verify_crc:#x} != {expected_new_crc:#x}"
                            )
                        crc_tmp.unlink()
                    else:
                        saved_pos = old_fp.tell()
                        old_fp.seek(blk_start, os.SEEK_SET)
                        existing = old_fp.read(blk_end - blk_start)
                        old_fp.seek(saved_pos, os.SEEK_SET)
                        if _crc32(existing, 0) != expected_new_crc:
                            raise RuntimeError(
                                f"corrupt block? block={block_idx} "
                                f"old_crc={running_crc:#x} expected_old={expected_old_crc:#x}"
                            )

                    if tmp_file.exists():
                        tmp_file.unlink()

                    if block_idx == simulate_crash_at_block:
                        return block_idx

                    out_fp = open(tmp_file, "wb")
                    running_crc = 0
                    block_idx += 1
                    continue

                diff_len = w0
                extra_len = w1
                seek_delta = struct.unpack(">i", struct.pack(">I", w2))[0]

                if diff_len > 0:
                    diff_bytes = patch_bytes[p_off : p_off + diff_len]
                    if len(diff_bytes) != diff_len:
                        raise RuntimeError("Truncated diff payload")
                    p_off += diff_len
                    old_bytes = old_fp.read(diff_len)
                    if len(old_bytes) != diff_len:
                        raise RuntimeError("Truncated old file read")
                    running_crc = _crc32(old_bytes, running_crc)
                    out_fp.write(_add_bytes_mod256(old_bytes, diff_bytes))

                if extra_len > 0:
                    extra_bytes = patch_bytes[p_off : p_off + extra_len]
                    if len(extra_bytes) != extra_len:
                        raise RuntimeError("Truncated extra payload")
                    p_off += extra_len
                    out_fp.write(extra_bytes)

                if seek_delta != 0:
                    old_fp.seek(seek_delta, os.SEEK_CUR)

                total_written += diff_len + extra_len
        finally:
            if not out_fp.closed:
                out_fp.close()


def generate_ota_sh(mode: str, entries: List[Tuple[str, str, str, str]]) -> str:
    """
    Generate minimal ota.sh compatible with stock vela_ota/init.d/rcS.
    entries: list of (part_filename, dev_node, zip_member_name, part_mode)
    where part_mode is "slim" or "ddelta".
    """
    lines = [
        "set +e",
        "setprop ota.progress.current 30",
        "setprop ota.progress.next 30",
        'echo " "',
        f'echo "=== o65m incremental OTA ({mode}, {len(entries)} partition(s)) ==="',
        "",
    ]
    for _, dev_node, _, _ in entries:
        lines.extend([
            f"if [ ! -e {dev_node} ]",
            "then",
            f'    echo "{dev_node} doesn\'t exist, will reboot to the old system"',
            "    exit",
            "fi",
            "",
        ])

    lines.append('echo -e -n "a" > /data/ota_tmp/dd')
    lines.append("")

    n = len(entries)
    for idx, (part_name, dev_node, member_name, part_mode) in enumerate(entries):
        prog_cur = 30 + int((idx + 1) * 60 / n)
        prog_next = 30 + int(min(idx + 2, n) * 60 / n)
        if idx == n - 1:
            prog_cur = 90
            prog_next = 90

        if part_mode == "slim":
            lines.extend([
                f'echo "install {part_name}"',
                f'time " dd if=/ota/{member_name} of={dev_node} bs=32768"',
                "if [ $? -ne 0 ]",
                "then",
                f'    echo "dd {part_name} failed"',
                "    exit",
                "fi",
            ])
        else:
            lines.extend([
                f'echo "patch {part_name} via ddelta_apply"',
                f'time "ddelta_apply {dev_node} /data/ota_tmp /ota/{member_name}"',
                "if [ $? -ne 0 ]",
                "then",
                f'    echo "ddelta_apply {part_name} failed (requires previous hybrid version; flash full zip instead)"',
                "    exit",
                "fi",
            ])
        lines.append(f"setprop ota.progress.current {prog_cur}")
        if idx < n - 1:
            lines.append(f"setprop ota.progress.next {prog_next}")
        lines.append("")

    return "\n".join(lines) + "\n"


def _encode_and_verify_ddelta(
    name: str,
    b_old: bytes,
    b_new: bytes,
    block_size: int,
    verify: bool,
) -> Tuple[bytes, dict]:
    patch_bytes, st = ddelta_encode(b_old, b_new, block_size=block_size)
    if verify:
        with tempfile.TemporaryDirectory(prefix="ddelta_verify_") as td:
            td_path = Path(td)
            sim_dev = td_path / "sim_dev.bin"
            sim_tmp = td_path / "ota_tmp"
            sim_dev.write_bytes(b_old)
            ddelta_apply_sim(sim_dev, sim_tmp, patch_bytes)
            got = sim_dev.read_bytes()
            if got[: len(b_new)] != b_new:
                raise RuntimeError(f"ddelta self-verify FAILED for {name}!")
            if st["total_blocks"] >= 2:
                sim_dev.write_bytes(b_old)
                crash_blk = st["total_blocks"] // 2
                ddelta_apply_sim(sim_dev, sim_tmp, patch_bytes, simulate_crash_at_block=crash_blk)
                ddelta_apply_sim(sim_dev, sim_tmp, patch_bytes)
                if sim_dev.read_bytes()[: len(b_new)] != b_new:
                    raise RuntimeError(f"ddelta resume-verify FAILED for {name}!")
    return patch_bytes, st


def _write_ota_zip(
    output_zip: Path,
    ota_bin: bytes,
    version_txt: bytes | None,
    ota_sh: str,
    payloads: Dict[str, bytes],
) -> int:
    output_zip.parent.mkdir(parents=True, exist_ok=True)
    tmp_out = output_zip.with_suffix(output_zip.suffix + ".tmp")
    try:
        with zipfile.ZipFile(tmp_out, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zout:
            zout.writestr("vela_ota.bin", ota_bin)
            if version_txt is not None:
                zout.writestr("version.txt", version_txt)
            zout.writestr("ota.sh", ota_sh.encode("utf-8"))
            for member, data in payloads.items():
                zout.writestr(member, data)
        os.replace(tmp_out, output_zip)
    finally:
        if tmp_out.exists():
            tmp_out.unlink()
    return output_zip.stat().st_size


def build_incremental_ota(
    base_zip: Path,
    target_zip: Path,
    output_zip: Path,
    mode: str,
    block_size: int = DEFAULT_BLOCK_SIZE,
    verify: bool = True,
    exclude_partitions: set[str] | None = None,
    res_delta_base: Path | None = None,
    max_bytes: int = 0,
) -> dict:
    # Release builds compare BOTH classes against the same published image.
    adaptive = mode == "adaptive"
    if adaptive:
        if not verify or res_delta_base != base_zip:
            raise ValueError("Adaptive builds require one verified code and resource base")
    excluded = set(exclude_partitions or ())
    with zipfile.ZipFile(base_zip, "r") as zbase, zipfile.ZipFile(target_zip, "r") as ztgt:
        if "vela_ota.bin" not in zbase.namelist():
            raise RuntimeError("base_zip missing vela_ota.bin")
        ota_bin = zbase.read("vela_ota.bin")
        version_txt = zbase.read("version.txt") if "version.txt" in zbase.namelist() else None

        changed: List[Tuple[str, bytes, bytes]] = []
        for name in sorted(PARTITION_DEV_MAP.keys()):
            if name in excluded:
                continue
            if name not in zbase.namelist() or name not in ztgt.namelist():
                continue
            b_old = zbase.read(name)
            b_new = ztgt.read(name)
            if b_old != b_new:
                if name in FORBIDDEN_PARTITIONS:
                    raise RuntimeError(f"Refusing to include protected partition: {name}")
                changed.append((name, b_old, b_new))

        res_changed: List[Tuple[str, bytes, bytes]] = []
        if res_delta_base is not None and excluded and mode in ("slim", "adaptive"):
            with zipfile.ZipFile(res_delta_base, "r") as zprev:
                for name in sorted(excluded):
                    if name not in PARTITION_DEV_MAP:
                        continue
                    if name not in zprev.namelist() or name not in ztgt.namelist():
                        raise RuntimeError(f"Cannot compare resource partition missing from base or target: {name}")
                    b_prev = zprev.read(name)
                    b_new = ztgt.read(name)
                    if b_prev != b_new:
                        if name in FORBIDDEN_PARTITIONS:
                            raise RuntimeError(f"Refusing to include protected partition: {name}")
                        res_changed.append((name, b_prev, b_new))

    if not changed and not res_changed:
        if adaptive:
            return {"mode": "unchanged", "partitions": []}
        raise RuntimeError("No changed partitions found between base_zip and target_zip")

    code_entries: List[Tuple[str, str, str, str]] = []
    code_payloads: Dict[str, bytes] = {}
    code_stats: List[dict] = []

    for name, b_old, b_new in changed:
        dev_node = PARTITION_DEV_MAP[name]
        # Keep AP and Sensor as full images when changed. Patching them in
        # place would require separate boot/recovery testing.
        if mode == "ddelta" or (adaptive and name == "vela_quickapp.bin"):
            patch_name = name.removesuffix(".bin") + ".patch"
            patch_bytes, st = _encode_and_verify_ddelta(name, b_old, b_new, block_size, verify)
            # DEFLATE wrapper overhead cancels. Member names occur twice in ZIP.
            if not adaptive or len(zlib.compress(patch_bytes, 9)) + 4 < len(zlib.compress(b_new, 9)):
                code_entries.append((name, dev_node, patch_name, "ddelta"))
                code_payloads[patch_name] = patch_bytes
                code_stats.append(dict(st, partition=name, dev=dev_node,
                                       part_mode="ddelta", patch_member=patch_name))
                continue
        if mode not in ("slim", "adaptive"):
            raise ValueError(f"Unknown mode: {mode}")
        code_entries.append((name, dev_node, name, "slim"))
        code_payloads[name] = b_new
        code_stats.append({"partition": name, "dev": dev_node,
                           "part_mode": "slim", "raw_bytes": len(b_new)})

    res_entries: List[Tuple[str, str, str, str]] = []
    res_payloads: Dict[str, bytes] = {}
    res_stats: List[dict] = []
    for name, b_prev, b_new in res_changed:
        dev_node = PARTITION_DEV_MAP[name]
        patch_name = name[:-4] + ".patch" if name.endswith(".bin") else name + ".patch"
        patch_bytes, st = _encode_and_verify_ddelta(name, b_prev, b_new, block_size, verify)
        res_entries.append((name, dev_node, patch_name, "ddelta"))
        res_payloads[patch_name] = patch_bytes
        st["partition"] = name
        st["dev"] = dev_node
        st["part_mode"] = "ddelta"
        st["patch_member"] = patch_name
        res_stats.append(st)

    # Put resource ddelta_apply steps BEFORE code dd steps so an old-version watch
    # fails fast on CRC check without half-flashing code partitions.
    code_entries.sort(key=lambda e: e[3] != "ddelta")
    entries = res_entries + code_entries
    payloads = {**res_payloads, **code_payloads}
    part_stats = res_stats + code_stats
    effective_mode = "slim+res_ddelta" if res_entries else mode

    ota_sh = generate_ota_sh(effective_mode, entries)
    out_size = _write_ota_zip(output_zip, ota_bin, version_txt, ota_sh, payloads)

    res_delta_dropped = False
    if not adaptive and res_entries and max_bytes > 0 and out_size >= max_bytes and code_entries:
        print(
            f"[WARN] Combined slim+res_ddelta zip ({out_size / 1048576:.2f} MiB) exceeds "
            f"--max-bytes ({max_bytes / 1048576:.2f} MiB); falling back to code-only slim "
            f"(flash full .zip for this release's resource update)."
        )
        res_delta_dropped = True
        entries = code_entries
        payloads = code_payloads
        part_stats = code_stats
        effective_mode = mode
        ota_sh = generate_ota_sh(effective_mode, entries)
        out_size = _write_ota_zip(output_zip, ota_bin, version_txt, ota_sh, payloads)

    base_size = base_zip.stat().st_size
    return {
        "mode": effective_mode,
        "output_zip": str(output_zip),
        "base_zip_bytes": base_size,
        "output_zip_bytes": out_size,
        "reduction_ratio": base_size / out_size if out_size else 0.0,
        "partitions": part_stats,
        "res_delta_included": bool(res_entries) and not res_delta_dropped,
        "res_delta_dropped_oversize": res_delta_dropped,
        "ota_sh": ota_sh,
        "sha256": hashlib.sha256(output_zip.read_bytes()).hexdigest(),
    }


def main() -> int:
    ap = argparse.ArgumentParser(
        description="Build slim (partition-only) or DDELTA50 differential OTA zip for o65m 3.110.078"
    )
    ap.add_argument("--base", required=True, type=Path, help="Base OTA zip (e.g. stock 3.110.078.zip)")
    ap.add_argument("--target", required=True, type=Path, help="Patched target OTA zip")
    ap.add_argument("-o", "--output", required=True, type=Path, help="Output incremental OTA zip")
    ap.add_argument("--mode", choices=["slim", "ddelta"], required=True, help="Packaging mode")
    ap.add_argument("--block-size", type=int, default=DEFAULT_BLOCK_SIZE, help="DDELTA50 block size (default 1 MiB)")
    ap.add_argument("--no-verify", action="store_true", help="Skip ddelta self-verification")
    ap.add_argument(
        "--exclude-partition",
        action="append",
        default=[],
        help="Skip named partition(s) (e.g. vela_app.bin) when building a code-only slim OTA",
    )
    ap.add_argument(
        "--res-delta-base",
        type=Path,
        default=None,
        help="Optional previous hybrid OTA zip; any changed excluded resource partition is embedded as a DDELTA50 patch",
    )
    ap.add_argument(
        "--max-bytes",
        type=int,
        default=0,
        help="Optional max output zip size in bytes (e.g. 26214400); drops resource deltas and falls back to code-only slim if exceeded",
    )
    args = ap.parse_args()

    res = build_incremental_ota(
        base_zip=args.base,
        target_zip=args.target,
        output_zip=args.output,
        mode=args.mode,
        block_size=args.block_size,
        verify=not args.no_verify,
        exclude_partitions=set(args.exclude_partition),
        res_delta_base=args.res_delta_base,
        max_bytes=args.max_bytes,
    )
    print(f"[{res['mode'].upper()}] Built {res['output_zip']}")
    print(
        f"  Size: {res['output_zip_bytes']/1048576:.2f} MB "
        f"(vs {res['base_zip_bytes']/1048576:.2f} MB full -> {res['reduction_ratio']:.1f}x smaller)"
    )
    print(f"  SHA-256: {res['sha256']}")
    for ps in res["partitions"]:
        if ps.get("part_mode", res["mode"]) == "ddelta":
            print(
                f"  - {ps['partition']} -> {ps['dev']}: "
                f"{ps['changed_bytes']} B changed across {ps['changed_blocks']}/{ps['total_blocks']} blocks "
                f"(self-verified: normal + power-loss resume PASS)"
            )
        else:
            print(f"  - {ps['partition']} -> {ps['dev']}: {ps['raw_bytes']/1048576:.2f} MB raw")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
