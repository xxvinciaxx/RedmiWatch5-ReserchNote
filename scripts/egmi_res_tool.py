#!/usr/bin/env python3
"""
egmi_res_tool.py — Reverse-engineered parser, unpacker, LVGL v9 I8/RLE codec,
and in-place icon patcher for REDMI Watch 5 eSIM (`o65m`, FW 3.110.078)
`EGMI` `.res` containers inside `vela_app.bin`.

Binary format verified directly from `vela_ap.bin` (`_app_res_list_info_get`
at 0x58c652 and `_app_img_info_get` at 0x58c23c):
  Header (16 bytes, little-endian):
    0x00: char[4]  magic          = b"EGMI" (0x494d4745)
    0x04: uint32_t app_name_hash  = bkdr1313(app_stem)  (no file CRC!)
    0x08: uint32_t img_num        (max 10000)
    0x0C: uint32_t reserved       = 0
  Index table (img_num * 12 bytes, sorted ascending by img_hash for bsearch):
    uint32_t img_hash  = bkdr1313(filename)  (e.g. "launcher.bin" -> 0xe52647b9)
    uint32_t offset    (byte offset from start of .res file)
    uint32_t size      (byte length of payload)
  Payloads:
    LVGL v9 binary images (`magic=0x19`, `cf=10` I8, `flags=0x0000` raw or
    `flags=0x0008` LV_IMAGE_COMPRESS_RLE with 12-byte compressed header and
    1 trailing zero byte in the decompressed buffer).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
import zipfile
from pathlib import Path
from typing import Dict, List, Optional, Tuple

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from patch_quickapp_romfs import (  # noqa: E402
    DATA_ALIGN,
    IMAGE_PAD_ALIGN,
    RomfsDir,
    RomfsFile,
    build_romfs,
    parse_romfs,
)

EGMI_MAGIC = b"EGMI"
LVGL_V9_MAGIC = 0x19
LV_COLOR_FORMAT_I8 = 10
LV_IMAGE_FLAGS_COMPRESSED = 0x0008
LV_IMAGE_COMPRESS_RLE = 1

O65M_STOCK_APP_MAX_SIZE = 97_461_248  # 0x5CF2800 (stock vela_app.bin)
HOT_UI_UNCOMPRESS_RES = ("launcher.res", "notifications.res", "home.res")
HOT_UI_MAX_DIM = 96

# HyperOS 4-style full widget & hot-UI zero-CPU-decompression set (requires ~16.4 MB
# RomFS headroom, e.g. via `--externalize-res breath.res` which frees 19.66 MB).
WIDGET_UNCOMPRESS_FULL_RES = (
    "notifications.res",
    "home.res",
    "launcher.res",
    "weather.res",
    "control_center.res",
    "heartrate.res",
    "sleep.res",
    "calendar.res",
    "sport_widgets.res",
    "media.res",
    "common.res",
)
WIDGET_UNCOMPRESS_PARTIAL_RES = (
    ("activities.res", 320),
)

# Exact 1-to-1 mapping: o65m launcher.res filename -> grasslte vela_app.bin dir
LAUNCHER_RES_ICON_MAP: Dict[str, str] = {
    "alarm.bin": "alarm",
    "alipay.bin": "alipay",
    "calendar.bin": "calendar",
    "camera.bin": "remote_camera",
    "compass.bin": "compass",
    "debug.bin": "debug",
    "findphone.bin": "find_phone",
    "flashlight.bin": "flashlight",
    "heartrate.bin": "heartrate",
    "interconnect.bin": "interconnect",
    "mihome.bin": "mijia",
    "music.bin": "media",
    "oxygen.bin": "oxygen",
    "phone.bin": "phone",
    "pressure.bin": "pressure",
    "recorder.bin": "recorder",
    "sleep.bin": "sleep",
    "sms.bin": "esimsms",
    "sport.bin": "sports",
    "sport_lesson.bin": "sports_course",
    "sport_record.bin": "sports_record",
    "sport_status.bin": "sports_training",
    "stopwatch.bin": "chronograph",
    "timer.bin": "timer",
    "todolist.bin": "todolist",
    # Do not map "vitality.bin" (Vitality / 元气值) to "activities" (3-ring Activity icon in activities.res)
    "weather.bin": "weather",
    "wechatpay.bin": "wxpay",
    "womenhealth.bin": "womenhealth",
    "xiaoai.bin": "voice_aivs",
}

# Exact 1-to-1 mapping: o65m <app>.res (entry "launcher.bin") -> grasslte dir
APP_RES_LAUNCHER_MAP: Dict[str, str] = {
    "activities.res": "activities",
    "alarm.res": "alarm",
    "alipay.res": "alipay",
    "calendar.res": "calendar",
    "chronograph.res": "chronograph",
    "compass.res": "compass",
    "debug.res": "debug",
    "esimsms.res": "esimsms",
    "interconnect.res": "interconnect",
    "lua.res": "lua",
    "media.res": "media",
    "mijia.res": "mijia",
    "perpetual_calendar.res": "perpetual_calendar",
    "phone.res": "phone",
    "pressure.res": "pressure",
    "sport_course.res": "sports_course",
    "sport_record.res": "sports_record",
    "sports.res": "sports",
    "todolist.res": "todolist",
    "womenhealth.res": "womenhealth",
    "wxpay.res": "wxpay",
}


def bkdr1313(s: str) -> int:
    """Exact string hash from o65m `vela_ap.bin` (`mla r1, #0x521, r1, ch`)."""
    h = 0
    for b in s.encode("utf-8"):
        h = (h * 1313 + b) & 0xFFFFFFFF
    return h


LAUNCHER_BIN_HASH = bkdr1313("launcher.bin")  # 0xe52647b9

# Actively iterated .res packs placed at the tail of vela_app.bin ROMFS so that
# tweaking them never shifts the byte offsets of earlier finalized .res packs,
# enabling tiny (< 4 MiB) in-place DDELTA50 resource updates inside *_code_slim.zip.
MUTABLE_TAIL_RES_FILES: Tuple[str, ...] = (
    "breath.res",
    "sleep.res",
    "heartrate.res",
    "oxygen.res",
    "pressure.res",
)


def reorder_romfs_for_delta(root: RomfsDir) -> None:
    """Keep finalized files at the front and place MUTABLE_TAIL_RES_FILES at the tail."""
    tail_rank = {name: idx for idx, name in enumerate(MUTABLE_TAIL_RES_FILES)}
    front = [e for e in root.entries if e.name not in tail_rank]
    tail = sorted((e for e in root.entries if e.name in tail_rank), key=lambda e: tail_rank[e.name])
    root.entries = front + tail


# ---------------------------------------------------------------------------
# EGMI .res container codec
# ---------------------------------------------------------------------------

def parse_egmi_res(data: bytes) -> Tuple[int, Dict[int, bytes]]:
    """Parse an EGMI .res file -> (app_name_hash, {img_hash: payload_bytes})."""
    if len(data) < 16 or data[:4] != EGMI_MAGIC:
        raise ValueError("Invalid EGMI magic (expected b'EGMI')")
    _, app_hash, count, _ = struct.unpack_from("<4sIII", data, 0)
    if len(data) < 16 + count * 12:
        raise ValueError(f"Truncated EGMI index table (count={count}, len={len(data)})")
    entries: Dict[int, bytes] = {}
    for i in range(count):
        img_hash, off, sz = struct.unpack_from("<III", data, 16 + i * 12)
        if off + sz > len(data):
            raise ValueError(f"EGMI entry {i} out of bounds: off={off}, sz={sz}, len={len(data)}")
        entries[img_hash] = data[off : off + sz]
    return app_hash, entries


def build_egmi_res(app_hash: int, entries: Dict[int, bytes], *, deduplicate: bool = False) -> bytes:
    """Serialize {img_hash: payload_bytes} into an EGMI .res file (sorted by hash).

    Only consolidated animations opt into shared payload slices. Keep all
    other packs byte-compatible with v1.6.4 to avoid shifting later RomFS
    files and inflating the position-based OTA delta.
    """
    sorted_items = sorted(entries.items(), key=lambda kv: kv[0])
    count = len(sorted_items)
    cur_off = 16 + count * 12

    index_rows: List[Tuple[int, int, int]] = []
    unique_payloads: List[bytes] = []
    payload_offsets: Dict[bytes, int] = {}
    for img_hash, payload in sorted_items:
        off = payload_offsets.get(payload) if deduplicate else None
        if off is None:
            off = cur_off
            if deduplicate:
                payload_offsets[payload] = off
            unique_payloads.append(payload)
            cur_off += len(payload)
        index_rows.append((img_hash & 0xFFFFFFFF, off, len(payload)))

    out = bytearray()
    out.extend(struct.pack("<4sIII", EGMI_MAGIC, app_hash & 0xFFFFFFFF, count, 0))
    for img_hash, off, sz in index_rows:
        out.extend(struct.pack("<III", img_hash, off, sz))
    for payload in unique_payloads:
        out.extend(payload)
    return bytes(out)


# ---------------------------------------------------------------------------
# LVGL v9 I8 (cf=10) + RLE (flags=0x0008) codec
# ---------------------------------------------------------------------------

def lv_rle_decompress(data: bytes, blk_size: int = 1) -> bytes:
    out = bytearray()
    i = 0
    n = len(data)
    while i < n:
        ctrl = data[i]
        i += 1
        if ctrl & 0x80:
            cnt = ctrl & 0x7F
            out.extend(data[i : i + cnt * blk_size])
            i += cnt * blk_size
        else:
            cnt = ctrl
            out.extend(data[i : i + blk_size] * cnt)
            i += blk_size
    return bytes(out)


def lv_rle_compress(raw: bytes) -> bytes:
    """Byte-wise LVGL v9 `lv_rle` encoder (blk_size=1)."""
    out = bytearray()
    n = len(raw)
    i = 0
    while i < n:
        # Check run length of identical bytes (worthwhile when >= 3)
        run = 1
        while i + run < n and raw[i + run] == raw[i] and run < 127:
            run += 1
        if run >= 3:
            out.append(run)
            out.append(raw[i])
            i += run
        else:
            lit_start = i
            lit_len = 0
            while i < n and lit_len < 127:
                # Stop literal run if a >=3 repeat run starts here
                if i + 2 < n and raw[i] == raw[i + 1] == raw[i + 2]:
                    break
                i += 1
                lit_len += 1
            out.append(0x80 | lit_len)
            out.extend(raw[lit_start : lit_start + lit_len])
    return bytes(out)


def decode_lvgl_v9_i8_any(data: bytes) -> Tuple[int, int, bytes, int]:
    """Decode LVGL v9 cf=10 (raw flags=0 or RLE flags=8) -> (w, h, rgba, flags)."""
    if len(data) < 12:
        raise ValueError("Data too short for LVGL v9 header")
    magic, cf, flags, w, h, stride, _ = struct.unpack_from("<BBHHHHH", data, 0)
    if magic != LVGL_V9_MAGIC or cf != LV_COLOR_FORMAT_I8:
        raise ValueError(f"Unsupported LVGL header: magic=0x{magic:02x} cf={cf} flags=0x{flags:04x}")

    if flags == 0:
        body = data[12:]
    elif flags == LV_IMAGE_FLAGS_COMPRESSED:
        method_word, comp_sz, decomp_sz = struct.unpack_from("<III", data, 12)
        if (method_word & 0xF) != LV_IMAGE_COMPRESS_RLE:
            raise ValueError(f"Unsupported LVGL compression method: {method_word & 0xF}")
        body = lv_rle_decompress(data[24 : 24 + comp_sz], blk_size=1)
        if len(body) != decomp_sz:
            raise ValueError(f"RLE decompressed len {len(body)} != header {decomp_sz}")
    else:
        raise ValueError(f"Unsupported LVGL flags: 0x{flags:04x}")

    if len(body) < 1024 + stride * h:
        raise ValueError(f"Truncated I8 body: {len(body)} < {1024 + stride * h}")

    palette: List[Tuple[int, int, int, int]] = []
    for i in range(256):
        b, g, r, a = struct.unpack_from("<BBBB", body, i * 4)
        palette.append((r, g, b, a))

    rgba = bytearray(w * h * 4)
    dst = 0
    for y in range(h):
        row = 1024 + y * stride
        for x in range(w):
            r, g, b, a = palette[body[row + x]]
            rgba[dst] = r
            rgba[dst + 1] = g
            rgba[dst + 2] = b
            rgba[dst + 3] = a
            dst += 4
    return w, h, bytes(rgba), flags


def encode_lvgl_v9_i8(img: "Image.Image", compress: bool = True) -> bytes:
    """Quantize RGBA PIL Image to 256-color BGRA palette + LVGL v9 cf=10 (RLE or raw)."""
    from PIL import Image

    rgba_img = img.convert("RGBA")
    w, h = rgba_img.size
    # FASTOCTREE supports full 32-bit RGBA quantization (preserving alpha cleanly)
    q = rgba_img.quantize(colors=256, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE)
    raw_pal = q.getpalette(rawmode="RGBA") or []
    # Pad palette to 256 * 4 bytes (RGBA) -> convert to BGRA
    pal_bgra = bytearray(1024)
    n_colors = min(256, len(raw_pal) // 4)
    for i in range(n_colors):
        r, g, b, a = raw_pal[i * 4 : i * 4 + 4]
        pal_bgra[i * 4 + 0] = b
        pal_bgra[i * 4 + 1] = g
        pal_bgra[i * 4 + 2] = r
        pal_bgra[i * 4 + 3] = a

    indices = q.tobytes()
    assert len(indices) == w * h
    raw_body = bytes(pal_bgra) + indices

    if not compress:
        hdr = struct.pack("<BBHHHHH", LVGL_V9_MAGIC, LV_COLOR_FORMAT_I8, 0, w, h, w, 0)
        return hdr + raw_body

    # Match Xiaomi's LVGL v9 RLE convention: +1 trailing zero byte in decompressed stream
    raw_with_sentinel = raw_body + b"\x00"
    comp = lv_rle_compress(raw_with_sentinel)
    hdr = struct.pack(
        "<BBHHHHH",
        LVGL_V9_MAGIC,
        LV_COLOR_FORMAT_I8,
        LV_IMAGE_FLAGS_COMPRESSED,
        w,
        h,
        w,
        0,
    )
    comp_hdr = struct.pack("<III", LV_IMAGE_COMPRESS_RLE, len(comp), len(raw_with_sentinel))
    return hdr + comp_hdr + comp


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def load_bin(source: Path, member_name: str) -> bytes:
    if source.is_file():
        if source.name == member_name:
            return source.read_bytes()
        if zipfile.is_zipfile(source):
            with zipfile.ZipFile(source, "r") as zf:
                for info in zf.infolist():
                    if Path(info.filename).name == member_name:
                        return zf.read(info.filename)
            raise FileNotFoundError(f"{member_name!r} not found in {source}")
        return source.read_bytes()
    candidate = source / member_name
    if candidate.is_file():
        return candidate.read_bytes()
    raise FileNotFoundError(f"{candidate} not found")


def load_grasslte_icons(grasslte_src: Path) -> Dict[str, "Image.Image"]:
    from PIL import Image

    raw = load_bin(grasslte_src, "vela_app.bin")
    _, root, _ = parse_romfs(raw, verify_checksums=False)
    icons: Dict[str, Image.Image] = {}

    def walk(d: RomfsDir, prefix: str = "") -> None:
        for e in d.entries:
            p = f"{prefix}/{e.name}" if prefix else e.name
            if isinstance(e, RomfsDir):
                walk(e, p)
            elif e.name == "launcher.bin":
                key = prefix.replace("/", "_")
                w, h, rgba, _ = decode_lvgl_v9_i8_any(e.data)
                icons[key] = Image.frombytes("RGBA", (w, h), rgba)

    walk(root)
    return icons


# ---------------------------------------------------------------------------
# Subcommands
# ---------------------------------------------------------------------------

def cmd_inspect(args: argparse.Namespace) -> int:
    data = args.res_file.read_bytes()
    app_hash, entries = parse_egmi_res(data)
    stem = args.res_file.stem
    print(
        f"{args.res_file.name}: {len(data):,} B, app_hash=0x{app_hash:08x} "
        f"(bkdr1313({stem!r})=0x{bkdr1313(stem):08x}), entries={len(entries)}"
    )
    for idx, (h, payload) in enumerate(sorted(entries.items())):
        if len(payload) >= 12 and payload[0] == LVGL_V9_MAGIC:
            _, cf, flags, w, ht, stride, _ = struct.unpack_from("<BBHHHHH", payload, 0)
            tag = " [launcher.bin]" if h == LAUNCHER_BIN_HASH else ""
            print(f"  [{idx:3d}] 0x{h:08x} {len(payload):7d} B  cf={cf} flags=0x{flags:04x} {w}x{ht}{tag}")
        else:
            print(f"  [{idx:3d}] 0x{h:08x} {len(payload):7d} B  (non-LVGL)")
    return 0


def cmd_unpack(args: argparse.Namespace) -> int:
    from PIL import Image

    data = args.res_file.read_bytes()
    _, entries = parse_egmi_res(data)
    args.out_dir.mkdir(parents=True, exist_ok=True)
    decoded = 0
    for h, payload in sorted(entries.items()):
        base = "launcher" if h == LAUNCHER_BIN_HASH else f"0x{h:08x}"
        (args.out_dir / f"{base}.bin").write_bytes(payload)
        try:
            w, h_px, rgba, _ = decode_lvgl_v9_i8_any(payload)
            Image.frombytes("RGBA", (w, h_px), rgba).save(args.out_dir / f"{base}.png")
            decoded += 1
        except Exception:
            pass
    print(f"Unpacked {len(entries)} entries ({decoded} decoded to PNG) -> {args.out_dir}")
    return 0



def uncompress_hot_ui_res(
    o_root: RomfsDir,
    res_names: Tuple[str, ...] = HOT_UI_UNCOMPRESS_RES,
    max_dim: int = HOT_UI_MAX_DIM,
) -> Tuple[int, int]:
    """Convert <=max_dim RLE-compressed cf=10 icons in hot UI .res files to
    HyperOS 4-style uncompressed cf=10 flags=0x0000 for zero-CPU-decompression rendering.
    Returns (converted_count, byte_delta).
    """
    converted = 0
    byte_delta = 0
    for res_name in res_names:
        rf = o_root.get_file(res_name)
        if rf is None:
            continue
        app_hash, entries = parse_egmi_res(rf.data)
        changed = False
        for img_hash, payload in list(entries.items()):
            if len(payload) < 24 or payload[0] != LVGL_V9_MAGIC:
                continue
            _, cf, flags, w, ht, stride, _ = struct.unpack_from("<BBHHHHH", payload, 0)
            if cf == LV_COLOR_FORMAT_I8 and flags == LV_IMAGE_FLAGS_COMPRESSED and w <= max_dim and ht <= max_dim:
                method_word, comp_sz, decomp_sz = struct.unpack_from("<III", payload, 12)
                if (method_word & 0xF) != LV_IMAGE_COMPRESS_RLE:
                    continue
                body = lv_rle_decompress(payload[24 : 24 + comp_sz], blk_size=1)
                raw_len = 1024 + stride * ht
                if len(body) < raw_len:
                    continue
                raw_hdr = struct.pack("<BBHHHHH", LVGL_V9_MAGIC, LV_COLOR_FORMAT_I8, 0, w, ht, stride, 0)
                new_payload = raw_hdr + body[:raw_len]
                # Verify round-trip decode
                rw, rh, _, rflags = decode_lvgl_v9_i8_any(new_payload)
                assert (rw, rh, rflags) == (w, ht, 0)
                byte_delta += len(new_payload) - len(payload)
                entries[img_hash] = new_payload
                converted += 1
                changed = True
        if changed:
            o_root.set_file(res_name, build_egmi_res(app_hash, entries), executable=rf.executable)
    return converted, byte_delta


def _crop_lvgl_v9_i8_rle_center(pay: bytes, dst_w: int, dst_h: int) -> bytes:
    """Losslessly center-crop an LVGL v9 cf=10 (I8) image to (dst_w, dst_h) and RLE-encode."""
    if len(pay) < 12:
        raise ValueError("Truncated LVGL v9 image header")
    magic, cf, flags, src_w, src_h, src_stride, _ = struct.unpack_from("<BBHHHHH", pay, 0)
    if magic != LVGL_V9_MAGIC or cf != LV_COLOR_FORMAT_I8:
        raise ValueError(f"Unsupported LVGL image format magic=0x{magic:02x} cf={cf}")
    if src_stride < src_w or min(dst_w, dst_h) <= 0:
        raise ValueError("Invalid I8 stride or crop dimensions")
    if dst_w > src_w or dst_h > src_h:
        raise ValueError(f"Cannot crop {src_w}x{src_h} to larger {dst_w}x{dst_h}")

    raw_len = 1024 + src_stride * src_h
    if flags == 0:
        body = pay[12 : 12 + raw_len]
    elif flags == LV_IMAGE_FLAGS_COMPRESSED:
        if len(pay) < 24:
            raise ValueError("Truncated RLE header")
        method_word, comp_sz, decomp_sz = struct.unpack_from("<III", pay, 12)
        if comp_sz > len(pay) - 24 or decomp_sz not in (raw_len, raw_len + 1):
            raise ValueError("Invalid RLE frame size")
        if (method_word & 0xF) != LV_IMAGE_COMPRESS_RLE:
            raise ValueError(f"Unsupported compression method {method_word & 0xF}")
        body = lv_rle_decompress(pay[24 : 24 + comp_sz], blk_size=1)
        if len(body) != decomp_sz:
            raise ValueError("Truncated RLE frame")
    else:
        raise ValueError(f"Unsupported LVGL image flags=0x{flags:x}")

    if len(body) < raw_len:
        raise ValueError("Truncated I8 frame")
    palette = body[:1024]
    pixels = body[1024:]
    x0 = (src_w - dst_w) // 2
    y0 = (src_h - dst_h) // 2
    cropped = bytearray(palette)
    for row in range(dst_h):
        row_off = (y0 + row) * src_stride + x0
        cropped.extend(pixels[row_off : row_off + dst_w])

    comp = lv_rle_compress(bytes(cropped) + b"\x00")
    hdr = struct.pack(
        "<BBHHHHHIII",
        LVGL_V9_MAGIC,
        LV_COLOR_FORMAT_I8,
        LV_IMAGE_FLAGS_COMPRESSED,
        dst_w,
        dst_h,
        dst_w,
        0,
        LV_IMAGE_COMPRESS_RLE,
        len(comp),
        len(cropped) + 1,
    )
    return hdr + comp


def consolidate_breath_os4_anim(o_root: RomfsDir) -> Tuple[int, int]:
    """Replace legacy OS 3 368x438 breath mode sequences (510 frames, ~17.1 MiB)
    with a single deduplicated 37-frame HyperOS 4 inhale/exhale cycle derived
    losslessly from `prepare/prepare_30..66.bin`.

    Returns `(replaced_frame_count, saved_bytes)`.
    """
    rf = o_root.get_file("breath.res")
    if rf is None:
        return 0, 0
    old_size = len(rf.data)
    app_hash, entries = parse_egmi_res(rf.data)

    # prepare_66 is minimum contracted flower, prepare_30 is maximum expanded flower.
    # Build monotonic inhale curve [0..36]: prepare_66 -> prepare_30, cropped losslessly to 368x438.
    inhale_frames: List[bytes] = []
    for idx in range(66, 29, -1):
        h = bkdr1313(f"prepare/prepare_{idx}.bin")
        pay = entries.get(h)
        if pay is None:
            print(f"[APP_RES] Warning: breath.res missing prepare/prepare_{idx}.bin, skipping OS4 breath consolidation")
            return 0, 0
        inhale_frames.append(_crop_lvgl_v9_i8_rle_center(pay, 368, 438))

    n_src = len(inhale_frames)

    def _map_idx(slot: int, total: int, reverse: bool = False) -> int:
        if total <= 1:
            return (n_src - 1) if reverse else 0
        pos = (slot * (n_src - 1) + (total - 1) // 2) // (total - 1)
        return (n_src - 1 - pos) if reverse else pos

    sequences = [
        ("abdominal_inhale/abdominal_", 45, "inhale"),
        ("abdominal_exhale/abdominal_", 75, "exhale"),
        ("buzz_inhale/buzz_", 45, "inhale"),
        ("buzz_exhale/buzz_", 105, "exhale"),
        ("yogo_inhale/yogo_", 60, "inhale"),
        ("yogo_exhale/yogo_", 120, "exhale"),
        ("box_all/box_", 60, "cycle"),
    ]

    replaced = 0
    for prefix, count, mode in sequences:
        for i in range(count):
            h = bkdr1313(f"{prefix}{i}.bin")
            if h not in entries:
                continue
            if mode == "inhale":
                src_i = _map_idx(i, count, reverse=False)
            elif mode == "exhale":
                src_i = _map_idx(i, count, reverse=True)
            else:
                half = count // 2
                if i < half:
                    src_i = _map_idx(i, half, reverse=False)
                else:
                    src_i = _map_idx(i - half, count - half, reverse=True)
            entries[h] = inhale_frames[src_i]
            replaced += 1

    if replaced != sum(count for _, count, _ in sequences):
        raise ValueError(f"Incomplete breathing animation, found {replaced}/510 frame keys")

    rebuilt = build_egmi_res(app_hash, entries, deduplicate=True)
    o_root.set_file("breath.res", rebuilt, executable=rf.executable)
    return replaced, old_size - len(rebuilt)


def externalize_res_files(
    o_root: RomfsDir,
    res_names: List[str],
    export_dir: Optional[Path] = None,
) -> Tuple[int, int, List[Dict[str, object]]]:
    """Remove specified `.res` files from `o_root` to reclaim RomFS headroom,
    optionally exporting them alongside a `manifest.json` (size + SHA-256) for
    on-demand download to `/data/res/` via Canopus.
    """
    removed = 0
    saved_bytes = 0
    manifest: List[Dict[str, object]] = []
    if export_dir is not None:
        export_dir.mkdir(parents=True, exist_ok=True)
    for res_name in res_names:
        rf = o_root.get_file(res_name)
        if rf is None:
            print(f"[APP_RES] Warning: --externalize-res target {res_name!r} not found, skipping")
            continue
        raw = rf.data
        app_hash = struct.unpack_from("<I", raw, 4)[0] if len(raw) >= 16 and raw[:4] == EGMI_MAGIC else 0
        sha256 = hashlib.sha256(raw).hexdigest()
        if export_dir is not None:
            (export_dir / res_name).write_bytes(raw)
        o_root.remove_entry(res_name)
        removed += 1
        saved_bytes += len(raw)
        manifest.append(
            {
                "name": res_name,
                "app": Path(res_name).stem,
                "size": len(raw),
                "sha256": sha256,
                "app_hash": f"0x{app_hash:08x}",
            }
        )
    if export_dir is not None and manifest:
        (export_dir / "manifest.json").write_text(
            json.dumps({"version": 1, "target": "miwear.watch.o65m", "resources": manifest}, indent=2) + "\n",
            encoding="utf-8",
        )
    return removed, saved_bytes, manifest


def uncompress_widget_ui_res(o_root: RomfsDir) -> Tuple[int, int]:
    """Convert all RLE-I8 images in widget & hot-UI `.res` packs (plus <=320px
    cards/rings in `activities.res`) to uncompressed cf=10 flags=0x0000.
    """
    total_cnt, total_delta = uncompress_hot_ui_res(
        o_root, res_names=WIDGET_UNCOMPRESS_FULL_RES, max_dim=65535
    )
    for res_name, dim in WIDGET_UNCOMPRESS_PARTIAL_RES:
        cnt, delta = uncompress_hot_ui_res(o_root, res_names=(res_name,), max_dim=dim)
        total_cnt += cnt
        total_delta += delta
    return total_cnt, total_delta

def cmd_patch_icons(args: argparse.Namespace) -> int:
    from PIL import Image, ImageDraw

    os4_icons = load_grasslte_icons(args.grasslte)
    o65m_raw = load_bin(args.o65m, "vela_app.bin")
    vol_name, o_root, _ = parse_romfs(o65m_raw, verify_checksums=True)

    pairs_for_preview: List[Tuple[str, Image.Image, Image.Image]] = []
    replaced_launcher_res = 0
    replaced_app_res = 0

    # 1. Patch launcher.res (29 matching 96x96 grid icons)
    l_file = o_root.get_file("launcher.res")
    if l_file is None:
        raise FileNotFoundError("launcher.res missing in o65m vela_app.bin")
    l_app_hash, l_entries = parse_egmi_res(l_file.data)
    for o65m_name, os4_key in sorted(LAUNCHER_RES_ICON_MAP.items()):
        h = bkdr1313(o65m_name)
        if h not in l_entries or os4_key not in os4_icons:
            continue
        old_w, old_h, old_rgba, old_flags = decode_lvgl_v9_i8_any(l_entries[h])
        old_img = Image.frombytes("RGBA", (old_w, old_h), old_rgba)
        new_img = os4_icons[os4_key].resize((old_w, old_h), Image.Resampling.LANCZOS)
        new_payload = encode_lvgl_v9_i8(new_img, compress=(old_flags == LV_IMAGE_FLAGS_COMPRESSED))
        # Verify round-trip decode
        rw, rh, r_rgba, _ = decode_lvgl_v9_i8_any(new_payload)
        assert (rw, rh) == (old_w, old_h)
        l_entries[h] = new_payload
        replaced_launcher_res += 1
        pairs_for_preview.append((o65m_name[:-4], old_img, Image.frombytes("RGBA", (rw, rh), r_rgba)))

    o_root.set_file("launcher.res", build_egmi_res(l_app_hash, l_entries), executable=l_file.executable)

    # 2. Patch <app>.res (up to 21 matching launcher.bin entries, honoring --skip-app-res)
    skip_app_res = set(getattr(args, "skip_app_res", []) or [])
    for res_name, os4_key in sorted(APP_RES_LAUNCHER_MAP.items()):
        if res_name in skip_app_res:
            continue
        rf = o_root.get_file(res_name)
        if rf is None or os4_key not in os4_icons:
            continue
        app_hash, entries = parse_egmi_res(rf.data)
        if LAUNCHER_BIN_HASH not in entries:
            continue
        old_w, old_h, _, old_flags = decode_lvgl_v9_i8_any(entries[LAUNCHER_BIN_HASH])
        new_img = os4_icons[os4_key].resize((old_w, old_h), Image.Resampling.LANCZOS)
        new_payload = encode_lvgl_v9_i8(new_img, compress=(old_flags == LV_IMAGE_FLAGS_COMPRESSED))
        rw, rh, _, _ = decode_lvgl_v9_i8_any(new_payload)
        assert (rw, rh) == (old_w, old_h)
        entries[LAUNCHER_BIN_HASH] = new_payload
        o_root.set_file(res_name, build_egmi_res(app_hash, entries), executable=rf.executable)
        replaced_app_res += 1

    ext_cnt = 0
    ext_saved = 0
    if args.externalize_res:
        ext_cnt, ext_saved, _ = externalize_res_files(
            o_root, args.externalize_res, export_dir=args.export_external_dir
        )

    uncomp_cnt = 0
    breath_cnt = 0
    breath_saved = 0
    if args.consolidate_breath_os4:
        breath_cnt, breath_saved = consolidate_breath_os4_anim(o_root)
        if not breath_cnt:
            raise ValueError("Requested OS 4 breathing animation could not be built")
        if args.export_external_dir:
            # Older Lab installations still fetch this URL. Keep the original
            # RomFS tree intact and export a compatibility copy only for Pages.
            compat = RomfsDir("", entries=[o_root.get_file("breath.res")])
            externalize_res_files(compat, ["breath.res"], export_dir=args.export_external_dir)

    uncomp_delta = 0
    if args.uncompress_widgets:
        uncomp_cnt, uncomp_delta = uncompress_widget_ui_res(o_root)
    elif args.uncompress_hot_ui:
        uncomp_cnt, uncomp_delta = uncompress_hot_ui_res(o_root)

    reorder_romfs_for_delta(o_root)
    rebuilt = build_romfs(vol_name, o_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    if len(rebuilt) > O65M_STOCK_APP_MAX_SIZE:
        raise ValueError(
            f"Rebuilt vela_app.bin ({len(rebuilt):,} B) exceeds stock ceiling "
            f"({O65M_STOCK_APP_MAX_SIZE:,} B)"
        )

    v_vol, _, v_stats = parse_romfs(rebuilt, verify_checksums=True)
    if v_stats["unaligned_files"] != 0:
        raise ValueError(f"Rebuilt vela_app.bin has {v_stats['unaligned_files']} unaligned files")

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(rebuilt)
    sha = hashlib.sha256(rebuilt).hexdigest()[:12]
    delta = len(rebuilt) - len(o65m_raw)
    print(
        f"[APP_RES] Built {args.out} ({len(rebuilt):,} B / ceiling {O65M_STOCK_APP_MAX_SIZE:,} B, "
        f"delta={delta:+,} B, vol={v_vol!r}, launcher.res={replaced_launcher_res}, "
        f"<app>.res={replaced_app_res}, breath_os4={breath_cnt} (-{breath_saved:,} B), "
        f"externalized={ext_cnt} (-{ext_saved:,} B), "
        f"uncomp_ui={uncomp_cnt} ({uncomp_delta:+,} B), sha256={sha})"
    )

    # Render side-by-side Stock o65m vs Patched HyperOS 4 preview
    if args.preview:
        cols = 5
        rows = (len(pairs_for_preview) + cols - 1) // cols
        cell_w, cell_h = 236, 136
        sheet = Image.new("RGBA", (cols * cell_w + 16, rows * cell_h + 44), (18, 20, 26, 255))
        draw = ImageDraw.Draw(sheet)
        draw.text(
            (16, 12),
            f"o65m launcher.res In-Place Patch ({replaced_launcher_res} icons: Left = Stock 3.110.078 | Right = Patched HyperOS 4 RLE-I8)",
            fill=(235, 240, 248, 255),
        )
        for idx, (label, old_im, new_im) in enumerate(pairs_for_preview):
            r, c = divmod(idx, cols)
            x0 = 12 + c * cell_w
            y0 = 42 + r * cell_h
            sheet.alpha_composite(old_im, (x0, y0))
            draw.text((x0 + 102, y0 + 40), "->", fill=(140, 155, 175, 255))
            sheet.alpha_composite(new_im, (x0 + 122, y0))
            draw.text((x0 + 4, y0 + 102), label, fill=(200, 210, 224, 255))
        args.preview.parent.mkdir(parents=True, exist_ok=True)
        sheet.save(args.preview)
        print(f"[PREVIEW] Saved comparison sheet -> {args.preview}")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="o65m EGMI .res container & HyperOS 4 icon patcher.")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_ins = sub.add_parser("inspect", help="Inspect entries inside an EGMI .res file")
    p_ins.add_argument("res_file", type=Path)
    p_ins.set_defaults(func=cmd_inspect)

    p_unp = sub.add_parser("unpack", help="Unpack and decode all images in an EGMI .res file")
    p_unp.add_argument("res_file", type=Path)
    p_unp.add_argument("out_dir", type=Path)
    p_unp.set_defaults(func=cmd_unpack)

    p_pat = sub.add_parser("patch-icons", help="Patch o65m vela_app.bin with HyperOS 4 icons in-place")
    p_pat.add_argument("--o65m", type=Path, required=True, help="o65m vela_app.bin, directory, or 3.110.078.zip")
    p_pat.add_argument("--grasslte", type=Path, required=True, help="grasslte bins/ dir or mcu_res_ota.zip")
    p_pat.add_argument("--out", type=Path, required=True, help="Output patched vela_app.bin path")
    p_pat.add_argument("--preview", type=Path, help="Optional side-by-side comparison PNG path")
    p_pat.add_argument(
        "--uncompress-hot-ui",
        action="store_true",
        help="Convert <=96px RLE-I8 icons in launcher/notifications/home .res to uncompressed cf=10 flags=0",
    )
    p_pat.add_argument(
        "--uncompress-widgets",
        action="store_true",
        help="Convert all RLE-I8 widget & hot-UI .res packs (plus <=320px activities.res) to uncompressed cf=10 flags=0 (HyperOS 4 zero-CPU-decompression)",
    )
    p_pat.add_argument(
        "--consolidate-breath-os4",
        action="store_true",
        help="Replace legacy OS 3 368x438 breath mode sequences with a deduplicated 37-frame HyperOS 4 animation (~16.3 MiB saved)",
    )
    p_pat.add_argument(
        "--externalize-res",
        action="append",
        default=[],
        metavar="RES_NAME",
        help="Remove a cold .res file (e.g. breath.res) from vela_app.bin to free RomFS space for widget uncompression",
    )
    p_pat.add_argument(
        "--export-external-dir",
        type=Path,
        help="Export externalized .res files + manifest.json (SHA-256) to this directory for GitHub/Cloudflare hosting",
    )
    p_pat.add_argument(
        "--skip-app-res",
        action="append",
        default=[],
        metavar="RES_NAME",
        help="Skip overwriting launcher.bin in the given <app>.res (e.g. activities.res already patched from q65)",
    )
    p_pat.set_defaults(func=cmd_patch_icons)

    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
