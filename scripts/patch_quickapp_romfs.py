#!/usr/bin/env python3
"""
patch_quickapp_romfs.py — Pure-Python ROMFS unpacker, debloater, custom RPK
injector, and genromfs-compatible (-a 512) repacker for REDMI Watch 5 eSIM
(o65m, FW 3.110.078) `vela_quickapp.bin` (standalone or inside OTA zip).

Zero external dependencies: verifies superblock & entry checksums, 512-byte
sector data alignment, `rpk_info.json` integrity, and partition size ceiling.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import struct
import sys
import zipfile
from dataclasses import dataclass, field
from typing import Dict, List, Optional, Set, Tuple

ROMFS_MAGIC = b"-rom1fs-"
STOCK_QUICKAPP_MAX_SIZE = 9_304_064  # 0x8DF800 (stock vela_quickapp.bin size)
DATA_ALIGN = 512
IMAGE_PAD_ALIGN = 1024

# Default debloat preset: removes mini-games, novelty apps, and heavy media/social
# apps while keeping practical utilities (Calculator, SmartHome, BaiduMap, WeChat).
# Orphaned duplicate RPKs not listed in rpk_info.json are always pruned on repack.
DEFAULT_DEBLOAT_PACKAGES: Set[str] = {
    "com.application.vela.woodenfish",
    "com.application.TheBookOfAnswers",
    "com.application.watch.24count",
    "com.application.watch.fistPower",
    "com.application.watch.foodg",
    "com.application.N67.MemoryCard",
    "com.xiaomi.vela.dadishu",
    "com.vela.minigame.2048",
    "com.vela.minigame.colorblock",
    "com.vela.game.bridge",
    "com.bcz.watch",
    "com.ximalaya.wearsmart",
    "com.netease.vela",
    "com.watch.qq.vela",
    "com.umetrip.hlzhmiWatchN62",
    "cn.ticktick.task",
    "com.calendar.vela.wnlxiaomi",
}

AGGRESSIVE_KEEP_PACKAGES: Set[str] = {
    "com.vela.calculator",
}


def align_up(val: int, alignment: int) -> int:
    return (val + alignment - 1) & ~(alignment - 1)


def romfs_word_sum(data: bytes) -> int:
    if len(data) % 4 != 0:
        raise ValueError(f"Checksum input length {len(data)} is not a multiple of 4")
    n = len(data) // 4
    return sum(struct.unpack(f">{n}I", data)) & 0xFFFFFFFF


def romfs_compute_checksum(data_with_zero_csum: bytes) -> int:
    return (-romfs_word_sum(data_with_zero_csum)) & 0xFFFFFFFF


@dataclass
class RomfsFile:
    name: str
    data: bytes
    executable: bool = False


@dataclass
class RomfsDir:
    name: str
    entries: List[RomfsFile | RomfsDir] = field(default_factory=list)
    executable: bool = True

    def get_file(self, name: str) -> Optional[RomfsFile]:
        for e in self.entries:
            if isinstance(e, RomfsFile) and e.name == name:
                return e
        return None

    def get_dir(self, name: str) -> Optional[RomfsDir]:
        for e in self.entries:
            if isinstance(e, RomfsDir) and e.name == name:
                return e
        return None

    def set_file(self, name: str, data: bytes, executable: bool = False) -> None:
        for e in self.entries:
            if isinstance(e, RomfsFile) and e.name == name:
                e.data = data
                e.executable = executable
                return
        self.entries.append(RomfsFile(name=name, data=data, executable=executable))

    def remove_entry(self, name: str) -> bool:
        before = len(self.entries)
        self.entries = [e for e in self.entries if e.name != name]
        return len(self.entries) < before


def parse_romfs(buf: bytes, verify_checksums: bool = True) -> Tuple[str, RomfsDir, Dict[str, int]]:
    """Parse a -rom1fs- image into a RomfsDir tree and return (vol_name, root, stats)."""
    if len(buf) < 32 or buf[:8] != ROMFS_MAGIC:
        raise ValueError("Invalid ROMFS magic (expected b'-rom1fs-')")

    full_size, _ = struct.unpack_from(">II", buf, 8)
    if full_size > len(buf) or full_size < 32:
        raise ValueError(f"Invalid ROMFS full_size={full_size} for buffer len={len(buf)}")

    if verify_checksums:
        sb_len = min(512, full_size)
        if romfs_word_sum(buf[:sb_len]) != 0:
            raise ValueError("ROMFS superblock checksum failed")

    vol_end = buf.index(b"\x00", 16)
    vol_name = buf[16:vol_end].decode("utf-8")
    root_off = align_up(vol_end + 1, 16)

    stats = {"files": 0, "dirs": 0, "unaligned_files": 0, "full_size": full_size}

    def read_dir(pos: int, dir_name: str) -> RomfsDir:
        d = RomfsDir(name=dir_name)
        seen: Set[int] = set()
        while pos:
            if pos in seen:
                raise ValueError(f"Cycle detected in ROMFS directory at 0x{pos:x}")
            seen.add(pos)
            next_hdr, spec, size, _ = struct.unpack_from(">IIII", buf, pos)
            ftype = next_hdr & 7
            fexec = bool((next_hdr >> 3) & 1)
            nxt = next_hdr & ~15
            name_end = buf.index(b"\x00", pos + 16)
            name = buf[pos + 16 : name_end].decode("utf-8")
            data_off = align_up(name_end + 1, 16)

            if verify_checksums and romfs_word_sum(buf[pos:data_off]) != 0:
                raise ValueError(f"ROMFS header checksum failed for {name!r} at 0x{pos:x}")

            if name not in (".", ".."):
                if ftype == 1:
                    stats["dirs"] += 1
                    sub = read_dir(spec, name)
                    sub.executable = fexec
                    d.entries.append(sub)
                elif ftype == 2:
                    stats["files"] += 1
                    if data_off % DATA_ALIGN != 0:
                        stats["unaligned_files"] += 1
                    d.entries.append(
                        RomfsFile(
                            name=name,
                            data=buf[data_off : data_off + size],
                            executable=fexec,
                        )
                    )
                else:
                    raise ValueError(f"Unsupported ROMFS node type={ftype} for {name!r}")
            pos = nxt
        return d

    root = read_dir(root_off, "")
    return vol_name, root, stats


def _name_padded(name: str) -> bytes:
    raw = name.encode("utf-8") + b"\x00"
    pad = align_up(len(raw), 16) - len(raw)
    return raw + (b"\x00" * pad)


def _header_size(name: str) -> int:
    return 16 + len(_name_padded(name))


def build_romfs(
    vol_name: str,
    root: RomfsDir,
    data_align: int = DATA_ALIGN,
    pad_align: int = IMAGE_PAD_ALIGN,
) -> bytes:
    """Serialize a RomfsDir tree into a genromfs-compatible (-a 512) ROMFS image."""
    out = bytearray()

    # Superblock header (full_size & checksum patched at the end)
    vol_bytes = _name_padded(vol_name)
    out.extend(ROMFS_MAGIC)
    out.extend(struct.pack(">II", 0, 0))
    out.extend(vol_bytes)
    root_off = len(out)

    def write_node_header(
        pos: int,
        nxt: int,
        ftype: int,
        fexec: bool,
        spec: int,
        size: int,
        name: str,
    ) -> None:
        name_blk = _name_padded(name)
        next_word = (nxt & ~15) | ((1 if fexec else 0) << 3) | (ftype & 7)
        hdr0 = struct.pack(">IIII", next_word, spec, size, 0) + name_blk
        csum = romfs_compute_checksum(hdr0)
        hdr = struct.pack(">IIII", next_word, spec, size, csum) + name_blk
        out[pos : pos + len(hdr)] = hdr

    def emit_dir(d: RomfsDir, self_off: int, parent_off: int) -> None:
        # Layout items in this directory: '.', '..', then all children
        # Reserve space and link siblings via `nxt`.
        prev_hdr_info: Optional[Tuple[int, int, bool, int, int, str]] = None

        def link_previous(next_pos: int) -> None:
            nonlocal prev_hdr_info
            if prev_hdr_info is not None:
                p_pos, p_type, p_exec, p_spec, p_size, p_name = prev_hdr_info
                write_node_header(p_pos, next_pos, p_type, p_exec, p_spec, p_size, p_name)
                prev_hdr_info = None

        # '.' entry
        dot_pos = len(out)
        assert dot_pos == self_off
        out.extend(b"\x00" * _header_size("."))
        prev_hdr_info = (dot_pos, 1, True, self_off, 0, ".")

        # '..' entry (type=0 hardlink to parent dir)
        dotdot_pos = len(out)
        link_previous(dotdot_pos)
        out.extend(b"\x00" * _header_size(".."))
        prev_hdr_info = (dotdot_pos, 0, False, parent_off, 0, "..")

        for entry in d.entries:
            if isinstance(entry, RomfsFile):
                hdr_len = _header_size(entry.name)
                # Pad before header so that (hdr_pos + hdr_len) is aligned to data_align
                cur = len(out)
                target_data = align_up(cur + hdr_len, data_align)
                target_hdr = target_data - hdr_len
                if target_hdr > cur:
                    out.extend(b"\x00" * (target_hdr - cur))
                f_pos = len(out)
                link_previous(f_pos)
                out.extend(b"\x00" * hdr_len)
                assert len(out) == target_data
                out.extend(entry.data)
                rem = align_up(len(out), 16) - len(out)
                if rem:
                    out.extend(b"\x00" * rem)
                prev_hdr_info = (f_pos, 2, entry.executable, 0, len(entry.data), entry.name)
            elif isinstance(entry, RomfsDir):
                d_pos = len(out)
                link_previous(d_pos)
                out.extend(b"\x00" * _header_size(entry.name))
                sub_start = len(out)
                emit_dir(entry, sub_start, self_off)
                prev_hdr_info = (d_pos, 1, entry.executable, sub_start, 0, entry.name)
            else:
                raise TypeError(f"Unexpected entry: {entry!r}")

        # Finalize last sibling with nxt=0
        link_previous(0)

    emit_dir(root, root_off, root_off)
    full_size = len(out)

    # Patch full_size & superblock checksum
    struct.pack_into(">II", out, 8, full_size, 0)
    sb_len = min(512, full_size)
    sb_csum = romfs_compute_checksum(bytes(out[:sb_len]))
    struct.pack_into(">I", out, 12, sb_csum)

    # Pad total image to pad_align (1024B) like genromfs
    padded_len = align_up(full_size, pad_align)
    if padded_len > len(out):
        out.extend(b"\x00" * (padded_len - len(out)))

    return bytes(out)


def read_rpk_manifest(rpk_bytes: bytes, filename: str) -> dict:
    with zipfile.ZipFile(io_bytes(rpk_bytes), "r") as zf:
        if "manifest.json" not in zf.namelist():
            raise ValueError(f"{filename} does not contain manifest.json")
        manifest = json.loads(zf.read("manifest.json").decode("utf-8"))
    for key in ("package", "versionName", "versionCode"):
        if key not in manifest:
            raise ValueError(f"{filename} manifest.json missing required key {key!r}")
    return manifest


def io_bytes(b: bytes):
    import io

    return io.BytesIO(b)


def load_rpk_info(root: RomfsDir) -> dict:
    f = root.get_file("rpk_info.json")
    if f is None:
        raise ValueError("rpk_info.json not found in ROMFS root")
    return json.loads(f.data.decode("utf-8"))


def verify_quickapp_romfs(buf: bytes, max_size: int = STOCK_QUICKAPP_MAX_SIZE) -> Dict[str, object]:
    if len(buf) > max_size:
        raise ValueError(
            f"Generated vela_quickapp.bin ({len(buf)} B) exceeds stock ceiling ({max_size} B)"
        )
    vol_name, root, stats = parse_romfs(buf, verify_checksums=True)
    if stats["unaligned_files"] != 0:
        raise ValueError(f"Found {stats['unaligned_files']} non-512B-aligned files in ROMFS")

    info = load_rpk_info(root)
    app_list = info.get("appList")
    if not isinstance(app_list, list):
        raise ValueError("rpk_info.json missing 'appList' array")

    root_files = {e.name: e for e in root.entries if isinstance(e, RomfsFile)}
    seen_pkgs: Set[str] = set()
    for item in app_list:
        fname = item["fileName"]
        pkg = item["package"]
        if pkg in seen_pkgs:
            raise ValueError(f"Duplicate package in rpk_info.json: {pkg}")
        seen_pkgs.add(pkg)
        if fname not in root_files:
            raise ValueError(f"rpk_info.json references missing file: {fname}")
        manifest = read_rpk_manifest(root_files[fname].data, fname)
        if manifest["package"] != pkg:
            raise ValueError(
                f"Package mismatch for {fname}: rpk_info={pkg!r} vs manifest={manifest['package']!r}"
            )

    return {
        "vol_name": vol_name,
        "image_size": len(buf),
        "full_size": stats["full_size"],
        "files": stats["files"],
        "dirs": stats["dirs"],
        "app_count": len(app_list),
        "packages": [a["package"] for a in app_list],
    }


def compute_rom_rev(payloads: List[Tuple[str, bytes]]) -> bytes:
    """Compute deterministic 16-hex ROMFS payload revision stamp matching o65m-pack."""
    h = hashlib.sha256()
    for name, data in payloads:
        h.update(name.encode("utf-8"))
        h.update(b"\x00")
        h.update(struct.pack("<Q", len(data)))
        h.update(data)
    return (h.hexdigest()[:16] + "\n").encode("utf-8")


def format_fw_version(tag: str, variant: Optional[str] = None) -> bytes:
    """Format `/quickapp/.fw_version` payload matching o65m-pack byte-for-byte."""
    lines = [f"tag={tag.strip()}"]
    if variant and variant.strip():
        lines.append(f"variant={variant.strip()}")
    return ("\n".join(lines) + "\n").encode("utf-8")


def parse_fw_version(data: bytes) -> Dict[str, str]:
    """Parse key=value lines from `/quickapp/.fw_version`."""
    out: Dict[str, str] = {}
    for raw_line in data.decode("utf-8", errors="ignore").splitlines():
        line = raw_line.strip()
        if not line or "=" not in line:
            continue
        k, v = line.split("=", 1)
        k = k.strip()
        v = v.strip()
        if k and v:
            out[k] = v
    return out


def _build_u_sh(
    *,
    has_ui_boost: bool,
    has_canopus: bool,
    has_canopus_icon: bool,
    has_canopus_init: bool,
    has_canopus_i18n: bool = False,
    has_hrv_daemon: bool = False,
    has_store_bridge: bool = False,
) -> bytes:
    """Build `/quickapp/u.sh` with <= 2 nested `if` levels for NuttX NSH."""
    if has_ui_boost and not has_canopus and not has_hrv_daemon and not has_store_bridge:
        return b"sleep 12\niwasm --interp --heap-size=16384 /quickapp/ui_boost.wasm &\n"

    lines = []
    if has_hrv_daemon:
        lines.extend(
            [
                "echo 1 > /tmp/.hrv_started",
                "if [ -f /data/quickapp/files/com.hrv.o65m/hrv_daemon.wasm ]; then",
                "  mv /data/quickapp/files/com.hrv.o65m/hrv_daemon.wasm /data/quickapp/files/com.hrv.o65m/hrv_daemon.wasm.bak",
                "fi",
            ]
        )
    if has_canopus:
        lines.append("echo 1 > /tmp/.canopus_started")
    if has_store_bridge:
        lines.append("echo 1 > /tmp/.store_bridge_started")

    if has_ui_boost:
        lines.append("sleep 12")
    else:
        lines.append("sleep 15")

    lines.extend(
        [
            "if [ -f /tmp/.u_safe_mode ]; then",
            "  rm /tmp/.u_safe_mode",
            "fi",
            "if [ -f /tmp/.u_hrv_ran ]; then",
            "  rm /tmp/.u_hrv_ran",
            "fi",
            "if [ -f /data/.boot_s4 ]; then",
            "  echo 1 > /tmp/.u_safe_mode",
            '  echo "bootloop detected (5 strikes): all third-party mods disabled for this boot" > /data/safe_mode.log',
            "fi",
            "if [ -f /data/.boot_s3 ]; then",
            "  echo 1 > /data/.boot_s4",
            "fi",
            "if [ -f /data/.boot_s2 ]; then",
            "  echo 1 > /data/.boot_s3",
            "fi",
            "if [ -f /data/.boot_s1 ]; then",
            "  echo 1 > /data/.boot_s2",
            "fi",
            "echo 1 > /data/.boot_s1",
        ]
    )

    if has_ui_boost:
        lines.extend(
            [
                "if [ ! -f /tmp/.u_safe_mode ]; then",
                "  if [ ! -f /data/no_uiboost ]; then",
                "    iwasm --interp --heap-size=16384 /quickapp/ui_boost.wasm &",
                "  fi",
                "fi",
                "sleep 3",
            ]
        )

    lines.extend(
        [
            "if [ -f /tmp/.u_rom_sync ]; then",
            "  rm /tmp/.u_rom_sync",
            "fi",
            "if cmp /quickapp/.rom_rev /data/.rom_rev > /dev/null; then",
            "  echo 0 > /tmp/.u_rom_ok",
            "else",
            "  echo 1 > /tmp/.u_rom_sync",
            "fi",
            "if [ -f /tmp/.u_rom_sync ]; then",
            "  if [ -f /data/canopus/supervisor.elf ]; then",
            "    rm /data/canopus/supervisor.elf",
            "  fi",
            "  if [ -f /data/canopus/cpc_boot_init.wasm ]; then",
            "    rm /data/canopus/cpc_boot_init.wasm",
            "  fi",
            "  if [ -f /data/canopus/canopus_store_bridge.wasm ]; then",
            "    rm /data/canopus/canopus_store_bridge.wasm",
            "  fi",
            "  if [ -f /data/canopus/manager_icon.bin ]; then",
            "    rm /data/canopus/manager_icon.bin",
            "  fi",
            "  if [ -f /data/canopus/i18n.bin ]; then",
            "    rm /data/canopus/i18n.bin",
            "  fi",
            "  if [ -f /data/quickapp/files/com.hrv.o65m/hrv_daemon.override.wasm ]; then",
            "    rm /data/quickapp/files/com.hrv.o65m/hrv_daemon.override.wasm",
            "  fi",
            "  cp /quickapp/.rom_rev /data/.rom_rev",
            "  rm /tmp/.u_rom_sync",
            "fi",
        ]
    )

    if has_canopus:
        lines.extend(
            [
                "if [ ! -d /data/canopus ]; then",
                "  mkdir /data/canopus",
                "fi",
                "if [ ! -d /data/canopus/inbox ]; then",
                "  mkdir /data/canopus/inbox",
                "fi",
            ]
        )
        if has_canopus_icon:
            lines.extend(
                [
                    "if [ ! -f /data/canopus/manager_icon.bin ]; then",
                    "  cp /quickapp/manager_icon.bin /data/canopus/manager_icon.bin",
                    "fi",
                ]
            )
        if has_canopus_i18n:
            lines.extend(
                [
                    "if [ ! -f /data/canopus/i18n.bin ]; then",
                    "  cp /quickapp/canopus_i18n.bin /data/canopus/i18n.bin",
                    "fi",
                ]
            )
        lines.extend(
            [
                "if [ -f /tmp/.u_canopus_go ]; then",
                "  rm /tmp/.u_canopus_go",
                "fi",
                "if [ ! -f /tmp/.u_safe_mode ]; then",
                "  if [ ! -f /data/no_canopus ]; then",
                "    echo 1 > /tmp/.u_canopus_go",
                "  fi",
                "fi",
                "if [ -f /tmp/.u_canopus_go ]; then",
                "  if [ -f /data/canopus/.loading ]; then",
                '    echo "canopus: previous boot crashed during load, skipping once and clearing lock" > /data/canopus/boot.log',
                "    rm /data/canopus/.loading",
                "    rm /tmp/.u_canopus_go",
                "  fi",
                "fi",
                "if [ -f /tmp/.u_canopus_go ]; then",
                "  echo 1 > /data/canopus/.loading",
                '  echo "canopus: boot start" > /data/canopus/boot.log',
                "  if [ -f /data/canopus/supervisor.elf ]; then",
                "    insmod /data/canopus/supervisor.elf canopus_supervisor >> /data/canopus/boot.log",
                "  else",
                "    insmod /quickapp/canopus_supervisor.elf canopus_supervisor >> /data/canopus/boot.log",
                "  fi",
            ]
        )
        if has_canopus_init:
            lines.extend(
                [
                    "  if [ -f /data/canopus/cpc_boot_init.wasm ]; then",
                    "    iwasm --interp --heap-size=16384 /data/canopus/cpc_boot_init.wasm >> /data/canopus/boot.log",
                    "  else",
                    "    iwasm --interp --heap-size=16384 /quickapp/cpc_boot_init.wasm >> /data/canopus/boot.log",
                    "  fi",
                ]
            )
        else:
            lines.extend(
                [
                    "  if [ -f /data/canopus/cpc_boot_init.wasm ]; then",
                    "    iwasm --interp --heap-size=16384 /data/canopus/cpc_boot_init.wasm >> /data/canopus/boot.log",
                    "  fi",
                ]
            )
        lines.extend(
            [
                "  rm /data/canopus/.loading",
                "  rm /tmp/.u_canopus_go",
                "fi",
            ]
        )

    if has_hrv_daemon or has_store_bridge:
        lines.append("sleep 30")

    if has_hrv_daemon:
        lines.extend(
            [
                "if [ ! -d /data/quickapp ]; then",
                "  mkdir /data/quickapp",
                "fi",
                "if [ ! -d /data/quickapp/files ]; then",
                "  mkdir /data/quickapp/files",
                "fi",
                "if [ ! -d /data/quickapp/files/com.hrv.o65m ]; then",
                "  mkdir /data/quickapp/files/com.hrv.o65m",
                "fi",
                "if [ -f /tmp/.u_hrv_go ]; then",
                "  rm /tmp/.u_hrv_go",
                "fi",
                "if [ ! -f /tmp/.u_safe_mode ]; then",
                "  if [ ! -f /data/no_hrv ]; then",
                "    echo 1 > /tmp/.u_hrv_go",
                "  fi",
                "fi",
                "if [ -f /tmp/.u_hrv_go ]; then",
                "  if [ -f /data/quickapp/files/com.hrv.o65m/.hrv_loading ]; then",
                "    rm /data/quickapp/files/com.hrv.o65m/.hrv_loading",
                "    rm /tmp/.u_hrv_go",
                "  fi",
                "fi",
                "if [ -f /tmp/.u_hrv_go ]; then",
                "  echo 1 > /data/quickapp/files/com.hrv.o65m/.hrv_loading",
                "  echo 1 > /tmp/.u_hrv_ran",
                "  if [ -f /data/quickapp/files/com.hrv.o65m/hrv_daemon.override.wasm ]; then",
                "    iwasm --interp --heap-size=65536 /data/quickapp/files/com.hrv.o65m/hrv_daemon.override.wasm > /dev/null &",
                "  else",
                "    iwasm --interp --heap-size=65536 /quickapp/hrv_daemon.wasm > /dev/null &",
                "  fi",
                "  rm /tmp/.u_hrv_go",
                "fi",
            ]
        )

    if has_store_bridge:
        lines.extend(
            [
                "if [ -f /tmp/.u_store_go ]; then",
                "  rm /tmp/.u_store_go",
                "fi",
                "if [ ! -f /tmp/.u_safe_mode ]; then",
                "  if [ ! -f /data/no_canopus_store ]; then",
                "    echo 1 > /tmp/.u_store_go",
                "  fi",
                "fi",
                "if [ -f /tmp/.u_store_go ]; then",
                "  if [ -f /data/canopus/canopus_store_bridge.wasm ]; then",
                "    iwasm --interp --heap-size=16384 /data/canopus/canopus_store_bridge.wasm >> /data/canopus/boot.log &",
                "  else",
                "    iwasm --interp --heap-size=16384 /quickapp/canopus_store_bridge.wasm >> /data/canopus/boot.log &",
                "  fi",
                "  rm /tmp/.u_store_go",
                "fi",
            ]
        )

    lines.extend(
        [
            "if [ -f /tmp/.u_safe_mode ]; then",
            "  sleep 10",
            "else",
            "  sleep 45",
            "fi",
            "if [ -f /tmp/.u_hrv_ran ]; then",
            "  if [ -f /data/quickapp/files/com.hrv.o65m/.hrv_loading ]; then",
            "    rm /data/quickapp/files/com.hrv.o65m/.hrv_loading",
            "  fi",
            "  rm /tmp/.u_hrv_ran",
            "fi",
            "if [ -f /data/.boot_s1 ]; then",
            "  rm /data/.boot_s1",
            "fi",
            "if [ -f /data/.boot_s2 ]; then",
            "  rm /data/.boot_s2",
            "fi",
            "if [ -f /data/.boot_s3 ]; then",
            "  rm /data/.boot_s3",
            "fi",
            "if [ -f /data/.boot_s4 ]; then",
            "  rm /data/.boot_s4",
            "fi",
        ]
    )
    return ("\n".join(lines) + "\n").encode("utf-8")


def transform_quickapp_romfs(
    qa_bytes: bytes,
    *,
    debloat: bool = False,
    debloat_aggressive: bool = False,
    remove_targets: Optional[List[str]] = None,
    keep_targets: Optional[List[str]] = None,
    inject_paths: Optional[List[str]] = None,
    ui_boost_wasm_path: Optional[str] = None,
    hrv_daemon_wasm_path: Optional[str] = None,
    canopus_supervisor_path: Optional[str] = None,
    canopus_icon_path: Optional[str] = None,
    canopus_i18n_path: Optional[str] = None,
    canopus_init_wasm_path: Optional[str] = None,
    fw_tag: Optional[str] = None,
    fw_variant: Optional[str] = None,
    prune_orphans: bool = True,
) -> Tuple[bytes, List[str]]:
    vol_name, root, _ = parse_romfs(qa_bytes, verify_checksums=True)
    info = load_rpk_info(root)
    app_list: List[dict] = list(info.get("appList", []))
    notes: List[str] = []

    remove_set: Set[str] = set(remove_targets or [])
    keep_set: Set[str] = set(keep_targets or [])

    if debloat_aggressive:
        for item in app_list:
            if item["package"] not in AGGRESSIVE_KEEP_PACKAGES:
                remove_set.add(item["package"])
    elif debloat:
        remove_set.update(DEFAULT_DEBLOAT_PACKAGES)

    # Apply --keep overrides
    remove_set -= keep_set

    # 1. Remove targeted apps from appList and root
    kept_apps: List[dict] = []
    removed_files: Set[str] = set()
    for item in app_list:
        pkg = item["package"]
        fname = item["fileName"]
        if (pkg in remove_set or fname in remove_set) and (
            pkg not in keep_set and fname not in keep_set
        ):
            root.remove_entry(fname)
            removed_files.add(fname)
            notes.append(f"  - Removed stock app: {pkg} ({fname})")
        else:
            kept_apps.append(item)
    app_list = kept_apps

    # 2. Prune orphaned .rpk files not referenced by rpk_info.json
    if prune_orphans:
        active_fnames = {a["fileName"] for a in app_list}
        for e in list(root.entries):
            if isinstance(e, RomfsFile) and e.name.endswith(".rpk") and e.name not in active_fnames:
                root.remove_entry(e.name)
                notes.append(f"  - Pruned orphaned RPK: {e.name} ({len(e.data):,} B)")

    # 3. Clean up framework-patches for removed packages (e.g., WeChat)
    remaining_pkgs = {a["package"] for a in app_list}
    fp_dir = root.get_dir("framework-patches")
    if fp_dir is not None:
        cfg_file = fp_dir.get_file("config.json")
        if cfg_file is not None:
            fp_cfg = json.loads(cfg_file.data.decode("utf-8"))
            changed_fp = False
            for pkg in list(fp_cfg.keys()):
                if pkg not in remaining_pkgs:
                    file_map = fp_cfg[pkg].get("file_list", {})
                    subdirs = {v.strip("/") for v in file_map.values() if v.strip("/")}
                    for sd in subdirs:
                        if fp_dir.remove_entry(sd):
                            notes.append(f"  - Removed unused framework-patches/{sd}/ for {pkg}")
                    del fp_cfg[pkg]
                    changed_fp = True
            if changed_fp:
                if not fp_cfg:
                    root.remove_entry("framework-patches")
                    notes.append("  - Removed empty framework-patches/ directory")
                else:
                    cfg_file.data = (json.dumps(fp_cfg, indent=4) + "\n").encode("utf-8")

    # 4. Inject custom RPKs
    for rpk_path in inject_paths or []:
        with open(rpk_path, "rb") as f:
            rpk_data = f.read()
        fname = os.path.basename(rpk_path)
        manifest = read_rpk_manifest(rpk_data, fname)
        pkg = manifest["package"]
        ver_name = str(manifest["versionName"])
        ver_code = int(manifest["versionCode"])

        # Replace any existing entry with the same package name
        for existing in list(app_list):
            if existing["package"] == pkg:
                if existing["fileName"] != fname:
                    root.remove_entry(existing["fileName"])
                app_list.remove(existing)

        root.set_file(fname, rpk_data, executable=False)
        app_list.append(
            {
                "fileName": fname,
                "package": pkg,
                "versionName": ver_name,
                "versionCode": ver_code,
            }
        )
        notes.append(f"  + Injected custom RPK: {pkg} v{ver_name} (code {ver_code}, {len(rpk_data):,} B) as {fname}")

    # 5. Embed offline dynamic 333.3MHz UI boost and/or Canopus Supervisor into /quickapp/
    if (canopus_icon_path or canopus_i18n_path or canopus_init_wasm_path) and not canopus_supervisor_path:
        raise ValueError("Canopus icon/i18n/init requires canopus_supervisor_path")

    if ui_boost_wasm_path:
        with open(ui_boost_wasm_path, "rb") as f:
            wasm_data = f.read()
        if len(wasm_data) < 8 or wasm_data[:4] != b"\x00asm":
            raise ValueError(f"Invalid WASM module (missing \\x00asm header): {ui_boost_wasm_path}")
        root.set_file("ui_boost.wasm", wasm_data, executable=False)
        notes.append(f"  + Embedded UI Boost daemon: /quickapp/ui_boost.wasm ({len(wasm_data):,} B)")

    if hrv_daemon_wasm_path:
        with open(hrv_daemon_wasm_path, "rb") as f:
            hrv_wasm = f.read()
        if len(hrv_wasm) < 8 or hrv_wasm[:4] != b"\x00asm":
            raise ValueError(f"Invalid WASM module (missing \\x00asm header): {hrv_daemon_wasm_path}")
        root.set_file("hrv_daemon.wasm", hrv_wasm, executable=False)
        notes.append(f"  + Embedded HRV daemon: /quickapp/hrv_daemon.wasm ({len(hrv_wasm):,} B)")

    if canopus_supervisor_path:
        with open(canopus_supervisor_path, "rb") as f:
            sup_data = f.read()
        if len(sup_data) < 52 or sup_data[:4] != b"\x7fELF":
            raise ValueError(f"Invalid ELF module (missing \\x7fELF header): {canopus_supervisor_path}")
        root.set_file("canopus_supervisor.elf", sup_data, executable=False)
        notes.append(f"  + Embedded Canopus Supervisor: /quickapp/canopus_supervisor.elf ({len(sup_data):,} B)")

        if canopus_icon_path:
            with open(canopus_icon_path, "rb") as f:
                icon_data = f.read()
            if len(icon_data) < 12 or icon_data[0] != 0x19:
                raise ValueError(f"Invalid LVGL v9 image header (magic != 0x19): {canopus_icon_path}")
            root.set_file("manager_icon.bin", icon_data, executable=False)
            notes.append(f"  + Embedded Canopus icon: /quickapp/manager_icon.bin ({len(icon_data):,} B)")

        if canopus_i18n_path:
            with open(canopus_i18n_path, "rb") as f:
                i18n_data = f.read()
            if len(i18n_data) < 12 or i18n_data[:4] != b"CI18":
                raise ValueError(f"Invalid Canopus i18n pack header (magic != CI18): {canopus_i18n_path}")
            root.set_file("canopus_i18n.bin", i18n_data, executable=False)
            notes.append(f"  + Embedded Canopus i18n pack: /quickapp/canopus_i18n.bin ({len(i18n_data):,} B)")

        if canopus_init_wasm_path:
            with open(canopus_init_wasm_path, "rb") as f:
                init_wasm = f.read()
            if len(init_wasm) < 8 or init_wasm[:4] != b"\x00asm":
                raise ValueError(f"Invalid WASM module (missing \\x00asm header): {canopus_init_wasm_path}")
            root.set_file("cpc_boot_init.wasm", init_wasm, executable=False)
            notes.append(f"  + Embedded Canopus boot init: /quickapp/cpc_boot_init.wasm ({len(init_wasm):,} B)")

    if ui_boost_wasm_path or hrv_daemon_wasm_path or canopus_supervisor_path:
        if hrv_daemon_wasm_path or canopus_supervisor_path:
            rev_inputs: List[Tuple[str, bytes]] = []
            for name in (
                "ui_boost.wasm",
                "hrv_daemon.wasm",
                "canopus_supervisor.elf",
                "manager_icon.bin",
                "canopus_i18n.bin",
                "cpc_boot_init.wasm",
                "canopus_store_bridge.wasm",
            ):
                f_entry = root.get_file(name)
                if f_entry is not None:
                    rev_inputs.append((name, f_entry.data))
            rom_rev = compute_rom_rev(rev_inputs)
            root.set_file(".rom_rev", rom_rev, executable=False)
            notes.append(
                f"  + Embedded ROMFS revision stamp: /quickapp/.rom_rev ({rom_rev.decode().strip()})"
            )

        u_sh = _build_u_sh(
            has_ui_boost=bool(ui_boost_wasm_path),
            has_canopus=bool(canopus_supervisor_path),
            has_canopus_icon=bool(canopus_icon_path),
            has_canopus_init=bool(canopus_init_wasm_path),
            has_canopus_i18n=bool(canopus_i18n_path),
            has_hrv_daemon=bool(hrv_daemon_wasm_path),
        )
        root.set_file("u.sh", u_sh, executable=True)
        notes.append(f"  + Generated /quickapp/u.sh ({len(u_sh)} B)")

    if fw_tag and fw_tag.strip():
        tag_clean = fw_tag.strip()
        var_clean = fw_variant.strip() if fw_variant and fw_variant.strip() else None
        ver_bytes = format_fw_version(tag_clean, var_clean)
        root.set_file(".fw_version", ver_bytes, executable=False)
        desc = f"{tag_clean} ({var_clean})" if var_clean else tag_clean
        notes.append(f"  + Embedded firmware version stamp: /quickapp/.fw_version ({desc})")

    # 6. Update rpk_info.json
    new_info = {"appList": app_list}
    info_bytes = (json.dumps(new_info, indent=4, ensure_ascii=False) + "\n").encode("utf-8")
    root.set_file("rpk_info.json", info_bytes, executable=True)

    # 7. Build and verify ROMFS
    out_bytes = build_romfs(vol_name, root)
    verify_quickapp_romfs(out_bytes)
    return out_bytes, notes


def verify_output_zip(in_zip: str, out_zip: str) -> None:
    with zipfile.ZipFile(in_zip, "r") as zin, zipfile.ZipFile(out_zip, "r") as zout:
        in_names = sorted(zin.namelist())
        out_names = sorted(zout.namelist())
        if in_names != out_names:
            raise ValueError("ZIP member list mismatch after patching")
        for name in in_names:
            if name == "vela_quickapp.bin":
                continue
            if zin.read(name) != zout.read(name):
                raise ValueError(f"Unrelated ZIP member modified: {name}")


def extract_romfs_to_dir(qa_bytes: bytes, dest_dir: str) -> int:
    _, root, _ = parse_romfs(qa_bytes, verify_checksums=True)
    count = 0

    def dump(d: RomfsDir, base: str) -> None:
        nonlocal count
        os.makedirs(base, exist_ok=True)
        root_real = os.path.realpath(dest_dir)
        for e in d.entries:
            if not e.name or e.name in (".", "..") or "/" in e.name or "\\" in e.name:
                raise ValueError(f"Unsafe ROMFS entry name: {e.name!r}")
            path = os.path.join(base, e.name)
            if os.path.commonpath([root_real, os.path.realpath(path)]) != root_real:
                raise ValueError(f"ROMFS entry escapes dest_dir: {e.name!r}")
            if isinstance(e, RomfsDir):
                dump(e, path)
            else:
                with open(path, "wb") as f:
                    f.write(e.data)
                count += 1

    dump(root, dest_dir)
    return count


def main(argv: Optional[List[str]] = None) -> int:
    p = argparse.ArgumentParser(
        description="Debloat and inject custom QuickApps (.rpk) into o65m vela_quickapp.bin or OTA firmware zip."
    )
    p.add_argument("input", help="Path to stock/modded firmware .zip OR standalone vela_quickapp.bin")
    p.add_argument("-o", "--output", help="Output .zip (if input is .zip) or .bin (if input is .bin)")
    p.add_argument("--list", action="store_true", help="List QuickApps inside vela_quickapp.bin and exit")
    p.add_argument("--extract", metavar="DIR", help="Extract all files from vela_quickapp.bin to DIR and exit")
    p.add_argument("--debloat", action="store_true", help="Remove bloat mini-games/media apps + orphaned RPKs")
    p.add_argument(
        "--debloat-aggressive",
        action="store_true",
        help="Remove all stock QuickApps except Calculator (plus --keep / --inject)",
    )
    p.add_argument("--remove", action="append", default=[], help="Remove package name or .rpk filename (repeatable)")
    p.add_argument("--keep", action="append", default=[], help="Keep package name or .rpk filename (overrides debloat)")
    p.add_argument("--inject", action="append", default=[], help="Inject custom .rpk into /quickapp (repeatable)")
    p.add_argument("--inject-ui-boost", metavar="WASM", help="Embed ui_boost.wasm + launcher u.sh into /quickapp")
    p.add_argument("--inject-hrv-daemon", metavar="WASM", help="Embed hrv_daemon.wasm into /quickapp and auto-launch via /quickapp/u.sh")
    p.add_argument(
        "--inject-canopus-supervisor",
        metavar="ELF",
        help="Embed canopus_supervisor.elf into /quickapp and auto-load via /quickapp/u.sh",
    )
    p.add_argument("--inject-canopus-icon", metavar="BIN", help="Embed manager_icon.bin into /quickapp")
    p.add_argument("--inject-canopus-i18n", metavar="BIN", help="Embed canopus_i18n.bin into /quickapp")
    p.add_argument("--inject-canopus-init", metavar="WASM", help="Embed cpc_boot_init.wasm into /quickapp")
    p.add_argument("--fw-tag", metavar="TAG", help="Embed firmware release tag stamp into /quickapp/.fw_version")
    p.add_argument("--fw-variant", metavar="VARIANT", help="Optional firmware variant for /quickapp/.fw_version")
    p.add_argument("--no-prune-orphans", action="store_true", help="Keep orphaned .rpk files not in rpk_info.json")
    p.add_argument("--dry-run", action="store_true", help="Build and verify in memory without writing output")
    args = p.parse_args(argv)

    is_zip = zipfile.is_zipfile(args.input)
    if is_zip:
        with zipfile.ZipFile(args.input, "r") as zin:
            if "vela_quickapp.bin" not in zin.namelist():
                print("ERROR: vela_quickapp.bin not found in zip", file=sys.stderr)
                return 1
            qa_bytes = zin.read("vela_quickapp.bin")
    else:
        with open(args.input, "rb") as f:
            qa_bytes = f.read()

    if args.list:
        vol_name, root, stats = parse_romfs(qa_bytes, verify_checksums=True)
        info = load_rpk_info(root)
        active = {a["fileName"]: a for a in info.get("appList", [])}
        print(f"Volume: {vol_name!r} | Image: {len(qa_bytes):,} B | Files: {stats['files']} | Active apps: {len(active)}")
        for e in root.entries:
            if isinstance(e, RomfsFile) and e.name.endswith(".rpk"):
                meta = active.get(e.name)
                if meta:
                    print(f"  [ACTIVE] {meta['package']:38s} v{meta['versionName']:8s} ({len(e.data):>9,} B)  {e.name}")
                else:
                    print(f"  [ORPHAN] {'(not in rpk_info.json)':38s} {'':9s} ({len(e.data):>9,} B)  {e.name}")
        return 0

    if args.extract:
        n = extract_romfs_to_dir(qa_bytes, args.extract)
        print(f"Extracted {n} files from vela_quickapp.bin -> {args.extract}")
        return 0

    if not (
        args.debloat
        or args.debloat_aggressive
        or args.remove
        or args.inject
        or args.inject_ui_boost
        or args.inject_hrv_daemon
        or args.inject_canopus_supervisor
        or args.fw_tag
        or not args.no_prune_orphans
    ):
        p.error("No modification specified")

    if not args.dry_run and not args.output:
        p.error("-o/--output is required unless --dry-run, --list, or --extract is used")

    if args.output and os.path.abspath(args.input) == os.path.abspath(args.output):
        p.error("Refusing to overwrite input file in place; choose a different -o path")

    new_qa, notes = transform_quickapp_romfs(
        qa_bytes,
        debloat=args.debloat,
        debloat_aggressive=args.debloat_aggressive,
        remove_targets=args.remove,
        keep_targets=args.keep,
        inject_paths=args.inject,
        ui_boost_wasm_path=args.inject_ui_boost,
        hrv_daemon_wasm_path=args.inject_hrv_daemon,
        canopus_supervisor_path=args.inject_canopus_supervisor,
        canopus_icon_path=args.inject_canopus_icon,
        canopus_i18n_path=args.inject_canopus_i18n,
        canopus_init_wasm_path=args.inject_canopus_init,
        fw_tag=args.fw_tag,
        fw_variant=args.fw_variant,
        prune_orphans=not args.no_prune_orphans,
    )
    summary = verify_quickapp_romfs(new_qa)
    saved = len(qa_bytes) - len(new_qa)

    print(f"Input:  {args.input}")
    print(f"Stock vela_quickapp.bin:   {len(qa_bytes):,} B (sha256={hashlib.sha256(qa_bytes).hexdigest()[:16]}...)")
    print("Changes:")
    for n in notes:
        print(n)
    print(
        f"Patched vela_quickapp.bin: {len(new_qa):,} B (saved {saved:,} B / {saved / 1024 / 1024:.2f} MB, "
        f"active apps={summary['app_count']}, sha256={hashlib.sha256(new_qa).hexdigest()[:16]}...)"
    )

    if args.dry_run:
        print("Dry-run verified OK. No output written.")
        return 0

    out_dir = os.path.dirname(os.path.abspath(args.output))
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)
    tmp_out = args.output + ".tmp"
    try:
        if is_zip:
            with zipfile.ZipFile(args.input, "r") as zin, zipfile.ZipFile(
                tmp_out, "w", compression=zipfile.ZIP_DEFLATED
            ) as zout:
                for info_item in zin.infolist():
                    if info_item.filename == "vela_quickapp.bin":
                        zout.writestr("vela_quickapp.bin", new_qa)
                    else:
                        zout.writestr(info_item.filename, zin.read(info_item.filename))
            os.replace(tmp_out, args.output)
            verify_output_zip(args.input, args.output)
            print(f"Output: {args.output} (verified: ONLY vela_quickapp.bin changed, 32 other files byte-identical)")
        else:
            with open(tmp_out, "wb") as f:
                f.write(new_qa)
            os.replace(tmp_out, args.output)
            print(f"Output: {args.output} (verified ROMFS image)")
    finally:
        if os.path.exists(tmp_out):
            os.remove(tmp_out)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
