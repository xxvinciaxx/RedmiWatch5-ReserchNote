#!/usr/bin/env python3
"""
port_os4_widgets_health.py — Port HyperOS 4 (`grasslte`) health widgets into
REDMI Watch 5 eSIM (`o65m`, FW 3.110.078) `.res` containers.

Target containers (all untouched entries preserved byte-for-byte):
  - `activities.res`: 22 widget cards (`416x200` / `384x180`, RAW I8 flags=0x0000
    for zero-CPU swipe) + 3x `32x32` icons (`calories/intensity/step_32px.bin`).
  - `heartrate.res`: `heartrate_widget.bin` (416x200 RAW I8, bg + chart_bg at
    (28, 77)), `heartrate_widget_RTL.bin` (mirrored), `heartrate_12_dark.bin`
    (384x180 RLE I8).
  - `oxygen.res`: `oxygen_widget.bin` (416x200 RAW I8), `oxygen_widget_RTL.bin`
    (mirrored), `widget12_dark.bin` (384x180 RLE I8 from 352x176 source).
  - `sleep.res`: `widget12_dark.bin` / `widget12_light.bin` (384x180 RLE I8),
    `widget12_bg.bin` / `widget12_bg_rtl.bin` (416x200 RLE I8),
    `sleep_nodata.bin` (96x100), `sleep_reminder.bin` (96x96).
  - `pressure.res`: `pressure_widget_chartbg.bin` / `_rtl.bin` (416x200),
    `pressure_widget_emojibg.bin` / `_rtl.bin` (416x200), `widget_dark12.bin` /
    `widget_light12.bin` (384x180 from `pr_widget_preview13.bin`), and 8x `32x32`
    `emoji_*_{20,32}.bin` from `grasslte` `pressure/emoji_32/` (ARGB8888 cf=16).

Callable both as a library (`port_health_widgets(o65_res_map, grasslte_map, ...)`)
and as a standalone CLI.
"""

from __future__ import annotations

import argparse
import hashlib
import statistics
import struct
import sys
from pathlib import Path
from typing import Dict, List, Optional, Tuple

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from egmi_res_tool import (  # noqa: E402
    LVGL_V9_MAGIC,
    O65M_STOCK_APP_MAX_SIZE,
    bkdr1313,
    build_egmi_res,
    load_bin,
    parse_egmi_res,
    reorder_romfs_for_delta,
)
from os4_widget_compositor import (  # noqa: E402
    _require_pillow,
    decode_lvgl_v9_rgba,
    encode_lvgl_v9_i8,
    mirror_rtl,
    nine_slice_resize,
    precomposite_os4_card,
)
from patch_quickapp_romfs import (  # noqa: E402
    DATA_ALIGN,
    IMAGE_PAD_ALIGN,
    RomfsDir,
    build_romfs,
    parse_romfs,
)

HEALTH_RES_FILES: Tuple[str, ...] = (
    "activities.res",
    "heartrate.res",
    "oxygen.res",
    "sleep.res",
    "pressure.res",
)

# Subtle dark OLED card tints matching stock o65m metric accent families.
METRIC_CARD_TINTS: Dict[str, Tuple[int, int, int]] = {
    "calorie": (44, 21, 13),
    "intensity": (16, 40, 52),
    "stand": (17, 46, 28),
    "step": (48, 39, 16),
    "default": (18, 22, 28),
}

# Known activities.res widget card names mapped to metric tint family.
ACTIVITY_NAMED_CARDS: Dict[str, str] = {
    "widget/activity_dark12.bin": "default",
    "widget/activity_light12.bin": "default",
    "widget/calorie_light12.bin": "calorie",
    "widget/calorie_light12_ui20.bin": "calorie",
    "widget/calorie_light12_ui20_rtl.bin": "calorie",
    "widget/intensity_light12.bin": "intensity",
    "widget/intensity_light12_ui20.bin": "intensity",
    "widget/intensity_light12_ui20_rtl.bin": "intensity",
    "widget/stand_light12.bin": "stand",
    "widget/stand_light12_ui20.bin": "stand",
    "widget/stand_light12_ui20_rtl.bin": "stand",
    "widget/step_light12.bin": "step",
    "widget/step_light12_ui20.bin": "step",
    "widget/step_light12_ui20_rtl.bin": "step",
}

ACTIVITY_32PX_ICONS: Tuple[Tuple[str, str], ...] = (
    ("widget/calories_32px.bin", "activities/widget/calories_32px.bin"),
    ("widget/intensity_32px.bin", "activities/widget/intensity_32px.bin"),
    ("widget/step_32px.bin", "activities/widget/step_32px.bin"),
)

PRESSURE_EMOJI_MAP: Tuple[Tuple[str, str], ...] = (
    ("emoji_relax_20.bin", "pressure/emoji_32/pressure_relax.bin"),
    ("emoji_relax_32.bin", "pressure/emoji_32/pressure_relax.bin"),
    ("emoji_mild_20.bin", "pressure/emoji_32/pressure_mild.bin"),
    ("emoji_mild_32.bin", "pressure/emoji_32/pressure_mild.bin"),
    ("emoji_moderate_20.bin", "pressure/emoji_32/pressure_mid.bin"),
    ("emoji_moderate_32.bin", "pressure/emoji_32/pressure_mid.bin"),
    ("emoji_severe_20.bin", "pressure/emoji_32/pressure_severe.bin"),
    ("emoji_severe_32.bin", "pressure/emoji_32/pressure_severe.bin"),
)


def _lvgl_dims(payload: bytes) -> Optional[Tuple[int, int]]:
    if len(payload) < 12 or payload[0] != LVGL_V9_MAGIC:
        return None
    _, _, _, w, h, _, _ = struct.unpack_from("<BBHHHHH", payload, 0)
    return (w, h)


def _verify_entry_blob(blob: bytes, expected_w: int, expected_h: int, expected_flags: int) -> None:
    if len(blob) < 12 or blob[0] != LVGL_V9_MAGIC:
        raise ValueError("Encoded blob missing LVGL v9 magic")
    _, cf, flags, w, h, _, _ = struct.unpack_from("<BBHHHHH", blob, 0)
    if (w, h) != (expected_w, expected_h) or flags != expected_flags or cf != 10:
        raise ValueError(
            f"Verification mismatch: got cf={cf} flags=0x{flags:04x} {w}x{h}, "
            f"expected cf=10 flags=0x{expected_flags:04x} {expected_w}x{expected_h}"
        )



def _stock_alpha_mask(entries: Dict[int, bytes], key_hash: int) -> Optional["Image.Image"]:
    """Decode the stock o65m entry's alpha channel to match its exact squircle mask."""
    raw = entries.get(key_hash)
    if raw is None:
        return None
    try:
        m = decode_lvgl_v9_rgba(raw).getchannel("A")
        if m.getpixel((0, 0)) > 128:
            return None
        return m
    except Exception:
        return None


def _port_activities(
    res_data: bytes,
    g_map: Dict[str, bytes],
    *,
    dither: bool = True,
) -> Tuple[bytes, int]:
    """Port 22 widget cards (RAW I8) + 3x 32x32 icons into activities.res."""
    app_hash, entries = parse_egmi_res(res_data)
    new_entries = dict(entries)
    ported = 0

    bg_13_blob = g_map.get("activities/widget/widget_13_background.bin")
    prev_13_blob = g_map.get("activities/widget/widget_13_preview.bin")
    bg_13_img = decode_lvgl_v9_rgba(bg_13_blob) if bg_13_blob else None
    prev_13_img = decode_lvgl_v9_rgba(prev_13_blob) if prev_13_blob else None

    named_hash_to_tint = {bkdr1313(name): tint for name, tint in ACTIVITY_NAMED_CARDS.items()}
    named_hash_to_name = {bkdr1313(name): name for name in ACTIVITY_NAMED_CARDS}
    default_card_rgb: Optional[Tuple[int, int, int]] = None

    # Port all 22 widget cards of size (416, 200) or (384, 180) as RAW I8 (flags=0x0000).
    for h, old_pay in entries.items():
        dims = _lvgl_dims(old_pay)
        if dims not in ((416, 200), (384, 180)):
            continue
        tw, th = dims
        name = named_hash_to_name.get(h, "")
        tint_key = named_hash_to_tint.get(h, "default")
        bg_rgb = METRIC_CARD_TINTS[tint_key]

        # Choose foreground source: preview for light12/dark12 summary cards, bg for metric cards.
        if bg_13_img is None and prev_13_img is None:
            continue
        if tint_key == "default" and prev_13_img is not None and (tw, th) == (384, 180):
            fg = prev_13_img
        else:
            fg = bg_13_img if bg_13_img is not None else prev_13_img

        card = precomposite_os4_card(
            fg,
            tw,
            th,
            bg_rgb=bg_rgb,
            rim_alpha=28,
            corner_radius=36 if (tw, th) == (416, 200) else 32,
            stock_mask=_stock_alpha_mask(entries, h),
            fullbleed=(fg is not prev_13_img),
        )
        if name.endswith("_rtl.bin") or name.endswith("_RTL.bin"):
            card = mirror_rtl(card)

        if tint_key == "default" and (tw, th) == (416, 200) and default_card_rgb is None:
            default_card_rgb = card.getpixel((min(310, tw - 1), th // 2))[:3]

        blob = encode_lvgl_v9_i8(card, compress=False, dither=dither)
        _verify_entry_blob(blob, tw, th, 0)
        new_entries[h] = blob
        ported += 1

    # Port 3x 32x32 widget icons 1:1 from grasslte/activities/widget/.
    Image, _ = _require_pillow()
    for dst_name, src_key in ACTIVITY_32PX_ICONS:
        h = bkdr1313(dst_name)
        src_blob = g_map.get(src_key)
        if h not in entries or src_blob is None:
            continue
        icon = decode_lvgl_v9_rgba(src_blob)
        if icon.size != (32, 32):
            icon = icon.resize((32, 32), Image.Resampling.LANCZOS)
        blob = encode_lvgl_v9_i8(icon, compress=False, dither=dither)
        _verify_entry_blob(blob, 32, 32, 0)
        new_entries[h] = blob
        ported += 1

    # Recolor the 144x70 rainbow-arc stencil mask (0x0b26e9c9) from stock dark blue-slate
    # (25, 31, 36) to the exact OS4 default 416x200 card RGB so the stencil blends seamlessly
    # into the card while preserving every pixel's anti-aliased alpha edge.
    stencil_hash = 0x0B26E9C9
    if stencil_hash in entries and default_card_rgb is not None:
        stencil_dims = _lvgl_dims(entries[stencil_hash])
        if stencil_dims == (144, 70):
            st_in = decode_lvgl_v9_rgba(entries[stencil_hash])
            st_out = Image.new("RGBA", st_in.size, (0, 0, 0, 0))
            in_px = st_in.load()
            out_px = st_out.load()
            tr, tg, tb = default_card_rgb
            for sy in range(st_in.height):
                for sx in range(st_in.width):
                    _, _, _, sa = in_px[sx, sy]
                    if sa > 0:
                        out_px[sx, sy] = (tr, tg, tb, sa)
            st_blob = encode_lvgl_v9_i8(st_out, compress=True, dither=False)
            _verify_entry_blob(st_blob, 144, 70, 0x0008)
            new_entries[stencil_hash] = st_blob
            ported += 1

    return build_egmi_res(app_hash, new_entries), ported


def _port_heartrate(
    res_data: bytes,
    g_map: Dict[str, bytes],
    *,
    dither: bool = True,
) -> Tuple[bytes, int]:
    """Port heartrate_widget.bin (416x200 RAW I8), _RTL.bin, and heartrate_12_dark.bin (384x180 RLE I8)."""
    app_hash, entries = parse_egmi_res(res_data)
    new_entries = dict(entries)
    ported = 0

    bg_blob = g_map.get("heartrate/icon/hr_widget_13_bg.bin")
    chart_blob = g_map.get("heartrate/icon/chart_bg.bin")
    if bg_blob is not None:
        Image, ImageDraw = _require_pillow()
        from PIL import ImageChops, ImageFilter

        bg_img = decode_lvgl_v9_rgba(bg_blob)
        h_ltr = bkdr1313("heartrate_widget.bin")
        hr_mask = _stock_alpha_mask(entries, h_ltr)
        if hr_mask is None or hr_mask.size != (416, 200):
            m_hi = Image.new("L", (832, 400), 0)
            ImageDraw.Draw(m_hi).rounded_rectangle((0, 0, 831, 399), radius=72, fill=255)
            hr_mask = m_hi.resize((416, 200), Image.Resampling.LANCZOS)

        # Sample clean interior vertical crimson gradient (avoiding pill-edge heart-aura smear).
        bg_rgba = bg_img.convert("RGBA")
        sw, sh = bg_rgba.size
        bpx = bg_rgba.load()
        x0 = max(0, sw // 5)
        x1 = max(x0 + 1, sw // 2)
        y0 = 6 if sh >= 24 else 0
        y1 = (sh - 6) if sh >= 24 else sh
        grad_rows = []
        for y in range(y0, y1):
            rs, gs, bs = [], [], []
            for x in range(x0, x1):
                r, g, b, a = bpx[x, y]
                if a >= 200:
                    rs.append(r); gs.append(g); bs.append(b)
            if rs:
                grad_rows.append((int(statistics.median(rs)), int(statistics.median(gs)), int(statistics.median(bs))))
        if grad_rows:
            g_strip = Image.new("RGBA", (1, len(grad_rows)), (0, 0, 0, 255))
            for idx_y, (r, g, b) in enumerate(grad_rows):
                g_strip.putpixel((0, idx_y), (r, g, b, 255))
            card = g_strip.resize((416, 200), Image.Resampling.LANCZOS)
        else:
            card = Image.new("RGBA", (416, 200), (48, 8, 16, 255))

        # Smooth right-side radial crimson aura (replaces smeared pill-edge heart glow).
        glow = Image.new("RGBA", (416, 200), (0, 0, 0, 0))
        glpx = glow.load()
        for gy in range(200):
            dy = (gy - 96.0) / 115.0
            dy2 = dy * dy
            if dy2 >= 1.0:
                continue
            for gx in range(195, 416):
                dx = (gx - 336.0) / 135.0
                d2 = dx * dx + dy2
                if d2 < 1.0:
                    v = (1.0 - d2) ** 2
                    glpx[gx, gy] = (175, 18, 42, int(round(62 * v)))
        card = Image.alpha_composite(card, glow)

        # Keep only feathered vertical grid bars from chart_bg (drop flat dark rectangle tint).
        if chart_blob is not None:
            chart_img = decode_lvgl_v9_rgba(chart_blob).convert("RGBA")
            cpx = chart_img.load()
            cw, ch = chart_img.size
            clean_chart = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
            ccpx = clean_chart.load()
            for cy in range(ch):
                vy = min(1.0, min(cy, ch - 1 - cy) / 8.0) if ch > 16 else 1.0
                for cx in range(cw):
                    _, _, _, ca = cpx[cx, cy]
                    if ca >= 24:
                        vx = min(1.0, min(cx, cw - 1 - cx) / 12.0) if cw > 24 else 1.0
                        na = int(round(22 * vy * vx))
                        if na > 0:
                            ccpx[cx, cy] = (255, 110, 130, na)
            card.alpha_composite(clean_chart, (28, 77))

        # Apply subtle OS4 inner rim + exact stock squircle mask.
        edge = ImageChops.subtract(hr_mask, hr_mask.filter(ImageFilter.MinFilter(3)))
        rim_ov = Image.new("RGBA", (416, 200), (255, 255, 255, 0))
        rim_ov.putalpha(edge.point(lambda p: (p * 26) // 255))
        card = Image.alpha_composite(card, rim_ov)
        card.putalpha(hr_mask)
        if h_ltr in entries:
            blob = encode_lvgl_v9_i8(card, compress=False, dither=dither)
            _verify_entry_blob(blob, 416, 200, 0)
            new_entries[h_ltr] = blob
            ported += 1

        h_rtl = bkdr1313("heartrate_widget_RTL.bin")
        if h_rtl in entries:
            blob_rtl = encode_lvgl_v9_i8(mirror_rtl(card), compress=False, dither=dither)
            _verify_entry_blob(blob_rtl, 416, 200, 0)
            new_entries[h_rtl] = blob_rtl
            ported += 1

        h_dark12 = bkdr1313("heartrate_12_dark.bin")
        if h_dark12 in entries:
            dark_src = g_map.get("heartrate/icon/hr_widget_preview13.bin")
            dark_img = decode_lvgl_v9_rgba(dark_src) if dark_src else bg_img
            card12 = precomposite_os4_card(
                dark_img,
                384,
                180,
                bg_rgb=(18, 22, 28),
                rim_alpha=28,
                corner_radius=32,
                stock_mask=_stock_alpha_mask(entries, h_dark12),
                fullbleed=(dark_src is None),
            )
            blob12 = encode_lvgl_v9_i8(card12, compress=True, dither=dither)
            _verify_entry_blob(blob12, 384, 180, 0x0008)
            new_entries[h_dark12] = blob12
            ported += 1

    return build_egmi_res(app_hash, new_entries), ported


def _port_oxygen(
    res_data: bytes,
    g_map: Dict[str, bytes],
    *,
    dither: bool = True,
) -> Tuple[bytes, int]:
    """Port oxygen_widget.bin (416x200 RAW I8), _RTL.bin, and widget12_dark.bin (384x180 RLE I8)."""
    app_hash, entries = parse_egmi_res(res_data)
    new_entries = dict(entries)
    ported = 0

    bg_blob = g_map.get("oxygen/icon/bg_widget13.bin")
    chart_blob = g_map.get("oxygen/icon/chart_bg.bin")
    if bg_blob is not None:
        bg_img = decode_lvgl_v9_rgba(bg_blob)
        h_ltr = bkdr1313("oxygen_widget.bin")
        card = precomposite_os4_card(
            bg_img,
            416,
            200,
            bg_rgb=(18, 22, 28),
            rim_alpha=28,
            corner_radius=36,
            stock_mask=_stock_alpha_mask(entries, h_ltr),
            fullbleed=True,
        )
        if chart_blob is not None:
            chart_img = decode_lvgl_v9_rgba(chart_blob)
            card.alpha_composite(chart_img, (28, 77))
        if h_ltr in entries:
            blob = encode_lvgl_v9_i8(card, compress=False, dither=dither)
            _verify_entry_blob(blob, 416, 200, 0)
            new_entries[h_ltr] = blob
            ported += 1

        h_rtl = bkdr1313("oxygen_widget_RTL.bin")
        if h_rtl in entries:
            blob_rtl = encode_lvgl_v9_i8(mirror_rtl(card), compress=False, dither=dither)
            _verify_entry_blob(blob_rtl, 416, 200, 0)
            new_entries[h_rtl] = blob_rtl
            ported += 1

    dark12_blob = g_map.get("oxygen/icon/widget12_dark.bin")
    h_dark12 = bkdr1313("widget12_dark.bin")
    if dark12_blob is not None and h_dark12 in entries:
        dark12_img = decode_lvgl_v9_rgba(dark12_blob)
        card12 = precomposite_os4_card(
            dark12_img,
            384,
            180,
            bg_rgb=(18, 22, 28),
            rim_alpha=28,
            corner_radius=32,
            stock_mask=_stock_alpha_mask(entries, h_dark12),
            fullbleed=False,
        )
        blob12 = encode_lvgl_v9_i8(card12, compress=True, dither=dither)
        _verify_entry_blob(blob12, 384, 180, 0x0008)
        new_entries[h_dark12] = blob12
        ported += 1

    return build_egmi_res(app_hash, new_entries), ported


def _port_sleep(
    res_data: bytes,
    g_map: Dict[str, bytes],
    *,
    dither: bool = True,
) -> Tuple[bytes, int]:
    """Port widget12_dark/light (384x180), widget12_bg/_rtl (416x200), sleep_nodata (96x100), sleep_reminder (96x96)."""
    Image, _ = _require_pillow()
    app_hash, entries = parse_egmi_res(res_data)
    new_entries = dict(entries)
    ported = 0

    for name, g_key in (
        ("widget12_dark.bin", "sleep/icon/widget12_dark.bin"),
        ("widget12_light.bin", "sleep/icon/widget12_light.bin"),
    ):
        h = bkdr1313(name)
        src_blob = g_map.get(g_key)
        if h not in entries or src_blob is None:
            continue
        src_img = decode_lvgl_v9_rgba(src_blob)
        card12 = precomposite_os4_card(
            src_img,
            384,
            180,
            bg_rgb=(18, 22, 28),
            rim_alpha=28,
            corner_radius=32,
            stock_mask=_stock_alpha_mask(entries, h),
            fullbleed=False,
        )
        blob = encode_lvgl_v9_i8(card12, compress=True, dither=dither)
        _verify_entry_blob(blob, 384, 180, 0x0008)
        new_entries[h] = blob
        ported += 1

    # Use clean blank OS4 sleep background only (never sleep_widget_preview13.bin which has baked demo text).
    bg_blob = (
        g_map.get("sleep/widget/widget_bg.bin")
        or g_map.get("sleep/widget/sleep_widget_bg12.bin")
    )
    if bg_blob is not None:
        h_bg = bkdr1313("widget12_bg.bin")
        bg_img = decode_lvgl_v9_rgba(bg_blob)
        card = precomposite_os4_card(
            bg_img,
            416,
            200,
            bg_rgb=(18, 22, 42),
            rim_alpha=28,
            corner_radius=36,
            stock_mask=_stock_alpha_mask(entries, h_bg),
            fullbleed=True,
        )
        if h_bg in entries:
            blob = encode_lvgl_v9_i8(card, compress=True, dither=dither)
            _verify_entry_blob(blob, 416, 200, 0x0008)
            new_entries[h_bg] = blob
            ported += 1
        h_bg_rtl = bkdr1313("widget12_bg_rtl.bin")
        if h_bg_rtl in entries:
            blob_rtl = encode_lvgl_v9_i8(mirror_rtl(card), compress=True, dither=dither)
            _verify_entry_blob(blob_rtl, 416, 200, 0x0008)
            new_entries[h_bg_rtl] = blob_rtl
            ported += 1

    for name, g_key, (tw, th) in (
        ("sleep_nodata.bin", "sleep/icon/sleep_nodata.bin", (96, 100)),
        ("sleep_reminder.bin", "sleep/icon/sleep_reminder.bin", (96, 96)),
    ):
        h = bkdr1313(name)
        src_blob = g_map.get(g_key)
        if h not in entries or src_blob is None:
            continue
        icon = decode_lvgl_v9_rgba(src_blob)
        if icon.size != (tw, th):
            icon = icon.resize((tw, th), Image.Resampling.LANCZOS)
        blob = encode_lvgl_v9_i8(icon, compress=True, dither=dither)
        _verify_entry_blob(blob, tw, th, 0x0008)
        new_entries[h] = blob
        ported += 1

    return build_egmi_res(app_hash, new_entries), ported


def _port_pressure(
    res_data: bytes,
    g_map: Dict[str, bytes],
    *,
    dither: bool = True,
) -> Tuple[bytes, int]:
    """Port pressure widget cards (416x200 / 384x180) and crisp 32x32 emoji icons."""
    Image, _ = _require_pillow()
    app_hash, entries = parse_egmi_res(res_data)
    new_entries = dict(entries)
    ported = 0

    # Live 416x200 cards MUST use clean blank press_widget_bg12.bin (never preview13 with baked smiley+"12").
    pr_bg_blob = g_map.get("pressure/icon/press_widget_bg12.bin")
    pr_prev_blob = g_map.get("pressure/icon/pr_widget_preview13.bin")
    emoji_prev_blob = g_map.get("pressure/icon/emoji_widget_preview13.bin") or pr_prev_blob

    if pr_bg_blob is not None:
        pr_bg_img = decode_lvgl_v9_rgba(pr_bg_blob)
        h_chart = bkdr1313("pressure_widget_chartbg.bin")
        chart_card = precomposite_os4_card(
            pr_bg_img,
            416,
            200,
            bg_rgb=(14, 30, 28),
            rim_alpha=28,
            corner_radius=36,
            stock_mask=_stock_alpha_mask(entries, h_chart),
            fullbleed=True,
        )
        for name, img in (
            ("pressure_widget_chartbg.bin", chart_card),
            ("pressure_widget_chartbg_rtl.bin", mirror_rtl(chart_card)),
            ("pressure_widget_emojibg.bin", chart_card),
            ("pressure_widget_emojibg_rtl.bin", mirror_rtl(chart_card)),
        ):
            h = bkdr1313(name)
            if h in entries:
                blob = encode_lvgl_v9_i8(img, compress=True, dither=dither)
                _verify_entry_blob(blob, 416, 200, 0x0008)
                new_entries[h] = blob
                ported += 1

    # Picker previews (384x180) use the preview13 thumbnails with stock o65m mask.
    for name, src_blob in (
        ("widget_dark12.bin", pr_prev_blob),
        ("widget_light12.bin", emoji_prev_blob),
    ):
        h = bkdr1313(name)
        if h not in entries or src_blob is None:
            continue
        prev_img = decode_lvgl_v9_rgba(src_blob)
        card12 = precomposite_os4_card(
            prev_img,
            384,
            180,
            bg_rgb=(14, 30, 28),
            rim_alpha=28,
            corner_radius=32,
            stock_mask=_stock_alpha_mask(entries, h),
            fullbleed=False,
        )
        blob = encode_lvgl_v9_i8(card12, compress=True, dither=dither)
        _verify_entry_blob(blob, 384, 180, 0x0008)
        new_entries[h] = blob
        ported += 1

    for dst_name, src_key in PRESSURE_EMOJI_MAP:
        h = bkdr1313(dst_name)
        src_blob = g_map.get(src_key)
        if h not in entries or src_blob is None:
            continue
        icon = decode_lvgl_v9_rgba(src_blob)
        if icon.size != (32, 32):
            icon = icon.resize((32, 32), Image.Resampling.LANCZOS)
        blob = encode_lvgl_v9_i8(icon, compress=True, dither=dither)
        _verify_entry_blob(blob, 32, 32, 0x0008)
        new_entries[h] = blob
        ported += 1

    return build_egmi_res(app_hash, new_entries), ported


def port_health_widgets(
    o65_res_map: Dict[str, bytes],
    grasslte_map: Dict[str, bytes],
    *,
    dither: bool = True,
    stats: Optional[Dict[str, Dict[str, int]]] = None,
) -> Dict[str, bytes]:
    """Port HyperOS 4 health widgets into the 5 target `.res` containers.

    Args:
        o65_res_map: Mapping of `.res` filename -> raw EGMI container bytes.
        grasslte_map: Mapping of `grasslte` RomFS relative path -> raw file bytes.
        dither: Apply Floyd-Steinberg dithering when quantizing to I8.
        stats: Optional dict populated in-place with per-file metrics
            (`ported_entries`, `old_size`, `new_size`, `delta`).

    Returns:
        Dict of updated `.res` filename -> rebuilt EGMI container bytes.
    """
    handlers = {
        "activities.res": _port_activities,
        "heartrate.res": _port_heartrate,
        "oxygen.res": _port_oxygen,
        "sleep.res": _port_sleep,
        "pressure.res": _port_pressure,
    }

    out: Dict[str, bytes] = {}
    for res_name, fn in handlers.items():
        if res_name not in o65_res_map:
            continue
        orig = o65_res_map[res_name]
        rebuilt, count = fn(orig, grasslte_map, dither=dither)
        out[res_name] = rebuilt
        if stats is not None:
            stats[res_name] = {
                "ported_entries": count,
                "old_size": len(orig),
                "new_size": len(rebuilt),
                "delta": len(rebuilt) - len(orig),
            }
    return out


def _walk_romfs(d: RomfsDir, prefix: str = "") -> Dict[str, bytes]:
    res: Dict[str, bytes] = {}
    for e in d.entries:
        p = f"{prefix}/{e.name}" if prefix else e.name
        if isinstance(e, RomfsDir):
            res.update(_walk_romfs(e, p))
        else:
            res[p] = e.data
    return res


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Port HyperOS 4 health widgets into o65m vela_app.bin .res containers."
    )
    parser.add_argument("--o65m", type=Path, required=True, help="Input o65m vela_app.bin (or zip)")
    parser.add_argument("--grasslte", type=Path, required=True, help="Input grasslte vela_app.bin (or zip)")
    parser.add_argument("--out", type=Path, required=True, help="Output patched vela_app.bin")
    parser.add_argument("--no-dither", action="store_true", help="Disable Floyd-Steinberg dithering")
    args = parser.parse_args()

    o_raw = load_bin(args.o65m, "vela_app.bin")
    g_raw = load_bin(args.grasslte, "vela_app.bin")

    vol_name, o_root, _ = parse_romfs(o_raw, verify_checksums=True)
    _, g_root, _ = parse_romfs(g_raw, verify_checksums=False)

    o_res_map: Dict[str, bytes] = {}
    for name in HEALTH_RES_FILES:
        rf = o_root.get_file(name)
        if rf is not None:
            o_res_map[name] = rf.data

    g_map = _walk_romfs(g_root)
    stats: Dict[str, Dict[str, int]] = {}
    updated = port_health_widgets(o_res_map, g_map, dither=not args.no_dither, stats=stats)

    total_ported = 0
    total_delta = 0
    for name, new_data in updated.items():
        rf = o_root.get_file(name)
        o_root.set_file(name, new_data, executable=rf.executable if rf else False)
        st = stats[name]
        total_ported += st["ported_entries"]
        total_delta += st["delta"]
        print(
            f"[OS4_HEALTH] {name}: ported={st['ported_entries']}, "
            f"{st['old_size']:,} B -> {st['new_size']:,} B (delta={st['delta']:+,} B)"
        )

    reorder_romfs_for_delta(o_root)
    rebuilt = build_romfs(vol_name, o_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    if len(rebuilt) > O65M_STOCK_APP_MAX_SIZE:
        raise ValueError(
            f"Rebuilt vela_app.bin ({len(rebuilt):,} B) exceeds stock ceiling "
            f"({O65M_STOCK_APP_MAX_SIZE:,} B)"
        )

    _, _, v_stats = parse_romfs(rebuilt, verify_checksums=True)
    if v_stats["unaligned_files"] != 0:
        raise ValueError(f"Rebuilt vela_app.bin has {v_stats['unaligned_files']} unaligned files")

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(rebuilt)
    sha = hashlib.sha256(rebuilt).hexdigest()[:12]
    print(
        f"[OS4_HEALTH] Built {args.out} ({len(rebuilt):,} B, total_ported={total_ported}, "
        f"res_delta={total_delta:+,} B, sha256={sha})"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
