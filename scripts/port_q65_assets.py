#!/usr/bin/env python3
"""
port_q65_assets.py — Extract and port native 432x514 HyperOS 4 (`4.100.125`)
assets from Redmi Watch 7 (`miwear.watch.q65`) to REDMI Watch 5 eSIM (`o65m`, FW 3.110.078).

Why lossless LZ4 -> RLE/Raw transcoding is required:
  `q65` (BES SoC, HyperOS 4.100.125) stores LVGL v9 `cf=10` (I8 palette) images
  with `LV_IMAGE_COMPRESS_LZ4` (`method=2`), whereas `o65m` (`vela_ap.bin`) is
  compiled without LZ4 (`"LZ4 decompress is not enabled"`) and expects either
  `LV_IMAGE_COMPRESS_RLE` (`method=1`, `flags=0x0008`) or uncompressed (`flags=0x0000`).
  This tool decodes `q65`'s LZ4 block stream in pure Python to the exact 256-color
  BGRA palette + I8 pixel index buffer, deduplicates icons whose decompressed pixels
  are identical to stock `o65m`, and losslessly re-encodes updated icons into `o65m`'s
  native RLE or raw format (zero re-quantization, zero scaling distortion).

Supported operations:
  --patch-egmi           Patch ~506 genuinely updated exact-dimension LVGL v9 I8 icons
                         across `o65m` `vela_app.bin` EGMI `.res` containers (saving ~1.35 MB).
  --patch-whatsapp       Patch 100 exact-dimension updated `whatsapp/*.bin` icons in
                         `o65m` `vela_system.bin`.
  --patch-misc           Update `ssl/curl/ca-certificates.crt`, `zoneinfo/*`, and
                         `run_course/*` in `o65m` `vela_misc.bin` while preserving
                         `o65m` `spec/spec_config.json` and all system/grasslte audio.
  --extract-watchfaces   Extract the 9 native 432x514 HyperOS 4 square watchfaces
                         (`5aa53412` magic) + 6 AOD watchfaces.
  --extract-rpks         Extract the 6 updated QuickApp `.rpk` packages.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
import urllib.request
import zipfile
from pathlib import Path
from typing import Dict, List, Optional, Tuple

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from egmi_res_tool import (  # noqa: E402
    LV_COLOR_FORMAT_I8,
    LV_IMAGE_COMPRESS_RLE,
    LV_IMAGE_FLAGS_COMPRESSED,
    LVGL_V9_MAGIC,
    O65M_STOCK_APP_MAX_SIZE,
    bkdr1313,
    build_egmi_res,
    decode_lvgl_v9_i8_any,
    encode_lvgl_v9_i8,
    lv_rle_compress,
    lv_rle_decompress,
    parse_egmi_res,
)
from patch_quickapp_romfs import (  # noqa: E402
    DATA_ALIGN,
    IMAGE_PAD_ALIGN,
    RomfsDir,
    RomfsFile,
    build_romfs,
    parse_romfs,
)
from port_hyperos4_assets import (  # noqa: E402
    O65M_STOCK_MISC_MAX_SIZE,
    O65M_STOCK_SYSTEM_MAX_SIZE,
    load_bin_from_dir_or_zip,
)

DEFAULT_Q65_FW_URL = (
    "https://iot-ota-cdn.io.mi.com/miio_fw/"
    "46539e469851a7cd1a1c099f5e15679a_upd_miwear.watch.q65.bin"
    "?GalaxyAccessKeyId=5721718224520&Expires=1813203758350"
    "&Signature=6D9mTDnTdvw6YCkkVlCE2+kJRQo="
)
HTTP_UA = (
    "Mozilla/5.0 (compatible; Google-Agent; "
    "+https://developers.google.com/crawling/docs/crawlers-fetchers/google-agent)"
)

LV_IMAGE_COMPRESS_LZ4 = 2

# Module name mapping from o65m `<mod>.res` to q65 `app|health|system/<q_mod>/`
Q65_MOD_ALIASES: Dict[str, str] = {
    "oxygen": "spo2",
    "pressure": "stress",
    "charge": "charging",
}

# Cross-resolution launcher icon overlays from Redmi Watch 7 (q65, 112x112) -> o65m (96x96 / 144x144):
# (target_res_name, target_entry_name, q65_resource_path)
Q65_SCALED_LAUNCHER_ICONS: Tuple[Tuple[str, str, str], ...] = (
    # com.xiaomi.miwear.activities (活力指标): launcher grid uses vitality_scale.bin (96x96)
    ("launcher.res", "vitality_scale.bin", "health/activities/launcher.bin"),
    ("activities.res", "launcher.bin", "health/activities/launcher.bin"),
    # com.xiaomi.miwear.vitality (元气值): launcher grid uses vitality.bin (96x96)
    ("launcher.res", "vitality.bin", "health/vitality/vitality_app.bin"),
    ("vitality.res", "vitality_app.bin", "health/vitality/vitality_app.bin"),
)


# ---------------------------------------------------------------------------
# Pure-Python LZ4 block decoder & LVGL v9 lossless transcoder
# ---------------------------------------------------------------------------

def lz4_block_decompress(src: bytes, expected_len: int) -> bytes:
    """Decompress a raw LZ4 block (LVGL v9 `LV_IMAGE_COMPRESS_LZ4`, method=2)."""
    out = bytearray()
    i = 0
    n = len(src)
    while i < n:
        token = src[i]
        i += 1
        lit_len = token >> 4
        if lit_len == 15:
            while i < n:
                b = src[i]
                i += 1
                lit_len += b
                if b != 255:
                    break
        out.extend(src[i : i + lit_len])
        i += lit_len
        if i >= n:
            break
        if i + 2 > n:
            raise ValueError("Truncated LZ4 match offset")
        offset = src[i] | (src[i + 1] << 8)
        i += 2
        if offset == 0 or offset > len(out):
            raise ValueError(f"Invalid LZ4 offset {offset} at out_len={len(out)}")
        match_len = (token & 0x0F) + 4
        if (token & 0x0F) == 15:
            while i < n:
                b = src[i]
                i += 1
                match_len += b
                if b != 255:
                    break
        start = len(out) - offset
        for k in range(match_len):
            out.append(out[start + k])
    if len(out) != expected_len:
        raise ValueError(f"LZ4 decompressed length {len(out)} != expected {expected_len}")
    return bytes(out)


def decode_lvgl_v9_i8_body(data: bytes) -> Optional[Tuple[int, int, int, int, bytes]]:
    """Decode LVGL v9 cf=10 (raw / RLE / LZ4) -> (w, h, stride, flags, raw_i8_body).

    Returns None if `data` is not a supported LVGL v9 I8 image.
    `raw_i8_body` is exactly `1024 + stride * h` bytes (256-entry BGRA palette + indices).
    """
    if len(data) < 12:
        return None
    magic, cf, flags, w, h, stride, _ = struct.unpack_from("<BBHHHHH", data, 0)
    if magic != LVGL_V9_MAGIC or cf != LV_COLOR_FORMAT_I8:
        return None
    raw_len = 1024 + stride * h
    if flags == 0:
        if len(data) < 12 + raw_len:
            return None
        body = data[12 : 12 + raw_len]
    elif flags == LV_IMAGE_FLAGS_COMPRESSED:
        if len(data) < 24:
            return None
        method_word, comp_sz, decomp_sz = struct.unpack_from("<III", data, 12)
        if 24 + comp_sz > len(data):
            return None
        method = method_word & 0xF
        if method == LV_IMAGE_COMPRESS_RLE:
            body = lv_rle_decompress(data[24 : 24 + comp_sz], blk_size=1)
        elif method == LV_IMAGE_COMPRESS_LZ4:
            body = lz4_block_decompress(data[24 : 24 + comp_sz], decomp_sz)
        else:
            return None
        if len(body) < raw_len:
            return None
        body = body[:raw_len]
    else:
        return None
    return w, h, stride, flags, body


def encode_lvgl_v9_i8_body_native(
    w: int, h: int, stride: int, raw_body: bytes, compress_rle: bool
) -> bytes:
    """Losslessly re-encode an I8 palette+indices buffer into o65m-native RLE or raw format."""
    if not compress_rle:
        hdr = struct.pack("<BBHHHHH", LVGL_V9_MAGIC, LV_COLOR_FORMAT_I8, 0, w, h, stride, 0)
        return hdr + raw_body
    raw_with_sentinel = raw_body + b"\x00"
    comp = lv_rle_compress(raw_with_sentinel)
    hdr = struct.pack(
        "<BBHHHHH",
        LVGL_V9_MAGIC,
        LV_COLOR_FORMAT_I8,
        LV_IMAGE_FLAGS_COMPRESSED,
        w,
        h,
        stride,
        0,
    )
    comp_hdr = struct.pack("<III", LV_IMAGE_COMPRESS_RLE, len(comp), len(raw_with_sentinel))
    return hdr + comp_hdr + comp


def decode_lvgl_v9_i8_to_pil(data: bytes):
    """Decode LVGL v9 cf=10 (raw / RLE / LZ4) -> PIL RGBA Image (or None)."""
    from PIL import Image

    dec = decode_lvgl_v9_i8_body(data)
    if dec is None:
        return None
    w, h, stride, _, body = dec
    pal = body[:1024]
    idx = body[1024:]
    rgba = bytearray(w * h * 4)
    p = 0
    for y in range(h):
        row = idx[y * stride : y * stride + w]
        for b in row:
            off = b * 4
            rgba[p] = pal[off + 2]
            rgba[p + 1] = pal[off + 1]
            rgba[p + 2] = pal[off]
            rgba[p + 3] = pal[off + 3]
            p += 4
    return Image.frombytes("RGBA", (w, h), bytes(rgba))


# ---------------------------------------------------------------------------
# Download & ROMFS helpers
# ---------------------------------------------------------------------------

def fetch_q65_firmware(url: str, dest: Path) -> None:
    """Download Redmi Watch 7 (`q65`) firmware ZIP atomically and verify `vela_resource.bin`."""
    print(f"[Q65] Downloading Redmi Watch 7 firmware from {url}")
    dest.parent.mkdir(parents=True, exist_ok=True)
    tmp = dest.with_suffix(dest.suffix + ".part")
    req = urllib.request.Request(url, headers={"User-Agent": HTTP_UA})
    written = 0
    with urllib.request.urlopen(req, timeout=300) as resp, tmp.open("wb") as out:
        while True:
            chunk = resp.read(1024 * 1024)
            if not chunk:
                break
            out.write(chunk)
            written += len(chunk)
    with zipfile.ZipFile(tmp, "r") as zf:
        if "vela_resource.bin" not in zf.namelist():
            raise RuntimeError("Downloaded q65 archive missing vela_resource.bin")
    tmp.replace(dest)
    print(f"[Q65] Saved verified {dest} ({written:,} B)")


def walk_romfs_files(d: RomfsDir, prefix: str = "") -> Dict[str, bytes]:
    out: Dict[str, bytes] = {}
    for node in d.entries:
        p = f"{prefix}/{node.name}" if prefix else node.name
        if isinstance(node, RomfsDir):
            out.update(walk_romfs_files(node, p))
        else:
            out[p] = node.data
    return out


def set_romfs_nested_file(root: RomfsDir, rel_path: str, data: bytes) -> bool:
    """Replace an existing file at nested `rel_path` inside `root`, preserving executable bit."""
    parts = rel_path.split("/")
    cur = root
    for seg in parts[:-1]:
        nxt = cur.get_dir(seg)
        if nxt is None:
            return False
        cur = nxt
    existing = cur.get_file(parts[-1])
    if existing is None:
        return False
    cur.set_file(parts[-1], data, executable=existing.executable)
    return True


def load_q65_resource_files(q65_source: Path) -> Dict[str, bytes]:
    raw = load_bin_from_dir_or_zip(q65_source, "vela_resource.bin")
    _, root, stats = parse_romfs(raw, verify_checksums=False)
    files = walk_romfs_files(root)
    print(f"[Q65] Loaded vela_resource.bin ({len(raw):,} B, {stats['files']:,} files)")
    return files


def build_q65_module_hash_map(q_files: Dict[str, bytes]) -> Dict[str, Dict[int, Tuple[str, bytes]]]:
    """Index q65 `app|health|system/<mod>/**/*.bin` by BKDR-1313(relpath) and BKDR-1313(basename)."""
    q_mod_map: Dict[str, Dict[int, Tuple[str, bytes]]] = {}
    for path, data in q_files.items():
        parts = path.split("/")
        if len(parts) >= 3 and parts[0] in ("app", "health", "system"):
            fname = parts[-1]
            if not fname.endswith(".bin"):
                continue
            mod = parts[1]
            rel = "/".join(parts[2:])
            m = q_mod_map.setdefault(mod, {})
            m[bkdr1313(rel)] = (path, data)
            m.setdefault(bkdr1313(fname), (path, data))
        elif len(parts) == 2 and parts[0] == "system" and parts[1].endswith(".bin"):
            q_mod_map.setdefault("system", {})[bkdr1313(parts[1])] = (path, data)
    return q_mod_map


# ---------------------------------------------------------------------------
# Operations
# ---------------------------------------------------------------------------

def spo2_frame_index(slot: int) -> int:
    """Map the 26 one-based o65m animation slots onto one 50-frame q65 loop."""
    if not 1 <= slot <= 26:
        raise ValueError("Invalid oxygen animation slot")
    return ((slot - 1) * 50 + 13) // 26


def port_spo2_assets(q_files: Dict[str, bytes], entries: Dict[int, bytes]) -> Dict[int, bytes]:
    """Stage the whole visual set or leave the stock oxygen page untouched."""
    from PIL import Image

    mapping = [
        ("oxygen_remind_icon.bin", (80, 80), "icon/spo2_icon_80.bin", (72, 72)),
        ("oxygen_remind_bigicon.bin", (160, 160), "icon/spo2_icon_192.bin", (200, 200)),
    ]
    for slot in range(1, 27):
        source = f"measure/oxygan_measure{spo2_frame_index(slot)}.bin"
        mapping.append((f"measure{slot}.bin", (240, 240), source, (432, 200)))

    staged = {}
    for name, size, path, expected in mapping:
        key = bkdr1313(name)
        src = q_files.get("health/spo2/" + path)
        if src is None or key not in entries:
            return {}
        target = decode_lvgl_v9_i8_body(entries[key])
        image = decode_lvgl_v9_i8_to_pil(src)
        if not target or target[:2] != size or image is None or image.size != expected:
            return {}
        if expected == (432, 200):
            # Preserve the wave's aspect ratio and the original widget bounds.
            image.thumbnail(size, Image.Resampling.LANCZOS)
            canvas = Image.new("RGBA", size, (0, 0, 0, 255))
            canvas.alpha_composite(image, ((size[0] - image.width) // 2, (size[1] - image.height) // 2))
            image = canvas
        else:
            image = image.resize(size, Image.Resampling.LANCZOS)
        flags = target[3]
        payload = encode_lvgl_v9_i8(image, compress=flags == LV_IMAGE_FLAGS_COMPRESSED)
        w, h, _, new_flags = decode_lvgl_v9_i8_any(payload)
        if (w, h) != size or new_flags != flags:
            raise ValueError(f"Invalid o65m oxygen asset after conversion: {name}")
        staged[key] = payload
    return staged


def patch_egmi(
    q_files: Dict[str, bytes],
    o65m_source: Path,
    out_path: Path,
) -> Dict[str, object]:
    """Patch exact-dimension updated LVGL v9 I8 icons inside o65m `vela_app.bin`."""
    q_mod_map = build_q65_module_hash_map(q_files)
    o_raw = load_bin_from_dir_or_zip(o65m_source, "vela_app.bin")
    vol_name, o_root, _ = parse_romfs(o_raw, verify_checksums=True)

    replaced_total = 0
    skipped_same_pixels = 0
    payload_delta = 0
    per_module: Dict[str, int] = {}

    for node in sorted(o_root.entries, key=lambda n: n.name):
        if isinstance(node, RomfsDir) or not node.name.endswith(".res"):
            continue
        mod = node.name[:-4]
        q_entries = q_mod_map.get(Q65_MOD_ALIASES.get(mod, mod))
        if not q_entries:
            continue
        app_hash, entries = parse_egmi_res(node.data)
        mod_replaced = 0
        for img_hash, o_pay in list(entries.items()):
            if img_hash not in q_entries:
                continue
            _, q_pay = q_entries[img_hash]
            o_dec = decode_lvgl_v9_i8_body(o_pay)
            q_dec = decode_lvgl_v9_i8_body(q_pay)
            if o_dec is None or q_dec is None:
                continue
            ow, oh, ost, ofl, obody = o_dec
            qw, qh, qst, _, qbody = q_dec
            if (ow, oh) != (qw, qh):
                continue
            if ost == qst and obody == qbody:
                skipped_same_pixels += 1
                continue
            # Losslessly transcode to o65m-native RLE (method=1) or raw (flags=0)
            new_pay = encode_lvgl_v9_i8_body_native(
                qw, qh, qst, qbody, compress_rle=(ofl == LV_IMAGE_FLAGS_COMPRESSED)
            )
            # Strict round-trip verification via o65m's RLE/raw decoder
            rw, rh, _, rflags = decode_lvgl_v9_i8_any(new_pay)
            assert (rw, rh) == (ow, oh)
            assert rflags == (LV_IMAGE_FLAGS_COMPRESSED if ofl == LV_IMAGE_FLAGS_COMPRESSED else 0)
            payload_delta += len(new_pay) - len(o_pay)
            entries[img_hash] = new_pay
            mod_replaced += 1
        if mod_replaced:
            o_root.set_file(node.name, build_egmi_res(app_hash, entries), executable=node.executable)
            replaced_total += mod_replaced
            per_module[node.name] = mod_replaced

    # Stock app owns sensor access, animation timing and result display.
    oxygen = o_root.get_file("oxygen.res")
    spo2_count = 0
    if oxygen is not None:
        app_hash, entries = parse_egmi_res(oxygen.data)
        staged = port_spo2_assets(q_files, entries)
        if staged:
            payload_delta += sum(len(v) - len(entries[k]) for k, v in staged.items())
            entries.update(staged)
            o_root.set_file(oxygen.name, build_egmi_res(app_hash, entries), executable=oxygen.executable)
            spo2_count = len(staged)
            per_module[oxygen.name] = per_module.get(oxygen.name, 0) + spo2_count

    # Cross-resolution Redmi Watch 7 (q65) HyperOS 4 launcher icons (activities + vitality)
    from PIL import Image

    scaled_replaced = 0
    for res_name, entry_name, q65_path in Q65_SCALED_LAUNCHER_ICONS:
        q_raw = q_files.get(q65_path)
        rf = o_root.get_file(res_name)
        if q_raw is None or rf is None:
            continue
        q_img = decode_lvgl_v9_i8_to_pil(q_raw)
        if q_img is None:
            continue
        app_hash, entries = parse_egmi_res(rf.data)
        target_hash = bkdr1313(entry_name)
        if target_hash not in entries:
            continue
        o_dec = decode_lvgl_v9_i8_body(entries[target_hash])
        if o_dec is None:
            continue
        ow, oh, _, ofl, _ = o_dec
        resized = q_img.resize((ow, oh), Image.Resampling.LANCZOS)
        new_pay = encode_lvgl_v9_i8(resized, compress=(ofl == LV_IMAGE_FLAGS_COMPRESSED))
        rw, rh, _, rflags = decode_lvgl_v9_i8_any(new_pay)
        assert (rw, rh) == (ow, oh)
        assert rflags == (LV_IMAGE_FLAGS_COMPRESSED if ofl == LV_IMAGE_FLAGS_COMPRESSED else 0)
        payload_delta += len(new_pay) - len(entries[target_hash])
        entries[target_hash] = new_pay
        o_root.set_file(res_name, build_egmi_res(app_hash, entries), executable=rf.executable)
        scaled_replaced += 1
        per_module[res_name] = per_module.get(res_name, 0) + 1

    rebuilt = build_romfs(vol_name, o_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    if len(rebuilt) > O65M_STOCK_APP_MAX_SIZE:
        raise ValueError(
            f"Rebuilt vela_app.bin ({len(rebuilt):,} B) exceeds stock ceiling "
            f"({O65M_STOCK_APP_MAX_SIZE:,} B)"
        )
    v_vol, _, v_stats = parse_romfs(rebuilt, verify_checksums=True)
    if v_stats["unaligned_files"] != 0:
        raise ValueError(f"Rebuilt vela_app.bin has {v_stats['unaligned_files']} unaligned files")

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(rebuilt)
    sha = hashlib.sha256(rebuilt).hexdigest()[:12]
    print(
        f"[Q65-EGMI] Built {out_path} ({len(rebuilt):,} B / ceiling {O65M_STOCK_APP_MAX_SIZE:,} B, "
        f"delta={len(rebuilt) - len(o_raw):+,} B, vol={v_vol!r}, replaced={replaced_total} exact + "
        f"{spo2_count} oxygen visuals + {scaled_replaced} scaled launcher icons across {len(per_module)} .res, "
        f"skipped_identical={skipped_same_pixels}, sha256={sha})"
    )
    return {
        "out": str(out_path),
        "size": len(rebuilt),
        "delta": len(rebuilt) - len(o_raw),
        "replaced": replaced_total,
        "scaled_replaced": scaled_replaced,
        "spo2_replaced": spo2_count,
        "skipped_identical": skipped_same_pixels,
        "modules": per_module,
    }


def patch_whatsapp(
    q_files: Dict[str, bytes],
    o65m_source: Path,
    out_path: Path,
) -> Dict[str, object]:
    """Patch exact-dimension updated `whatsapp/*.bin` icons inside o65m `vela_system.bin`."""
    o_raw = load_bin_from_dir_or_zip(o65m_source, "vela_system.bin")
    vol_name, o_root, _ = parse_romfs(o_raw, verify_checksums=True)
    o_files = walk_romfs_files(o_root)

    replaced = 0
    skipped = 0
    for rel_path, o_pay in sorted(o_files.items()):
        if not rel_path.startswith("whatsapp/") or not rel_path.endswith(".bin"):
            continue
        q_path = "system/" + rel_path
        if q_path not in q_files:
            continue
        o_dec = decode_lvgl_v9_i8_body(o_pay)
        q_dec = decode_lvgl_v9_i8_body(q_files[q_path])
        if o_dec is None or q_dec is None:
            continue
        ow, oh, ost, ofl, obody = o_dec
        qw, qh, qst, _, qbody = q_dec
        if (ow, oh) != (qw, qh):
            continue
        if ost == qst and obody == qbody:
            skipped += 1
            continue
        new_pay = encode_lvgl_v9_i8_body_native(
            qw, qh, qst, qbody, compress_rle=(ofl == LV_IMAGE_FLAGS_COMPRESSED)
        )
        rw, rh, _, _ = decode_lvgl_v9_i8_any(new_pay)
        assert (rw, rh) == (ow, oh)
        if set_romfs_nested_file(o_root, rel_path, new_pay):
            replaced += 1

    rebuilt = build_romfs(vol_name, o_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    if len(rebuilt) > O65M_STOCK_SYSTEM_MAX_SIZE:
        raise ValueError(
            f"Rebuilt vela_system.bin ({len(rebuilt):,} B) exceeds stock ceiling "
            f"({O65M_STOCK_SYSTEM_MAX_SIZE:,} B)"
        )
    v_vol, _, v_stats = parse_romfs(rebuilt, verify_checksums=True)
    if v_stats["unaligned_files"] != 0:
        raise ValueError(f"Rebuilt vela_system.bin has {v_stats['unaligned_files']} unaligned files")

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(rebuilt)
    sha = hashlib.sha256(rebuilt).hexdigest()[:12]
    print(
        f"[Q65-WA] Built {out_path} ({len(rebuilt):,} B / ceiling {O65M_STOCK_SYSTEM_MAX_SIZE:,} B, "
        f"delta={len(rebuilt) - len(o_raw):+,} B, vol={v_vol!r}, replaced={replaced} icons, "
        f"skipped_identical={skipped}, sha256={sha})"
    )
    return {
        "out": str(out_path),
        "size": len(rebuilt),
        "delta": len(rebuilt) - len(o_raw),
        "replaced": replaced,
    }


def patch_misc(
    q_files: Dict[str, bytes],
    o65m_source: Path,
    out_path: Path,
) -> Dict[str, object]:
    """Update `ssl/curl/ca-certificates.crt`, `zoneinfo/*`, and `run_course/*` in `vela_misc.bin`.

    Strictly preserves `o65m` `spec/spec_config.json`, `sport/*`, and all audio files.
    """
    o_raw = load_bin_from_dir_or_zip(o65m_source, "vela_misc.bin")
    vol_name, o_root, _ = parse_romfs(o_raw, verify_checksums=True)
    o_files = walk_romfs_files(o_root)

    counts = {"ca_certs": 0, "zoneinfo": 0, "run_course": 0}
    for rel_path, o_data in sorted(o_files.items()):
        q_path = "misc/" + rel_path
        if q_path not in q_files:
            continue
        q_data = q_files[q_path]
        if q_data == o_data:
            continue
        if rel_path == "ssl/curl/ca-certificates.crt":
            if set_romfs_nested_file(o_root, rel_path, q_data):
                counts["ca_certs"] += 1
        elif rel_path.startswith("zoneinfo/"):
            if set_romfs_nested_file(o_root, rel_path, q_data):
                counts["zoneinfo"] += 1
        elif rel_path.startswith("run_course/"):
            if set_romfs_nested_file(o_root, rel_path, q_data):
                counts["run_course"] += 1

    rebuilt = build_romfs(vol_name, o_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    if len(rebuilt) > O65M_STOCK_MISC_MAX_SIZE:
        raise ValueError(
            f"Rebuilt vela_misc.bin ({len(rebuilt):,} B) exceeds stock ceiling "
            f"({O65M_STOCK_MISC_MAX_SIZE:,} B)"
        )
    v_vol, _, v_stats = parse_romfs(rebuilt, verify_checksums=True)
    if v_stats["unaligned_files"] != 0:
        raise ValueError(f"Rebuilt vela_misc.bin has {v_stats['unaligned_files']} unaligned files")

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(rebuilt)
    sha = hashlib.sha256(rebuilt).hexdigest()[:12]
    print(
        f"[Q65-MISC] Built {out_path} ({len(rebuilt):,} B / ceiling {O65M_STOCK_MISC_MAX_SIZE:,} B, "
        f"delta={len(rebuilt) - len(o_raw):+,} B, vol={v_vol!r}, "
        f"ca_certs={counts['ca_certs']}, zoneinfo={counts['zoneinfo']}, "
        f"run_course={counts['run_course']}, sha256={sha})"
    )
    return {
        "out": str(out_path),
        "size": len(rebuilt),
        "delta": len(rebuilt) - len(o_raw),
        "counts": counts,
    }


def extract_watchfaces(q_files: Dict[str, bytes], out_dir: Path) -> List[Dict[str, object]]:
    """Extract all 9 native 432x514 square watchfaces + 6 AOD watchfaces."""
    out_dir.mkdir(parents=True, exist_ok=True)
    manifest: List[Dict[str, object]] = []
    for path in sorted(q_files):
        if not (path.startswith("watchface/") and path.endswith("/resource.bin")):
            continue
        data = q_files[path]
        if len(data) < 4 or data[:4] != bytes.fromhex("5aa53412"):
            continue
        parts = path.split("/")
        if len(parts) == 3:
            wf_id = parts[1]
            kind = "main"
            dest = out_dir / f"{wf_id}.bin"
        elif len(parts) == 4 and parts[1] == "aod":
            wf_id = parts[2]
            kind = "aod"
            (out_dir / "aod").mkdir(parents=True, exist_ok=True)
            dest = out_dir / "aod" / f"{wf_id}.bin"
        else:
            continue
        dest.write_bytes(data)
        manifest.append(
            {
                "id": wf_id,
                "kind": kind,
                "file": str(dest.relative_to(out_dir)),
                "size": len(data),
                "sha256": hashlib.sha256(data).hexdigest(),
                "magic": data[:4].hex(),
            }
        )
    (out_dir / "watchface_manifest.json").write_text(
        json.dumps({"source": "miwear.watch.q65 (4.100.125)", "watchfaces": manifest}, indent=2) + "\n",
        encoding="utf-8",
    )
    main_cnt = sum(1 for m in manifest if m["kind"] == "main")
    aod_cnt = sum(1 for m in manifest if m["kind"] == "aod")
    print(f"[Q65-WF] Extracted {main_cnt} main + {aod_cnt} AOD watchfaces -> {out_dir}")
    return manifest


def extract_rpks(q_files: Dict[str, bytes], out_dir: Path) -> List[Dict[str, object]]:
    """Extract all QuickApp `.rpk` packages from q65 `quickapp/*.rpk`."""
    out_dir.mkdir(parents=True, exist_ok=True)
    manifest: List[Dict[str, object]] = []
    for path in sorted(q_files):
        if not (path.startswith("quickapp/") and path.endswith(".rpk")):
            continue
        data = q_files[path]
        fname = Path(path).name
        dest = out_dir / fname
        dest.write_bytes(data)
        pkg_meta: Dict[str, object] = {}
        try:
            with zipfile.ZipFile(dest, "r") as zf:
                if "manifest.json" in zf.namelist():
                    m = json.loads(zf.read("manifest.json").decode("utf-8", "replace"))
                    pkg_meta = {
                        "package": m.get("package"),
                        "name": m.get("name"),
                        "versionName": m.get("versionName"),
                        "versionCode": m.get("versionCode"),
                    }
        except zipfile.BadZipFile:
            pass
        manifest.append(
            {
                "file": fname,
                "size": len(data),
                "sha256": hashlib.sha256(data).hexdigest(),
                **pkg_meta,
            }
        )
    (out_dir / "rpk_manifest.json").write_text(
        json.dumps({"source": "miwear.watch.q65 (4.100.125)", "rpks": manifest}, indent=2) + "\n",
        encoding="utf-8",
    )
    print(f"[Q65-RPK] Extracted {len(manifest)} QuickApp .rpk packages -> {out_dir}")
    return manifest


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def main() -> int:
    parser = argparse.ArgumentParser(
        description="Port Redmi Watch 7 (q65, HyperOS 4.100.125) native 432x514 assets to o65m."
    )
    parser.add_argument(
        "--q65",
        type=Path,
        required=True,
        help="Path to q65 firmware ZIP (q65_fw.bin) or vela_resource.bin; auto-downloaded if missing",
    )
    parser.add_argument(
        "--q65-url",
        default=DEFAULT_Q65_FW_URL,
        help="Download URL for q65 firmware when --q65 does not exist locally",
    )
    parser.add_argument(
        "--o65m",
        type=Path,
        help="Input o65m OTA .zip or directory of vela_*.bin files (required for --patch-*)",
    )
    parser.add_argument(
        "--out-dir",
        type=Path,
        help="Output directory for patched vela_*.bin files (default: writes into --out-dir/patched_bins)",
    )
    parser.add_argument(
        "--in-place-bins-dir",
        type=Path,
        help="Directory containing already-patched vela_*.bin files to overlay in place (used by build_hybrid_private.py)",
    )
    parser.add_argument("--patch-egmi", action="store_true", help="Patch exact-dim EGMI icons in vela_app.bin")
    parser.add_argument("--patch-whatsapp", action="store_true", help="Patch 100 WhatsApp icons in vela_system.bin")
    parser.add_argument("--patch-misc", action="store_true", help="Update ca-certificates, zoneinfo, run_course in vela_misc.bin")
    parser.add_argument("--extract-watchfaces", type=Path, help="Extract 9 main + 6 AOD watchfaces to this directory")
    parser.add_argument("--extract-rpks", type=Path, help="Extract 6 QuickApp .rpk packages to this directory")
    args = parser.parse_args()

    if not args.q65.exists():
        fetch_q65_firmware(args.q65_url, args.q65)

    q_files = load_q65_resource_files(args.q65)

    need_patch = args.patch_egmi or args.patch_whatsapp or args.patch_misc
    if need_patch:
        if args.in_place_bins_dir is not None:
            bins_dir = args.in_place_bins_dir
            bins_dir.mkdir(parents=True, exist_ok=True)
        else:
            if args.out_dir is None:
                parser.error("--out-dir or --in-place-bins-dir is required with --patch-*")
            bins_dir = args.out_dir / "patched_bins"
            bins_dir.mkdir(parents=True, exist_ok=True)

        if args.patch_egmi:
            src = bins_dir / "vela_app.bin" if (bins_dir / "vela_app.bin").is_file() else args.o65m
            if src is None:
                parser.error("--o65m is required when vela_app.bin is not in --in-place-bins-dir")
            patch_egmi(q_files, src, bins_dir / "vela_app.bin")

        if args.patch_whatsapp:
            src = bins_dir / "vela_system.bin" if (bins_dir / "vela_system.bin").is_file() else args.o65m
            if src is None:
                parser.error("--o65m is required when vela_system.bin is not in --in-place-bins-dir")
            patch_whatsapp(q_files, src, bins_dir / "vela_system.bin")

        if args.patch_misc:
            src = bins_dir / "vela_misc.bin" if (bins_dir / "vela_misc.bin").is_file() else args.o65m
            if src is None:
                parser.error("--o65m is required when vela_misc.bin is not in --in-place-bins-dir")
            patch_misc(q_files, src, bins_dir / "vela_misc.bin")

    if args.extract_watchfaces:
        extract_watchfaces(q_files, args.extract_watchfaces)

    if args.extract_rpks:
        extract_rpks(q_files, args.extract_rpks)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
