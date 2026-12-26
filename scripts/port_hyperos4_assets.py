#!/usr/bin/env python3
"""
port_hyperos4_assets.py — Extract and port little-core (MCU Vela / NuttX)
assets from Xiaomi Watch 5 eSIM HyperOS 4 (`grasslte`, OS4.0.196.0.VOFAECNXM)
to REDMI Watch 5 eSIM (`o65m`, FW 3.110.078).

Supported operations:
  --extract-rpk    Extract the HyperOS 4 Scientific Calculator QuickApp
                   (`com.example.calculator.vela.rpk`) from grasslte
                   `vela_quickapp.bin` and verify its manifest.
  --patch-misc     Replace the 16 remastered system sounds in o65m
                   `vela_misc.bin` with HyperOS 4 versions while preserving
                   all o65m-only audio (breathing/yoga/pink_noise/etc.).
  --patch-font     Upgrade o65m `vela_font.bin` from MiSans v4.003 to
                   HyperOS 4 MiSans v4.009 (+ MiSans-SportVF & MiClockCondensed),
                   saving ~8.3 MB while keeping MiSansF-Regular intact.
  --extract-icons         Decode all 38 HyperOS 4 LVGL v9 `cf=10` (I8 palette)
                          `launcher.bin` icons from grasslte `vela_app.bin` into PNGs,
                          convert them to o65m-native 117x117 LVGL v9 `cf=16`
                          (ARGB8888) `.bin` icons, and generate a contact-sheet PNG.
  --include-os40anim      Extract `activities/os40anim/` (240x 480x480 RLE-I8 frames)
                          from grasslte `vela_misc.bin` and attempt to port them into
                          o65m `vela_app.bin` with strict size-budget enforcement.
  --include-extra-sounds  Bundle `deco.mp3` & `deco_car.wav` into patched
                          `vela_misc.bin` (alias for `--include-new-sounds`) with
                          strict `vela_misc.bin` size-budget enforcement.
  --include-calculator-rpk
                          Inject `com.example.calculator.vela.rpk` (v1.6.1) into
                          o65m `vela_quickapp.bin` (pruning orphaned duplicate RPKs)
                          with strict `vela_quickapp.bin` size-budget enforcement.
"""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import os
import struct
import sys
import tempfile
import zipfile
from pathlib import Path
from typing import Dict, List, Optional, Tuple

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from patch_quickapp_romfs import (  # noqa: E402
    DATA_ALIGN,
    IMAGE_PAD_ALIGN,
    STOCK_QUICKAPP_MAX_SIZE,
    RomfsDir,
    RomfsFile,
    build_romfs,
    parse_romfs,
    transform_quickapp_romfs,
    verify_quickapp_romfs,
)

# Stock o65m (FW 3.110.078) partition ceilings
O65M_STOCK_APP_MAX_SIZE = 97_461_248      # 0x5CF2E00
O65M_STOCK_QUICKAPP_MAX_SIZE = STOCK_QUICKAPP_MAX_SIZE  # 9,304,064 (0x8DF800)
O65M_STOCK_MISC_MAX_SIZE = 19_022_848     # 0x1224400
O65M_STOCK_FONT_MAX_SIZE = 32_867_328     # 0x1F58200
O65M_STOCK_SYSTEM_MAX_SIZE = 72_324_096   # 0x44F9800

# Target icon dimensions & LVGL v9 constants
LVGL_V9_MAGIC = 0x19
LV_COLOR_FORMAT_I8 = 10
LV_COLOR_FORMAT_ARGB8888 = 16
O65M_ICON_SIZE = 117

# 16 system sounds present in both o65m and grasslte (all remastered in OS4)
COMMON_SYSTEM_SOUNDS = (
    "AlexaAlarm.wav",
    "AlexaReminder.mp3",
    "AlexaTimer.wav",
    "Bells-1s.mp3",
    "Clank.mp3",
    "Expect.mp3",
    "FadeIn.mp3",
    "Flute.mp3",
    "Fresh.mp3",
    "Latona-15s.mp3",
    "MiRemix.mp3",
    "NotificationXylophone.mp3",
    "Robot.mp3",
    "Sunrise.mp3",
    "alarm_volume_adjust.mp3",
    "camera_click.mp3",
)

# Optional compact new OS4 sounds (excluding 5.76 MB factory test tone 6K.wav)
OPTIONAL_NEW_OS4_SOUNDS = (
    "deco.mp3",
    "deco_car.wav",
)

# Fonts to replace in o65m vela_font.bin (MiSansF-Regular.ttf is preserved from o65m)
REPLACE_FONTS = (
    "MiSans-Regular.ttf",
    "MiSans-Medium.ttf",
    "MiSans-Demibold.ttf",
    "MiSansF-Medium.ttf",
    "MiSansF-Demibold.ttf",
)

EXTRA_OS4_FONTS = (
    "MiSans-SportVF.ttf",
    "MiClockCondensed.ttf",
)

CALC_RPK_NAME = "com.example.calculator.vela.rpk"
OS40ANIM_PARENT_DIR = "activities"
OS40ANIM_DIR_NAME = "os40anim"
OS40ANIM_FRAME_W = 480
OS40ANIM_FRAME_H = 480
OS40ANIM_EXPECTED_FLAGS = 8  # RLE-compressed I8


def load_bin_from_dir_or_zip(source: Path, member_name: str) -> bytes:
    """Load a `vela_*.bin` either from a directory, a direct file, or a zip archive."""
    if source.is_file():
        if source.name == member_name:
            return source.read_bytes()
        if zipfile.is_zipfile(source):
            with zipfile.ZipFile(source, "r") as zf:
                for info in zf.infolist():
                    if Path(info.filename).name == member_name:
                        return zf.read(info.filename)
            raise FileNotFoundError(f"{member_name!r} not found inside {source}")
        return source.read_bytes()
    candidate = source / member_name
    if candidate.is_file():
        return candidate.read_bytes()
    raise FileNotFoundError(f"{candidate} does not exist")


def sha256_short(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()[:12]


# ---------------------------------------------------------------------------
# 1. Extract HyperOS 4 Scientific Calculator RPK
# ---------------------------------------------------------------------------

def extract_calculator_rpk(grasslte_src: Path, out_dir: Path) -> Path:
    raw = load_bin_from_dir_or_zip(grasslte_src, "vela_quickapp.bin")
    _, root, _ = parse_romfs(raw, verify_checksums=False)

    rpk_file = root.get_file(CALC_RPK_NAME)
    if rpk_file is None:
        raise FileNotFoundError(f"{CALC_RPK_NAME} not found in grasslte vela_quickapp.bin")

    # Verify valid ZIP & manifest.json
    with zipfile.ZipFile(io.BytesIO(rpk_file.data), "r") as zf:
        if "manifest.json" not in zf.namelist():
            raise ValueError(f"{CALC_RPK_NAME} is missing manifest.json")
        manifest = json.loads(zf.read("manifest.json").decode("utf-8"))

    out_dir.mkdir(parents=True, exist_ok=True)
    out_path = out_dir / CALC_RPK_NAME
    out_path.write_bytes(rpk_file.data)

    print(f"[RPK] Extracted {out_path} ({len(rpk_file.data):,} B, sha256={sha256_short(rpk_file.data)})")
    print(
        f"      package={manifest.get('package')} name={manifest.get('name')} "
        f"version={manifest.get('versionName')} minPlatform={manifest.get('minPlatformVersion')} "
        f"designWidth={manifest.get('config', {}).get('designWidth')}"
    )
    return out_path


# ---------------------------------------------------------------------------
# 2. Patch o65m vela_misc.bin with HyperOS 4 remastered system sounds
# ---------------------------------------------------------------------------

def patch_misc_sounds(
    o65m_src: Path,
    grasslte_src: Path,
    out_bin: Path,
    include_new_sounds: bool = False,
    export_dir: Optional[Path] = None,
) -> Path:
    o65m_raw = load_bin_from_dir_or_zip(o65m_src, "vela_misc.bin")
    os4_raw = load_bin_from_dir_or_zip(grasslte_src, "vela_misc.bin")

    vol_name, o_root, _ = parse_romfs(o65m_raw, verify_checksums=True)
    _, g_root, _ = parse_romfs(os4_raw, verify_checksums=False)

    o_media = o_root.get_dir("media")
    g_media = g_root.get_dir("media")
    if o_media is None or g_media is None:
        raise ValueError("media/ directory missing in vela_misc.bin")

    replaced = 0
    size_delta = 0
    if export_dir is not None:
        export_dir.mkdir(parents=True, exist_ok=True)

    for fname in COMMON_SYSTEM_SOUNDS:
        old_f = o_media.get_file(fname)
        new_f = g_media.get_file(fname)
        if old_f is None or new_f is None:
            raise FileNotFoundError(f"Expected common sound {fname!r} missing")
        size_delta += len(new_f.data) - len(old_f.data)
        o_media.set_file(fname, new_f.data, executable=old_f.executable)
        replaced += 1
        if export_dir is not None:
            (export_dir / fname).write_bytes(new_f.data)

    added = 0
    if include_new_sounds:
        for fname in OPTIONAL_NEW_OS4_SOUNDS:
            new_f = g_media.get_file(fname)
            if new_f is not None:
                o_media.set_file(fname, new_f.data, executable=False)
                size_delta += len(new_f.data)
                added += 1
                if export_dir is not None:
                    (export_dir / fname).write_bytes(new_f.data)
    elif export_dir is not None:
        # Still export optional new sounds into export_dir/extra/ for standalone inspection
        extra_dir = export_dir / "extra_os4_new"
        extra_dir.mkdir(parents=True, exist_ok=True)
        for fname in OPTIONAL_NEW_OS4_SOUNDS:
            new_f = g_media.get_file(fname)
            if new_f is not None:
                (extra_dir / fname).write_bytes(new_f.data)

    rebuilt = build_romfs(vol_name, o_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    if len(rebuilt) > O65M_STOCK_MISC_MAX_SIZE:
        raise ValueError(
            f"Rebuilt vela_misc.bin ({len(rebuilt):,} B) exceeds stock ceiling "
            f"({O65M_STOCK_MISC_MAX_SIZE:,} B)"
        )

    # Round-trip verification
    v_vol, v_root, v_stats = parse_romfs(rebuilt, verify_checksums=True)
    if v_stats["unaligned_files"] != 0:
        raise ValueError(f"Rebuilt vela_misc.bin has {v_stats['unaligned_files']} unaligned files")
    v_media = v_root.get_dir("media")
    assert v_media is not None
    # Verify o65m-only audio preserved
    for keep in ("yogo.mp3", "pink_noise.wav", "abdominal.mp3", "box.mp3", "buzz.mp3"):
        if v_media.get_file(keep) is None:
            raise AssertionError(f"o65m-only sound {keep!r} was lost!")

    out_bin.parent.mkdir(parents=True, exist_ok=True)
    out_bin.write_bytes(rebuilt)
    print(
        f"[MISC] Built {out_bin} ({len(rebuilt):,} B / ceiling {O65M_STOCK_MISC_MAX_SIZE:,} B, "
        f"vol={v_vol!r}, replaced={replaced}, added={added}, raw_delta={size_delta:+,} B, "
        f"sha256={sha256_short(rebuilt)})"
    )
    return out_bin


# ---------------------------------------------------------------------------
# 3. Patch o65m vela_font.bin with HyperOS 4 MiSans v4.009
# ---------------------------------------------------------------------------

def patch_font_romfs(
    o65m_src: Path,
    grasslte_src: Path,
    out_bin: Path,
    include_extra_fonts: bool = True,
    export_dir: Optional[Path] = None,
) -> Path:
    o65m_raw = load_bin_from_dir_or_zip(o65m_src, "vela_font.bin")
    os4_raw = load_bin_from_dir_or_zip(grasslte_src, "vela_font.bin")

    vol_name, o_root, _ = parse_romfs(o65m_raw, verify_checksums=True)
    _, g_root, _ = parse_romfs(os4_raw, verify_checksums=False)

    if export_dir is not None:
        export_dir.mkdir(parents=True, exist_ok=True)

    replaced = 0
    for fname in REPLACE_FONTS:
        new_f = g_root.get_file(fname)
        if new_f is None:
            raise FileNotFoundError(f"Expected font {fname!r} missing in grasslte vela_font.bin")
        old_f = o_root.get_file(fname)
        o_root.set_file(fname, new_f.data, executable=old_f.executable if old_f else False)
        replaced += 1

    added = 0
    if include_extra_fonts:
        for fname in EXTRA_OS4_FONTS:
            new_f = g_root.get_file(fname)
            if new_f is None:
                raise FileNotFoundError(f"Expected extra font {fname!r} missing in grasslte vela_font.bin")
            o_root.set_file(fname, new_f.data, executable=False)
            added += 1
            if export_dir is not None:
                (export_dir / fname).write_bytes(new_f.data)

    rebuilt = build_romfs(vol_name, o_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    if len(rebuilt) > O65M_STOCK_FONT_MAX_SIZE:
        raise ValueError(
            f"Rebuilt vela_font.bin ({len(rebuilt):,} B) exceeds stock ceiling "
            f"({O65M_STOCK_FONT_MAX_SIZE:,} B)"
        )

    v_vol, v_root, v_stats = parse_romfs(rebuilt, verify_checksums=True)
    if v_stats["unaligned_files"] != 0:
        raise ValueError(f"Rebuilt vela_font.bin has {v_stats['unaligned_files']} unaligned files")
    if v_root.get_file("MiSansF-Regular.ttf") is None:
        raise AssertionError("o65m MiSansF-Regular.ttf was lost!")

    out_bin.parent.mkdir(parents=True, exist_ok=True)
    out_bin.write_bytes(rebuilt)
    saved = len(o65m_raw) - len(rebuilt)
    print(
        f"[FONT] Built {out_bin} ({len(rebuilt):,} B / ceiling {O65M_STOCK_FONT_MAX_SIZE:,} B, "
        f"saved={saved:,} B, vol={v_vol!r}, replaced={replaced}, added={added}, "
        f"sha256={sha256_short(rebuilt)})"
    )
    return out_bin


# ---------------------------------------------------------------------------
# 4. Decode HyperOS 4 LVGL v9 cf=10 icons -> PNG + o65m 117x117 cf=16 .bin
# ---------------------------------------------------------------------------

def decode_lvgl_v9_i8(data: bytes) -> Tuple[int, int, bytes]:
    """Decode LVGL v9 cf=10 (I8 256-color BGRA palette) image to RGBA bytes."""
    if len(data) < 12 + 1024:
        raise ValueError(f"Data too short for LVGL v9 I8: {len(data)} bytes")
    magic, cf, flags, w, h, stride, _ = struct.unpack_from("<BBHHHHH", data, 0)
    if magic != LVGL_V9_MAGIC or cf != LV_COLOR_FORMAT_I8 or flags != 0:
        raise ValueError(
            f"Unsupported LVGL header: magic=0x{magic:02x} cf={cf} flags=0x{flags:04x}"
        )

    # 256-entry lv_color32_t palette: [B, G, R, A] per entry
    palette: List[Tuple[int, int, int, int]] = []
    for i in range(256):
        b, g, r, a = struct.unpack_from("<BBBB", data, 12 + i * 4)
        palette.append((r, g, b, a))

    px_off = 12 + 1024
    expected = px_off + stride * h
    if len(data) < expected:
        raise ValueError(f"Truncated I8 pixel buffer: {len(data)} < {expected}")

    rgba = bytearray(w * h * 4)
    dst = 0
    for y in range(h):
        row_start = px_off + y * stride
        for x in range(w):
            r, g, b, a = palette[data[row_start + x]]
            rgba[dst] = r
            rgba[dst + 1] = g
            rgba[dst + 2] = b
            rgba[dst + 3] = a
            dst += 4
    return w, h, bytes(rgba)


def encode_lvgl_v9_argb8888(rgba: bytes, w: int, h: int) -> bytes:
    """Encode RGBA bytes into LVGL v9 cf=16 (ARGB8888, BGRA byte order) `.bin`."""
    stride = w * 4
    hdr = struct.pack(
        "<BBHHHHH",
        LVGL_V9_MAGIC,
        LV_COLOR_FORMAT_ARGB8888,
        0,
        w,
        h,
        stride,
        0,
    )
    bgra = bytearray(len(rgba))
    # RGBA -> BGRA (little-endian 0xAARRGGBB)
    bgra[0::4] = rgba[2::4]  # B
    bgra[1::4] = rgba[1::4]  # G
    bgra[2::4] = rgba[0::4]  # R
    bgra[3::4] = rgba[3::4]  # A
    return hdr + bytes(bgra)


def extract_hyperos4_icons(
    grasslte_src: Path,
    out_dir: Path,
    target_size: int = O65M_ICON_SIZE,
) -> Path:
    try:
        from PIL import Image, ImageDraw
    except ImportError as exc:
        raise RuntimeError("Pillow (PIL) is required for --extract-icons") from exc

    raw = load_bin_from_dir_or_zip(grasslte_src, "vela_app.bin")
    _, root, _ = parse_romfs(raw, verify_checksums=False)

    found: List[Tuple[str, bytes]] = []

    def walk(d: RomfsDir, prefix: str = "") -> None:
        for e in d.entries:
            p = f"{prefix}/{e.name}" if prefix else e.name
            if isinstance(e, RomfsDir):
                walk(e, p)
            elif e.name == "launcher.bin":
                found.append((prefix.replace("/", "_"), e.data))

    walk(root)
    found.sort(key=lambda item: item[0])

    png_dir = out_dir / "png"
    bin_dir = out_dir / f"o65m_{target_size}x{target_size}_argb8888_bin"
    png_dir.mkdir(parents=True, exist_ok=True)
    bin_dir.mkdir(parents=True, exist_ok=True)

    thumbs: List[Tuple[str, "Image.Image"]] = []
    for app_key, data in found:
        w, h, rgba = decode_lvgl_v9_i8(data)
        img = Image.frombytes("RGBA", (w, h), rgba)
        img.save(png_dir / f"{app_key}.png")

        resized = img.resize((target_size, target_size), Image.Resampling.LANCZOS)
        bin_bytes = encode_lvgl_v9_argb8888(resized.tobytes(), target_size, target_size)
        (bin_dir / f"{app_key}.bin").write_bytes(bin_bytes)
        thumbs.append((app_key, resized))

    # Build contact-sheet preview PNG
    cols = 8
    rows = (len(thumbs) + cols - 1) // cols
    cell_w, cell_h = 152, 168
    sheet = Image.new("RGBA", (cols * cell_w + 16, rows * cell_h + 44), (18, 20, 26, 255))
    draw = ImageDraw.Draw(sheet)
    draw.text(
        (16, 12),
        f"HyperOS 4 (grasslte OS4.0.196.0) MCU Launcher Icons ({len(thumbs)} decoded -> o65m {target_size}x{target_size} ARGB8888)",
        fill=(235, 240, 248, 255),
    )
    for idx, (label, icon) in enumerate(thumbs):
        r, c = divmod(idx, cols)
        x = 8 + c * cell_w + (cell_w - target_size) // 2
        y = 40 + r * cell_h + 6
        sheet.alpha_composite(icon, (x, y))
        short_label = label if len(label) <= 18 else label[:17] + "…"
        draw.text((8 + c * cell_w + 12, y + target_size + 6), short_label, fill=(200, 210, 224, 255))

    preview_path = out_dir / "hyperos4_icons_preview.png"
    sheet.save(preview_path)
    print(
        f"[ICONS] Decoded {len(thumbs)} launcher.bin icons -> {png_dir} & {bin_dir} "
        f"(preview: {preview_path})"
    )
    return preview_path



# ---------------------------------------------------------------------------
# 5. Patch o65m vela_system.bin/charging/ with HyperOS 4 57-frame animation
# ---------------------------------------------------------------------------

def patch_charging_anim(
    o65m_src: Path,
    grasslte_src: Path,
    out_bin: Path,
    preview_png: Optional[Path] = None,
    preview_gif: Optional[Path] = None,
) -> Path:
    try:
        from PIL import Image, ImageDraw
    except ImportError as exc:
        raise RuntimeError("Pillow (PIL) is required for --patch-charging") from exc

    from egmi_res_tool import decode_lvgl_v9_i8_any, encode_lvgl_v9_i8

    o65m_raw = load_bin_from_dir_or_zip(o65m_src, "vela_system.bin")
    os4_raw = load_bin_from_dir_or_zip(grasslte_src, "vela_system.bin")

    vol_name, o_root, _ = parse_romfs(o65m_raw, verify_checksums=True)
    _, g_root, _ = parse_romfs(os4_raw, verify_checksums=False)

    o_chg = o_root.get_dir("charging")
    g_chg = g_root.get_dir("charging")
    if o_chg is None or g_chg is None:
        raise ValueError("charging/ directory missing in vela_system.bin")

    sample_ids = {0, 14, 28, 42, 56}
    samples: Dict[int, Tuple["Image.Image", "Image.Image"]] = {}
    gif_frames: List["Image.Image"] = []

    replaced = 0
    old_total = 0
    new_total = 0

    for fid in range(57):
        fname = f"charge{fid}.bin"
        old_f = o_chg.get_file(fname)
        new_f = g_chg.get_file(fname)
        if old_f is None or new_f is None:
            raise FileNotFoundError(f"Expected charging frame {fname!r} missing")

        ow, oh, orgba, old_flags = decode_lvgl_v9_i8_any(old_f.data)
        gw, gh, grgba, _ = decode_lvgl_v9_i8_any(new_f.data)

        g_img = Image.frombytes("RGBA", (gw, gh), grgba).resize((ow, oh), Image.Resampling.LANCZOS)
        reencoded = encode_lvgl_v9_i8(g_img, compress=(old_flags == 8))

        # Round-trip decode verification
        rw, rh, rrgba, _ = decode_lvgl_v9_i8_any(reencoded)
        assert (rw, rh) == (ow, oh), f"{fname} round-trip dims mismatch"

        old_total += len(old_f.data)
        new_total += len(reencoded)
        o_chg.set_file(fname, reencoded, executable=old_f.executable)
        replaced += 1

        if preview_png is not None and fid in sample_ids:
            o_im = Image.frombytes("RGBA", (ow, oh), orgba).resize((224, 224), Image.Resampling.LANCZOS)
            r_im = Image.frombytes("RGBA", (rw, rh), rrgba).resize((224, 224), Image.Resampling.LANCZOS)
            samples[fid] = (o_im, r_im)
        if preview_gif is not None:
            bg = Image.new("RGBA", (232, 232), (0, 0, 0, 255))
            r_sm = Image.frombytes("RGBA", (rw, rh), rrgba).resize((232, 232), Image.Resampling.LANCZOS)
            bg.alpha_composite(r_sm)
            gif_frames.append(bg.convert("RGB"))

    rebuilt = build_romfs(vol_name, o_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    if len(rebuilt) > O65M_STOCK_SYSTEM_MAX_SIZE:
        raise ValueError(
            f"Rebuilt vela_system.bin ({len(rebuilt):,} B) exceeds stock ceiling "
            f"({O65M_STOCK_SYSTEM_MAX_SIZE:,} B)"
        )

    v_vol, _, v_stats = parse_romfs(rebuilt, verify_checksums=True)
    if v_stats["unaligned_files"] != 0:
        raise ValueError(f"Rebuilt vela_system.bin has {v_stats['unaligned_files']} unaligned files")

    out_bin.parent.mkdir(parents=True, exist_ok=True)
    out_bin.write_bytes(rebuilt)
    saved = len(o65m_raw) - len(rebuilt)
    print(
        f"[CHARGING] Built {out_bin} ({len(rebuilt):,} B / ceiling {O65M_STOCK_SYSTEM_MAX_SIZE:,} B, "
        f"saved={saved:,} B, frames={replaced}, raw_charging={old_total:,}->{new_total:,} B, "
        f"vol={v_vol!r}, sha256={sha256_short(rebuilt)})"
    )

    if preview_png is not None and samples:
        ordered = [samples[fid] for fid in sorted(samples)]
        fids = sorted(samples)
        sheet = Image.new("RGBA", (len(ordered) * 240 + 16, 2 * 260 + 48), (12, 14, 18, 255))
        draw = ImageDraw.Draw(sheet)
        draw.text(
            (16, 12),
            "Top: o65m 3.110.078 charging (464x464) | Bottom: Patched HyperOS 4 RLE-I8 (480x480 -> 464x464)",
            fill=(230, 238, 248, 255),
        )
        for idx, (fid, (o_im, r_im)) in enumerate(zip(fids, ordered)):
            x = 12 + idx * 240
            sheet.alpha_composite(o_im, (x, 44))
            draw.text((x + 6, 272), f"o65m charge{fid}.bin", fill=(180, 195, 210, 255))
            sheet.alpha_composite(r_im, (x, 300))
            draw.text((x + 6, 528), f"OS4 charge{fid}.bin", fill=(180, 195, 210, 255))
        preview_png.parent.mkdir(parents=True, exist_ok=True)
        sheet.save(preview_png)
        print(f"[CHARGING] Saved keyframe comparison -> {preview_png}")

    if preview_gif is not None and gif_frames:
        preview_gif.parent.mkdir(parents=True, exist_ok=True)
        gif_frames[0].save(
            preview_gif,
            save_all=True,
            append_images=gif_frames[1:],
            duration=40,
            loop=0,
            optimize=True,
        )
        print(f"[CHARGING] Saved animated GIF preview -> {preview_gif} ({preview_gif.stat().st_size:,} B)")

    return out_bin

# ---------------------------------------------------------------------------
# 6. Extract / port HyperOS 4 activities/os40anim/ (240x 480x480 RLE-I8)
# ---------------------------------------------------------------------------

def _get_os40anim_dir(root: RomfsDir) -> RomfsDir:
    act = root.get_dir(OS40ANIM_PARENT_DIR)
    if act is None:
        raise FileNotFoundError(
            f"{OS40ANIM_PARENT_DIR}/ directory missing in grasslte vela_misc.bin"
        )
    os40 = act.get_dir(OS40ANIM_DIR_NAME)
    if os40 is None:
        raise FileNotFoundError(
            f"{OS40ANIM_PARENT_DIR}/{OS40ANIM_DIR_NAME}/ directory missing in grasslte vela_misc.bin"
        )
    return os40


def extract_os40anim(
    grasslte_src: Path,
    out_dir: Path,
) -> Tuple[Path, Dict[str, object]]:
    """Extract `activities/os40anim/` frames from grasslte `vela_misc.bin`."""
    os4_raw = load_bin_from_dir_or_zip(grasslte_src, "vela_misc.bin")
    _, g_root, _ = parse_romfs(os4_raw, verify_checksums=False)
    os40_dir = _get_os40anim_dir(g_root)

    out_dir.mkdir(parents=True, exist_ok=True)
    files = sorted(
        (e for e in os40_dir.entries if isinstance(e, RomfsFile)),
        key=lambda e: e.name,
    )
    total_bytes = 0
    for f in files:
        if len(f.data) < 12:
            raise ValueError(f"os40anim frame {f.name!r} too short ({len(f.data)} B)")
        magic, cf, flags, w, h, _, _ = struct.unpack_from("<BBHHHHH", f.data, 0)
        if magic != LVGL_V9_MAGIC or cf != LV_COLOR_FORMAT_I8:
            raise ValueError(
                f"os40anim frame {f.name!r} unexpected LVGL header: "
                f"magic=0x{magic:02x} cf={cf} flags={flags}"
            )
        (out_dir / f.name).write_bytes(f.data)
        total_bytes += len(f.data)

    stats: Dict[str, object] = {
        "count": len(files),
        "total_bytes": total_bytes,
        "out_dir": str(out_dir),
    }
    print(
        f"[OS40ANIM] Extracted {len(files)} frames ({total_bytes:,} B / "
        f"{total_bytes / (1024 * 1024):.2f} MiB) -> {out_dir}"
    )
    return out_dir, stats


def patch_app_os40anim(
    o65m_src: Path,
    grasslte_src: Path,
    out_bin: Path,
    *,
    max_size: int = O65M_STOCK_APP_MAX_SIZE,
    export_dir: Optional[Path] = None,
) -> Path:
    """Port `activities/os40anim/` from grasslte `vela_misc.bin` into o65m `vela_app.bin`.

    Enforces strict `max_size` ceiling (stock o65m `vela_app.bin` = 97,461,248 B).
    """
    os4_misc_raw = load_bin_from_dir_or_zip(grasslte_src, "vela_misc.bin")
    _, g_root, _ = parse_romfs(os4_misc_raw, verify_checksums=False)
    g_os40 = _get_os40anim_dir(g_root)

    frames = sorted(
        (e for e in g_os40.entries if isinstance(e, RomfsFile)),
        key=lambda e: e.name,
    )
    raw_total = sum(len(f.data) for f in frames)

    if export_dir is not None:
        export_dir.mkdir(parents=True, exist_ok=True)
        for f in frames:
            (export_dir / f.name).write_bytes(f.data)

    o65m_app_raw = load_bin_from_dir_or_zip(o65m_src, "vela_app.bin")
    vol_name, o_root, _ = parse_romfs(o65m_app_raw, verify_checksums=True)

    o_act = o_root.get_dir(OS40ANIM_PARENT_DIR)
    if o_act is None:
        o_act = RomfsDir(name=OS40ANIM_PARENT_DIR)
        o_root.entries.append(o_act)

    o_os40 = o_act.get_dir(OS40ANIM_DIR_NAME)
    if o_os40 is None:
        o_os40 = RomfsDir(name=OS40ANIM_DIR_NAME)
        o_act.entries.append(o_os40)

    for f in frames:
        o_os40.set_file(f.name, f.data, executable=False)

    rebuilt = build_romfs(vol_name, o_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    if len(rebuilt) > max_size:
        overflow = len(rebuilt) - max_size
        raise ValueError(
            f"Rebuilt vela_app.bin with {OS40ANIM_PARENT_DIR}/{OS40ANIM_DIR_NAME}/ "
            f"({len(rebuilt):,} B) exceeds ceiling ({max_size:,} B) by {overflow:,} B "
            f"(raw os40anim: {len(frames)} frames, {raw_total:,} B)"
        )

    v_vol, _, v_stats = parse_romfs(rebuilt, verify_checksums=True)
    if v_stats["unaligned_files"] != 0:
        raise ValueError(f"Rebuilt vela_app.bin has {v_stats['unaligned_files']} unaligned files")

    out_bin.parent.mkdir(parents=True, exist_ok=True)
    out_bin.write_bytes(rebuilt)
    headroom = max_size - len(rebuilt)
    print(
        f"[OS40ANIM] Built {out_bin} ({len(rebuilt):,} B / ceiling {max_size:,} B, "
        f"headroom={headroom:,} B, frames={len(frames)}, raw={raw_total:,} B, "
        f"vol={v_vol!r}, sha256={sha256_short(rebuilt)})"
    )
    return out_bin


# ---------------------------------------------------------------------------
# 7. Inject HyperOS 4 Scientific Calculator RPK into o65m vela_quickapp.bin
# ---------------------------------------------------------------------------

def patch_quickapp_calculator_rpk(
    o65m_src: Path,
    grasslte_src: Path,
    out_bin: Path,
    *,
    debloat: bool = False,
    max_size: int = O65M_STOCK_QUICKAPP_MAX_SIZE,
    export_dir: Optional[Path] = None,
) -> Path:
    """Inject `com.example.calculator.vela.rpk` (v1.6.1) into o65m `vela_quickapp.bin`.

    Uses `transform_quickapp_romfs` with `prune_orphans=True` and strict `max_size`
    ceiling enforcement (`9,304,064 B` stock).
    """
    o65m_qa_raw = load_bin_from_dir_or_zip(o65m_src, "vela_quickapp.bin")
    with tempfile.TemporaryDirectory(prefix="os4_calc_rpk_") as td:
        rpk_dir = export_dir if export_dir is not None else Path(td)
        rpk_path = extract_calculator_rpk(grasslte_src, rpk_dir)
        rebuilt, notes = transform_quickapp_romfs(
            o65m_qa_raw,
            debloat=debloat,
            prune_orphans=True,
            inject_paths=[str(rpk_path)],
        )

    if len(rebuilt) > max_size:
        overflow = len(rebuilt) - max_size
        raise ValueError(
            f"Rebuilt vela_quickapp.bin ({len(rebuilt):,} B) exceeds stock ceiling "
            f"({max_size:,} B) by {overflow:,} B"
        )

    verify_info = verify_quickapp_romfs(rebuilt, max_size=max_size)
    out_bin.parent.mkdir(parents=True, exist_ok=True)
    out_bin.write_bytes(rebuilt)
    headroom = max_size - len(rebuilt)
    print(
        f"[QUICKAPP] Built {out_bin} ({len(rebuilt):,} B / ceiling {max_size:,} B, "
        f"headroom={headroom:,} B, apps={verify_info['app_count']}, "
        f"sha256={sha256_short(rebuilt)})"
    )
    for note in notes:
        print(note)
    return out_bin


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        description="Port HyperOS 4 (grasslte) MCU Vela assets to REDMI Watch 5 eSIM (o65m)."
    )
    parser.add_argument(
        "--grasslte",
        type=Path,
        required=True,
        help="Path to extracted grasslte bins/ directory or mcu_res_ota.zip",
    )
    parser.add_argument(
        "--o65m",
        type=Path,
        help="Path to o65m stock directory (with vela_*.bin) or 3.110.078.zip (required for patching actions)",
    )
    parser.add_argument(
        "--out-dir",
        type=Path,
        default=Path("hyperos4_port_out"),
        help="Output directory (default: ./hyperos4_port_out)",
    )
    parser.add_argument("--extract-rpk", action="store_true", help="Extract HyperOS 4 calculator RPK")
    parser.add_argument("--patch-misc", action="store_true", help="Patch o65m vela_misc.bin with OS4 sounds")
    parser.add_argument(
        "--include-new-sounds",
        "--include-extra-sounds",
        dest="include_extra_sounds",
        action="store_true",
        help="Also bundle deco.mp3 & deco_car.wav into patched vela_misc.bin (strict ceiling check)",
    )
    parser.add_argument("--patch-font", action="store_true", help="Patch o65m vela_font.bin with OS4 MiSans v4.009")
    parser.add_argument(
        "--no-extra-fonts",
        action="store_true",
        help="Do not add MiSans-SportVF.ttf & MiClockCondensed.ttf when patching vela_font.bin",
    )
    parser.add_argument("--extract-icons", action="store_true", help="Decode OS4 launcher icons to PNG + o65m .bin")
    parser.add_argument("--patch-charging", action="store_true", help="Patch o65m vela_system.bin with 57-frame OS4 charging animation")
    parser.add_argument(
        "--include-os40anim",
        action="store_true",
        help="Extract activities/os40anim/ (240 frames) from grasslte vela_misc.bin and port into o65m vela_app.bin (strict ceiling check)",
    )
    parser.add_argument(
        "--include-calculator-rpk",
        action="store_true",
        help="Inject com.example.calculator.vela.rpk (v1.6.1) into o65m vela_quickapp.bin (strict ceiling check)",
    )
    parser.add_argument(
        "--debloat-quickapp",
        action="store_true",
        help="Apply default quickapp debloat preset when used with --include-calculator-rpk",
    )
    parser.add_argument("--all", action="store_true", help="Run all 5 default porting tasks (opt-in Sprint 2 flags remain explicit)")

    args = parser.parse_args(argv)
    do_rpk = args.all or args.extract_rpk
    do_misc = args.all or args.patch_misc or args.include_extra_sounds
    do_font = args.all or args.patch_font
    do_icons = args.all or args.extract_icons
    do_charging = args.all or args.patch_charging
    do_os40anim = args.include_os40anim
    do_calc_rpk = args.include_calculator_rpk

    if not any((do_rpk, do_misc, do_font, do_icons, do_charging, do_os40anim, do_calc_rpk)):
        parser.error(
            "Specify at least one action (--extract-rpk, --patch-misc, --patch-font, "
            "--extract-icons, --patch-charging, --include-extra-sounds, "
            "--include-os40anim, --include-calculator-rpk, or --all)"
        )

    if (do_misc or do_font or do_charging or do_os40anim or do_calc_rpk) and args.o65m is None:
        parser.error(
            "--o65m is required for --patch-misc, --patch-font, --patch-charging, "
            "--include-extra-sounds, --include-os40anim, and --include-calculator-rpk"
        )

    out_dir: Path = args.out_dir
    out_dir.mkdir(parents=True, exist_ok=True)

    if do_rpk:
        extract_calculator_rpk(args.grasslte, out_dir / "quickapp")
    if do_misc:
        patch_misc_sounds(
            args.o65m,
            args.grasslte,
            out_dir / "patched_bins" / "vela_misc.bin",
            include_new_sounds=args.include_extra_sounds,
            export_dir=out_dir / "sounds",
        )
    if do_font:
        patch_font_romfs(
            args.o65m,
            args.grasslte,
            out_dir / "patched_bins" / "vela_font.bin",
            include_extra_fonts=not args.no_extra_fonts,
            export_dir=out_dir / "extra_fonts",
        )
    if do_icons:
        extract_hyperos4_icons(args.grasslte, out_dir / "icons")
    if do_charging:
        patch_charging_anim(
            args.o65m,
            args.grasslte,
            out_dir / "patched_bins" / "vela_system.bin",
            preview_png=out_dir / "charging" / "o65m_vs_hyperos4_charging_compare.png",
            preview_gif=out_dir / "charging" / "hyperos4_charging_preview.gif",
        )
    if do_os40anim:
        patch_app_os40anim(
            args.o65m,
            args.grasslte,
            out_dir / "patched_bins" / "vela_app.bin",
            export_dir=out_dir / "os40anim",
        )
    if do_calc_rpk:
        patch_quickapp_calculator_rpk(
            args.o65m,
            args.grasslte,
            out_dir / "patched_bins" / "vela_quickapp.bin",
            debloat=args.debloat_quickapp,
            export_dir=out_dir / "quickapp",
        )

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
