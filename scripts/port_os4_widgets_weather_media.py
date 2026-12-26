#!/usr/bin/env python3
"""
port_os4_widgets_weather_media.py — HyperOS 4 (grasslte) Weather & Media widget
asset porter for REDMI Watch 5 eSIM (`o65m`, FW 3.110.078).

Ports selected widget backgrounds, preview cards, suntime curves, icons, and
media playback widget assets into `weather.res` and `media.res` using
`egmi_res_tool.py`'s exact EGMI container and LVGL v9 I8/RLE-1 codec while
leaving all untouched entries byte-for-byte identical.

Public API:
  port_weather_media_widgets(o65_res_map, grasslte_map, ...) -> dict[str, bytes]
"""

from __future__ import annotations

import argparse
import hashlib
import math
import statistics
import struct
import sys
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

from PIL import Image, ImageDraw, ImageOps

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from os4_widget_compositor import extract_fullbleed_os4_surface, precomposite_os4_card  # noqa: E402
from egmi_res_tool import (  # noqa: E402
    LV_COLOR_FORMAT_I8,
    LV_IMAGE_COMPRESS_RLE,
    LV_IMAGE_FLAGS_COMPRESSED,
    LVGL_V9_MAGIC,
    bkdr1313,
    build_egmi_res,
    decode_lvgl_v9_i8_any,
    encode_lvgl_v9_i8,
    load_bin,
    lv_rle_compress,
    parse_egmi_res,
)
from patch_quickapp_romfs import RomfsDir, parse_romfs  # noqa: E402

LV_COLOR_FORMAT_ARGB8888 = 16

# ---------------------------------------------------------------------------
# Asset mapping tables
# ---------------------------------------------------------------------------

# 44 o65m `weather.res` widget/bg_*.bin (416x200, RLE-I8) <- grasslte bg2/c_*.bin (416x176)
WEATHER_WIDGET_BG_MAP: Tuple[Tuple[str, str], ...] = (
    ("widget/bg_clear_m1.bin", "weather/widget/bg2/c_clear4.bin"),
    ("widget/bg_clear_m2.bin", "weather/widget/bg2/c_clear5.bin"),
    ("widget/bg_clear_d1.bin", "weather/widget/bg2/c_clear8.bin"),
    ("widget/bg_clear_d2.bin", "weather/widget/bg2/c_clear9.bin"),
    ("widget/bg_clear_a1.bin", "weather/widget/bg2/c_clear12.bin"),
    ("widget/bg_clear_a2.bin", "weather/widget/bg2/c_clear13.bin"),
    ("widget/bg_clear_n1.bin", "weather/widget/bg2/c_clear0.bin"),
    ("widget/bg_clear_n2.bin", "weather/widget/bg2/c_clear1.bin"),
    ("widget/bg_cloudy_m1.bin", "weather/widget/bg2/c_cloudy4.bin"),
    ("widget/bg_cloudy_m2.bin", "weather/widget/bg2/c_cloudy5.bin"),
    ("widget/bg_cloudy_d1.bin", "weather/widget/bg2/c_cloudy8.bin"),
    ("widget/bg_cloudy_d2.bin", "weather/widget/bg2/c_cloudy9.bin"),
    ("widget/bg_cloudy_a1.bin", "weather/widget/bg2/c_cloudy12.bin"),
    ("widget/bg_cloudy_a2.bin", "weather/widget/bg2/c_cloudy13.bin"),
    ("widget/bg_cloudy_n1.bin", "weather/widget/bg2/c_cloudy0.bin"),
    ("widget/bg_cloudy_n2.bin", "weather/widget/bg2/c_cloudy1.bin"),
    ("widget/bg_fog_d.bin", "weather/widget/bg2/c_fog1.bin"),
    ("widget/bg_fog_n.bin", "weather/widget/bg2/c_fog0.bin"),
    ("widget/bg_hail_d.bin", "weather/widget/bg2/c_hrain1.bin"),
    ("widget/bg_hail_n.bin", "weather/widget/bg2/c_hrain0.bin"),
    ("widget/bg_haze_d.bin", "weather/widget/bg2/c_haze1.bin"),
    ("widget/bg_haze_n.bin", "weather/widget/bg2/c_haze0.bin"),
    ("widget/bg_hrain_d.bin", "weather/widget/bg2/c_hrain1.bin"),
    ("widget/bg_hrain_n.bin", "weather/widget/bg2/c_hrain0.bin"),
    ("widget/bg_hsnow_d.bin", "weather/widget/bg2/c_hsnow1.bin"),
    ("widget/bg_hsnow_n.bin", "weather/widget/bg2/c_hsnow0.bin"),
    ("widget/bg_mrain_d.bin", "weather/widget/bg2/c_rain1.bin"),
    ("widget/bg_mrain_n.bin", "weather/widget/bg2/c_rain0.bin"),
    ("widget/bg_msnow_d.bin", "weather/widget/bg2/c_snow1.bin"),
    ("widget/bg_msnow_n.bin", "weather/widget/bg2/c_snow0.bin"),
    ("widget/bg_native_d.bin", "weather/widget/bg2/c_native1.bin"),
    ("widget/bg_native_n.bin", "weather/widget/bg2/c_native0.bin"),
    ("widget/bg_rainsnow_d.bin", "weather/widget/bg2/c_srain1.bin"),
    ("widget/bg_rainsnow_n.bin", "weather/widget/bg2/c_srain0.bin"),
    ("widget/bg_sand_d.bin", "weather/widget/bg2/c_sand1.bin"),
    ("widget/bg_sand_n.bin", "weather/widget/bg2/c_sand0.bin"),
    ("widget/bg_srain_d.bin", "weather/widget/bg2/c_srain1.bin"),
    ("widget/bg_srain_n.bin", "weather/widget/bg2/c_srain0.bin"),
    ("widget/bg_ssnow_d.bin", "weather/widget/bg2/c_ssnow1.bin"),
    ("widget/bg_ssnow_n.bin", "weather/widget/bg2/c_ssnow0.bin"),
    ("widget/bg_storm_d.bin", "weather/widget/bg2/c_storm1.bin"),
    ("widget/bg_storm_n.bin", "weather/widget/bg2/c_storm0.bin"),
    ("widget/bg_thunder_d.bin", "weather/widget/bg2/c_thunder1.bin"),
    ("widget/bg_thunder_n.bin", "weather/widget/bg2/c_thunder0.bin"),
)

# 4 o65m `weather.res` preview cards (384x180, RLE-I8) <- grasslte widget_*.bin (416x288)
WEATHER_WIDGET_PREVIEW_MAP: Tuple[Tuple[str, str], ...] = (
    ("widget/weather_latest_light12_preview.bin", "weather/widget/widget_latest.bin"),
    ("widget/weather_hourly_light12_preview.bin", "weather/widget/widget_hour.bin"),
    ("widget/weather_day_light12_preview.bin", "weather/widget/widget_week.bin"),
    ("widget/weather_suntime_light12_preview.bin", "weather/widget/widget_suntime.bin"),
)

# 4 remaining unported `weather.res` widget icons
WEATHER_WIDGET_ICON_MAP: Tuple[Tuple[str, str, Tuple[int, int]], ...] = (
    ("widget/wf1_wind.bin", "weather/widget_w/wind.bin", (64, 50)),
    ("widget/wf2_wind.bin", "weather/widget_w/wind.bin", (32, 32)),
    ("widget/water_drop.bin", "weather/widget_w/hum.bin", (32, 32)),
    ("widget/wind.bin", "weather/widget_w/wind.bin", (32, 32)),
)

# 9 o65m `weather.res` suntime curve cards (416x200, RLE-I8) <- grasslte bg6/g_sunrise*.bin (416x112 ARGB8888)
WEATHER_SUNTIME_CURVE_MAP: Tuple[Tuple[str, str], ...] = (
    ("widget/suntime_curve.bin", "weather/widget/bg6/g_sunrise4.bin"),
    ("widget/suntime_curve0.bin", "weather/widget/bg6/g_sunrise0.bin"),
    ("widget/suntime_curve1.bin", "weather/widget/bg6/g_sunrise2.bin"),
    ("widget/suntime_curve2.bin", "weather/widget/bg6/g_sunrise4.bin"),
    ("widget/suntime_curve3.bin", "weather/widget/bg6/g_sunrise6.bin"),
    ("widget/suntime_curve4.bin", "weather/widget/bg6/g_sunrise8.bin"),
    ("widget/suntime_curve5.bin", "weather/widget/bg6/g_sunrise10.bin"),
    ("widget/suntime_curve6.bin", "weather/widget/bg6/g_sunrise12.bin"),
    ("widget/suntime_curve7.bin", "weather/widget/bg6/g_sunrise16.bin"),
)

# Direct `media.res` widget icon/preview mappings
MEDIA_WIDGET_MAP: Tuple[Tuple[str, str, Tuple[int, int]], ...] = (
    ("widget12_light_arc_bg.bin", "media/widget/btn_bg_arc.bin", (112, 112)),
    ("wgt12_h_play.bin", "media/widget/btn_play_light.bin", (80, 80)),
    ("wgt12_h_pause.bin", "media/widget/btn_pause_light.bin", (80, 80)),
    ("widget_light12.bin", "media/widget_light12.bin", (384, 180)),
)

# 4 OS4 dark-glass tinted variants derived from grasslte `media/widget/widget13_bg_play.bin` (416x176)
MEDIA_WIDGET_BG_SOURCE = "media/widget/widget13_bg_play.bin"
MEDIA_WIDGET_BG_VARIANTS: Tuple[Tuple[str, Tuple[int, int, int], float], ...] = (
    ("widget12_light_bg_1.bin", (18, 48, 42), 0.28),   # emerald dark-glass
    ("widget12_light_bg_2.bin", (20, 38, 68), 0.34),   # sapphire dark-glass
    ("widget12_light_bg_3.bin", (48, 28, 62), 0.34),   # violet dark-glass
    ("widget12_light_bg_4.bin", (58, 34, 24), 0.32),   # amber dark-glass
)


# ---------------------------------------------------------------------------
# Image decoding & encoding helpers
# ---------------------------------------------------------------------------

def decode_lvgl_v9_to_pil(data: bytes) -> Image.Image:
    """Decode LVGL v9 I8 (`cf=10`, raw or RLE) or ARGB8888 (`cf=16`, raw) to PIL RGBA."""
    if len(data) < 12 or data[0] != LVGL_V9_MAGIC:
        raise ValueError("Invalid LVGL v9 header")
    _, cf, flags, w, h, stride, _ = struct.unpack_from("<BBHHHHH", data, 0)
    if cf == LV_COLOR_FORMAT_I8:
        rw, rh, rgba, _ = decode_lvgl_v9_i8_any(data)
        return Image.frombytes("RGBA", (rw, rh), rgba)
    if cf == LV_COLOR_FORMAT_ARGB8888 and flags == 0:
        body = data[12:]
        if len(body) < stride * h:
            raise ValueError(f"Truncated ARGB8888 body: {len(body)} < {stride * h}")
        rgba = bytearray(w * h * 4)
        for y in range(h):
            row = body[y * stride : y * stride + w * 4]
            dst = y * w * 4
            rgba[dst : dst + w * 4 : 4] = row[2::4]
            rgba[dst + 1 : dst + w * 4 : 4] = row[1::4]
            rgba[dst + 2 : dst + w * 4 : 4] = row[0::4]
            rgba[dst + 3 : dst + w * 4 : 4] = row[3::4]
        return Image.frombytes("RGBA", (w, h), bytes(rgba))
    raise ValueError(f"Unsupported LVGL v9 image format: cf={cf} flags=0x{flags:04x}")


def _encode_lvgl_v9_i8_dithered(
    img: Image.Image,
    *,
    compress: bool = True,
    dither: bool = True,
    colors: int = 256,
) -> bytes:
    """Encode PIL RGBA image to LVGL v9 I8 (`cf=10`, RLE `method=1` or raw).

    When `dither=True`, uses Floyd-Steinberg dithering on RGB with a reserved
    transparent palette slot (index 0) whenever transparent pixels exist, avoiding
    gradient banding while preserving clean rounded-corner alpha masks.
    """
    rgba = img.convert("RGBA")
    w, h = rgba.size

    if not dither:
        return encode_lvgl_v9_i8(rgba, compress=compress)

    alpha = rgba.getchannel("A")
    a_min, _ = alpha.getextrema()
    has_transparency = a_min < 250

    rgb = rgba.convert("RGB")
    if has_transparency:
        n_rgb = max(2, min(255, colors - 1))
        pal_ref = rgb.quantize(colors=n_rgb, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
        q_rgb = rgb.quantize(palette=pal_ref, dither=Image.Dither.FLOYDSTEINBERG)
        raw_pal = pal_ref.getpalette() or []
        pal_bgra = bytearray(1024)
        # Index 0: fully transparent black for rounded-corner / cutout mask
        pal_bgra[0:4] = b"\x00\x00\x00\x00"
        n_pal = min(n_rgb, len(raw_pal) // 3)
        for i in range(n_pal):
            r, g, b = raw_pal[i * 3 : i * 3 + 3]
            dst = (i + 1) * 4
            pal_bgra[dst : dst + 4] = bytes((b, g, r, 255))

        q_bytes = q_rgb.tobytes()
        a_bytes = alpha.tobytes()
        indices = bytearray(w * h)
        for p in range(w * h):
            if a_bytes[p] < 128:
                indices[p] = 0
            else:
                idx = q_bytes[p]
                indices[p] = idx + 1 if idx < n_pal else 1
        raw_body = bytes(pal_bgra) + bytes(indices)
    else:
        n_rgb = max(2, min(256, colors))
        pal_ref = rgb.quantize(colors=n_rgb, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
        q_rgb = rgb.quantize(palette=pal_ref, dither=Image.Dither.FLOYDSTEINBERG)
        raw_pal = pal_ref.getpalette() or []
        pal_bgra = bytearray(1024)
        n_pal = min(n_rgb, len(raw_pal) // 3)
        for i in range(n_pal):
            r, g, b = raw_pal[i * 3 : i * 3 + 3]
            dst = i * 4
            pal_bgra[dst : dst + 4] = bytes((b, g, r, 255))
        indices = q_rgb.tobytes()
        raw_body = bytes(pal_bgra) + indices

    if not compress:
        hdr = struct.pack("<BBHHHHH", LVGL_V9_MAGIC, LV_COLOR_FORMAT_I8, 0, w, h, w, 0)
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
        w,
        0,
    )
    comp_hdr = struct.pack("<III", LV_IMAGE_COMPRESS_RLE, len(comp), len(raw_with_sentinel))
    return hdr + comp_hdr + comp


# ---------------------------------------------------------------------------
# Transform helpers (9-slice corner preservation, dark-glass cards, previews)
# ---------------------------------------------------------------------------

def nine_slice_vertical_fit(
    src: Image.Image,
    target_size: Tuple[int, int],
    *,
    cap_top: int = 44,
    cap_bottom: int = 44,
) -> Image.Image:
    """Resize `src` to `target_size` vertically while preserving rounded corner caps."""
    tw, th = target_size
    rgba = src.convert("RGBA")
    sw, sh = rgba.size
    if sw != tw:
        rgba = rgba.resize((tw, sh), Image.Resampling.LANCZOS)
    if sh == th:
        return rgba

    ct = min(cap_top, sh // 2, th // 2)
    cb = min(cap_bottom, sh - ct, th - ct)
    mid_src_h = sh - ct - cb
    mid_dst_h = th - ct - cb
    if mid_src_h <= 0 or mid_dst_h <= 0:
        return rgba.resize((tw, th), Image.Resampling.LANCZOS)

    out = Image.new("RGBA", (tw, th), (0, 0, 0, 0))
    top_band = rgba.crop((0, 0, tw, ct))
    mid_band = rgba.crop((0, ct, tw, sh - cb)).resize((tw, mid_dst_h), Image.Resampling.LANCZOS)
    btm_band = rgba.crop((0, sh - cb, tw, sh))
    out.paste(top_band, (0, 0))
    out.paste(mid_band, (0, ct))
    out.paste(btm_band, (0, th - cb))
    return out


def _rounded_rect_mask(size: Tuple[int, int], radius: int = 30) -> Image.Image:
    w, h = size
    mask = Image.new("L", (w, h), 0)
    draw = ImageDraw.Draw(mask)
    draw.rounded_rectangle((0, 0, w - 1, h - 1), radius=radius, fill=255)
    return mask


def _make_dark_glass_card(size: Tuple[int, int], top_rgb: Tuple[int, int, int], btm_rgb: Tuple[int, int, int]) -> Image.Image:
    """Create a subtle OS4 dark-glass vertical gradient card with rounded corners."""
    w, h = size
    card = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    draw = ImageDraw.Draw(card)
    for y in range(h):
        t = y / max(1, h - 1)
        r = int(round(top_rgb[0] * (1.0 - t) + btm_rgb[0] * t))
        g = int(round(top_rgb[1] * (1.0 - t) + btm_rgb[1] * t))
        b = int(round(top_rgb[2] * (1.0 - t) + btm_rgb[2] * t))
        draw.line([(0, y), (w - 1, y)], fill=(r, g, b, 255))
    card.putalpha(_rounded_rect_mask(size, radius=30))
    return card


def compose_suntime_curve_card(
    src_bg6: Image.Image,
    target_size: Tuple[int, int] = (416, 200),
    stock_mask: Optional[Image.Image] = None,
    stock_img: Optional[Image.Image] = None,
) -> Image.Image:
    """Build a full-bleed OS4 `416x200` suntime card from `bg6/g_sunrise*.bin` with zero inner pill border.

    Extracts the pure vertical OS4 sky gradient via per-row median across the pill's opaque
    interior (automatically stripping pill corners, baked sun dots, and preview text), then
    transfers o65m's exact native curve & horizon geometry from `stock_img` when available so
    o65m's live dynamic sun dot and timestamps align pixel-for-pixel.
    """
    from PIL import ImageChops, ImageFilter

    tw, th = target_size
    rgba = src_bg6.convert("RGBA")
    sw, sh = rgba.size
    spx = rgba.load()

    # 1. Pure vertical OS4 sky gradient via per-row median across opaque interior columns.
    x_lo = sw // 6 if sw >= 24 else 0
    x_hi = (sw - x_lo) if sw >= 24 else sw
    y_lo = 4 if sh >= 20 else 0
    y_hi = (sh - 4) if sh >= 20 else sh
    grad_rows = []
    for y in range(y_lo, y_hi):
        rs, gs, bs = [], [], []
        for x in range(x_lo, x_hi):
            r, g, b, a = spx[x, y]
            if a >= 200:
                rs.append(r); gs.append(g); bs.append(b)
        if rs:
            grad_rows.append((int(statistics.median(rs)), int(statistics.median(gs)), int(statistics.median(bs))))

    if grad_rows:
        g_strip = Image.new("RGBA", (1, len(grad_rows)), (0, 0, 0, 255))
        for i, (r, g, b) in enumerate(grad_rows):
            g_strip.putpixel((0, i), (r, g, b, 255))
        card = g_strip.resize((tw, th), Image.Resampling.LANCZOS)
    else:
        card = _make_dark_glass_card((tw, th), (34, 48, 92), (62, 74, 128))

    cpx = card.load()

    # 2. Overlay o65m's native sun curve & horizon line without baked duplicate sun dots.
    if stock_img is not None and stock_img.size == (tw, th):
        st_rgba = stock_img.convert("RGBA")
        st_px = st_rgba.load()
        st_meds = []
        step_x = max(1, tw // 180)
        sx_lo = min(40, tw // 6)
        sx_hi = max(sx_lo + 1, tw - sx_lo)
        for y in range(th):
            rs = [st_px[x, y][0] for x in range(sx_lo, sx_hi, step_x)]
            gs = [st_px[x, y][1] for x in range(sx_lo, sx_hi, step_x)]
            bs = [st_px[x, y][2] for x in range(sx_lo, sx_hi, step_x)]
            st_meds.append((statistics.median(rs), statistics.median(gs), statistics.median(bs)))

        horiz_y = None
        best_jump = 0.0
        h_lo = int(th * 0.55)
        h_hi = min(th - 3, int(th * 0.78))
        for y in range(max(2, h_lo), h_hi):
            l_cur = sum(st_meds[y]) / 3.0
            l_nei = (sum(st_meds[y - 2]) + sum(st_meds[y + 2])) / 6.0
            if l_cur - l_nei > best_jump:
                best_jump = l_cur - l_nei
                horiz_y = y

        for y in range(th):
            mr, mg, mb = st_meds[y]
            for x in range(tw):
                sr, sg, sb, sa = st_px[x, y]
                if sa < 16:
                    continue
                d_lum = ((sr - mr) + (sg - mg) + (sb - mb)) / 3.0
                cr, cg, cb, _ = cpx[x, y]
                if d_lum > 4.0:
                    t = min(1.0, d_lum / 155.0)
                    cpx[x, y] = (
                        int(round(cr + (255 - cr) * t)),
                        int(round(cg + (255 - cg) * t)),
                        int(round(cb + (255 - cb) * t)),
                        255,
                    )
                elif d_lum < -4.0:
                    t = min(0.45, (-d_lum) / 140.0)
                    cpx[x, y] = (
                        int(round(cr * (1.0 - t))),
                        int(round(cg * (1.0 - t))),
                        int(round(cb * (1.0 - t))),
                        255,
                    )

        if horiz_y is not None and best_jump > 8.0:
            for dy, alpha in ((0, 0.42), (-1, 0.14), (1, 0.14)):
                yy = horiz_y + dy
                if 0 <= yy < th:
                    for x in range(tw):
                        cr, cg, cb, _ = cpx[x, yy]
                        cpx[x, yy] = (
                            int(round(cr + (255 - cr) * alpha)),
                            int(round(cg + (255 - cg) * alpha)),
                            int(round(cb + (255 - cb) * alpha)),
                            255,
                        )
    else:
        # Standalone fallback: draw clean horizon + translucent sine arc directly on full-bleed sky.
        ov = Image.new("RGBA", (tw, th), (0, 0, 0, 0))
        od = ImageDraw.Draw(ov)
        hy = int(round(th * 0.67))
        od.line([(0, hy), (tw - 1, hy)], fill=(255, 255, 255, 110), width=1)
        pts = [
            (x, hy - int(round((th * 0.30) * math.cos(math.pi * (x - tw * 0.5) / (tw * 0.44)))))
            for x in range(int(tw * 0.12), int(tw * 0.88))
        ]
        if len(pts) >= 2:
            od.line(pts, fill=(255, 255, 255, 175), width=4)
        card = Image.alpha_composite(card, ov)

    # 3. Apply subtle OS4 inner rim + single outer squircle mask.
    card_mask = (
        stock_mask.convert("L")
        if (stock_mask is not None and stock_mask.size == (tw, th))
        else (
            stock_img.convert("RGBA").getchannel("A")
            if (stock_img is not None and stock_img.size == (tw, th))
            else _rounded_rect_mask((tw, th), radius=36)
        )
    )
    edge = ImageChops.subtract(card_mask, card_mask.filter(ImageFilter.MinFilter(3)))
    rim = Image.new("RGBA", (tw, th), (255, 255, 255, 0))
    rim.putalpha(edge.point(lambda p: (p * 24) // 255))
    card = Image.alpha_composite(card, rim)
    card.putalpha(card_mask)
    return card


def scaled_on_canvas(img: Image.Image, canvas_size: Tuple[int, int], pos: Tuple[int, int]) -> Image.Image:
    out = Image.new("RGBA", canvas_size, (0, 0, 0, 0))
    out.alpha_composite(img, pos)
    return out


def fit_preview_card(
    src: Image.Image,
    target_size: Tuple[int, int] = (384, 180),
    stock_mask: Optional[Image.Image] = None,
) -> Image.Image:
    """Aspect-safe fit for widget preview cards matching o65m stock rounded corners."""
    tw, th = target_size
    rgba = src.convert("RGBA")
    if rgba.size == (tw, th) and stock_mask is None:
        return rgba
    fitted = ImageOps.contain(rgba, (tw, th), method=Image.Resampling.LANCZOS)
    bg = _make_dark_glass_card((tw, th), (24, 28, 36), (14, 16, 22))
    x0 = (tw - fitted.width) // 2
    y0 = (th - fitted.height) // 2
    out = Image.alpha_composite(bg, scaled_on_canvas(fitted, (tw, th), (x0, y0)))
    mask = stock_mask.convert("L") if (stock_mask is not None and stock_mask.size == (tw, th)) else _rounded_rect_mask((tw, th), radius=32)
    out.putalpha(mask)
    return out


def fit_icon_contain(src: Image.Image, target_size: Tuple[int, int]) -> Image.Image:
    """Trim transparent margins if needed and fit cleanly into `target_size`."""
    tw, th = target_size
    rgba = src.convert("RGBA")
    if rgba.size == (tw, th):
        return rgba
    bbox = rgba.getbbox()
    if bbox is not None:
        rgba = rgba.crop(bbox)
    fitted = ImageOps.contain(rgba, (tw, th), method=Image.Resampling.LANCZOS)
    canvas = Image.new("RGBA", (tw, th), (0, 0, 0, 0))
    canvas.alpha_composite(fitted, ((tw - fitted.width) // 2, (th - fitted.height) // 2))
    return canvas


def tint_dark_glass_bg(
    base_bg: Image.Image,
    target_size: Tuple[int, int],
    tint_rgb: Tuple[int, int, int],
    tint_alpha: float,
    stock_mask: Optional[Image.Image] = None,
) -> Image.Image:
    """Create a cohesive OS4 dark-glass tinted variant matching o65m stock rounded corners."""
    tw, th = target_size
    full = extract_fullbleed_os4_surface(base_bg, tw, th, bg_rgb=(14, 18, 24))
    overlay = Image.new("RGBA", (tw, th), (tint_rgb[0], tint_rgb[1], tint_rgb[2], int(round(255 * tint_alpha))))
    tinted = Image.alpha_composite(full, overlay)
    return precomposite_os4_card(
        tinted,
        tw,
        th,
        bg_rgb=(14, 18, 24),
        rim_alpha=24,
        corner_radius=36,
        stock_mask=stock_mask,
        fullbleed=False,
    )


def _stock_alpha_mask(payload: bytes) -> Optional[Image.Image]:
    try:
        m = decode_lvgl_v9_to_pil(payload).getchannel("A")
        if m.getpixel((0, 0)) > 128:
            return None
        return m
    except Exception:
        return None


def _target_size_and_flags(payload: bytes, fallback_size: Tuple[int, int]) -> Tuple[Tuple[int, int], bool]:
    if len(payload) >= 12 and payload[0] == LVGL_V9_MAGIC:
        _, cf, flags, w, h, _, _ = struct.unpack_from("<BBHHHHH", payload, 0)
        if cf == LV_COLOR_FORMAT_I8:
            return (w, h), (flags == LV_IMAGE_FLAGS_COMPRESSED)
    return fallback_size, True


def _verify_i8_payload(payload: bytes, expected_size: Tuple[int, int], expected_compressed: bool) -> None:
    rw, rh, _, rflags = decode_lvgl_v9_i8_any(payload)
    if (rw, rh) != expected_size:
        raise ValueError(f"Decoded size {(rw, rh)} != expected {expected_size}")
    exp_flags = LV_IMAGE_FLAGS_COMPRESSED if expected_compressed else 0
    if rflags != exp_flags:
        raise ValueError(f"Decoded flags 0x{rflags:04x} != expected 0x{exp_flags:04x}")


# ---------------------------------------------------------------------------
# Public API
# ---------------------------------------------------------------------------

def port_weather_media_widgets(
    o65_res_map: Dict[str, bytes],
    grasslte_map: Dict[str, bytes],
    *,
    dither_bg: bool = True,
    bg_colors: int = 256,
    stats_out: Optional[Dict[str, object]] = None,
) -> Dict[str, bytes]:
    """Port HyperOS 4 (grasslte) Weather & Media widget assets into o65m EGMI `.res` packs.

    Untouched entries in `weather.res` and `media.res` are preserved byte-for-byte.
    """
    updated: Dict[str, bytes] = {}
    stats: Dict[str, object] = {
        "weather": {"bg": 0, "preview": 0, "icon": 0, "suntime_curve": 0, "total": 0, "old_bytes": 0, "new_bytes": 0},
        "media": {"mapped": 0, "bg_variants": 0, "total": 0, "old_bytes": 0, "new_bytes": 0},
    }

    # --- 1. weather.res ---
    if "weather.res" in o65_res_map:
        raw_weather = o65_res_map["weather.res"]
        app_hash, entries = parse_egmi_res(raw_weather)
        w_stats = stats["weather"]
        assert isinstance(w_stats, dict)
        w_stats["old_bytes"] = len(raw_weather)

        # 1a. 44 widget/bg_*.bin (416x200, RLE-I8, 9-slice corner preservation, Floyd-Steinberg)
        for dst_name, src_path in WEATHER_WIDGET_BG_MAP:
            dst_hash = bkdr1313(dst_name)
            if dst_hash not in entries or src_path not in grasslte_map:
                continue
            target_size, _ = _target_size_and_flags(entries[dst_hash], (416, 200))
            src_img = decode_lvgl_v9_to_pil(grasslte_map[src_path])
            stock_mask = _stock_alpha_mask(entries[dst_hash])
            fitted = precomposite_os4_card(
                src_img,
                target_size[0],
                target_size[1],
                bg_rgb=(18, 24, 36),
                rim_alpha=24,
                corner_radius=36,
                stock_mask=stock_mask,
                fullbleed=True,
            )
            new_pay = _encode_lvgl_v9_i8_dithered(fitted, compress=True, dither=dither_bg, colors=bg_colors)
            _verify_i8_payload(new_pay, target_size, True)
            entries[dst_hash] = new_pay
            w_stats["bg"] = int(w_stats["bg"]) + 1

        # 1b. 4 preview cards (384x180, RLE-I8)
        for dst_name, src_path in WEATHER_WIDGET_PREVIEW_MAP:
            dst_hash = bkdr1313(dst_name)
            if dst_hash not in entries or src_path not in grasslte_map:
                continue
            target_size, _ = _target_size_and_flags(entries[dst_hash], (384, 180))
            src_img = decode_lvgl_v9_to_pil(grasslte_map[src_path])
            card = fit_preview_card(src_img, target_size, stock_mask=_stock_alpha_mask(entries[dst_hash]))
            new_pay = _encode_lvgl_v9_i8_dithered(card, compress=True, dither=dither_bg, colors=256)
            _verify_i8_payload(new_pay, target_size, True)
            entries[dst_hash] = new_pay
            w_stats["preview"] = int(w_stats["preview"]) + 1

        # 1c. 4 remaining unported weather widget icons
        for dst_name, src_path, fallback_size in WEATHER_WIDGET_ICON_MAP:
            dst_hash = bkdr1313(dst_name)
            if dst_hash not in entries or src_path not in grasslte_map:
                continue
            target_size, compress = _target_size_and_flags(entries[dst_hash], fallback_size)
            src_img = decode_lvgl_v9_to_pil(grasslte_map[src_path])
            icon = fit_icon_contain(src_img, target_size)
            new_pay = encode_lvgl_v9_i8(icon, compress=compress)
            _verify_i8_payload(new_pay, target_size, compress)
            entries[dst_hash] = new_pay
            w_stats["icon"] = int(w_stats["icon"]) + 1

        # 1d. 9 suntime curve cards (416x200, RLE-I8)
        for dst_name, src_path in WEATHER_SUNTIME_CURVE_MAP:
            dst_hash = bkdr1313(dst_name)
            if dst_hash not in entries or src_path not in grasslte_map:
                continue
            target_size, _ = _target_size_and_flags(entries[dst_hash], (416, 200))
            src_img = decode_lvgl_v9_to_pil(grasslte_map[src_path])
            stock_curve_img = decode_lvgl_v9_to_pil(entries[dst_hash])
            curve = compose_suntime_curve_card(
                src_img,
                target_size,
                stock_mask=stock_curve_img.convert("RGBA").getchannel("A"),
                stock_img=stock_curve_img,
            )
            new_pay = _encode_lvgl_v9_i8_dithered(curve, compress=True, dither=dither_bg, colors=256)
            _verify_i8_payload(new_pay, target_size, True)
            entries[dst_hash] = new_pay
            w_stats["suntime_curve"] = int(w_stats["suntime_curve"]) + 1

        w_stats["total"] = (
            int(w_stats["bg"]) + int(w_stats["preview"]) + int(w_stats["icon"]) + int(w_stats["suntime_curve"])
        )
        rebuilt_weather = build_egmi_res(app_hash, entries)
        w_stats["new_bytes"] = len(rebuilt_weather)
        updated["weather.res"] = rebuilt_weather

    # --- 2. media.res ---
    if "media.res" in o65_res_map:
        raw_media = o65_res_map["media.res"]
        app_hash, entries = parse_egmi_res(raw_media)
        m_stats = stats["media"]
        assert isinstance(m_stats, dict)
        m_stats["old_bytes"] = len(raw_media)

        # 2a. Arc background, play/pause buttons, preview card
        for dst_name, src_path, fallback_size in MEDIA_WIDGET_MAP:
            dst_hash = bkdr1313(dst_name)
            if dst_hash not in entries or src_path not in grasslte_map:
                continue
            target_size, compress = _target_size_and_flags(entries[dst_hash], fallback_size)
            src_img = decode_lvgl_v9_to_pil(grasslte_map[src_path])
            if dst_name == "widget_light12.bin":
                processed = fit_preview_card(src_img, target_size, stock_mask=_stock_alpha_mask(entries[dst_hash]))
                new_pay = _encode_lvgl_v9_i8_dithered(processed, compress=compress, dither=dither_bg, colors=256)
            else:
                processed = fit_icon_contain(src_img, target_size) if src_img.size != target_size else src_img
                new_pay = encode_lvgl_v9_i8(processed, compress=compress)
            _verify_i8_payload(new_pay, target_size, compress)
            entries[dst_hash] = new_pay
            m_stats["mapped"] = int(m_stats["mapped"]) + 1

        # 2b. 4 OS4 dark-glass tinted variants derived from widget13_bg_play.bin
        if MEDIA_WIDGET_BG_SOURCE in grasslte_map:
            base_bg = decode_lvgl_v9_to_pil(grasslte_map[MEDIA_WIDGET_BG_SOURCE])
            for dst_name, tint_rgb, tint_alpha in MEDIA_WIDGET_BG_VARIANTS:
                dst_hash = bkdr1313(dst_name)
                if dst_hash not in entries:
                    continue
                target_size, compress = _target_size_and_flags(entries[dst_hash], (416, 200))
                variant = tint_dark_glass_bg(
                    base_bg,
                    target_size,
                    tint_rgb,
                    tint_alpha,
                    stock_mask=_stock_alpha_mask(entries[dst_hash]),
                )
                new_pay = _encode_lvgl_v9_i8_dithered(variant, compress=compress, dither=dither_bg, colors=256)
                _verify_i8_payload(new_pay, target_size, compress)
                entries[dst_hash] = new_pay
                m_stats["bg_variants"] = int(m_stats["bg_variants"]) + 1

        m_stats["total"] = int(m_stats["mapped"]) + int(m_stats["bg_variants"])
        rebuilt_media = build_egmi_res(app_hash, entries)
        m_stats["new_bytes"] = len(rebuilt_media)
        updated["media.res"] = rebuilt_media

    if stats_out is not None:
        stats_out.update(stats)
    return updated


def collect_romfs_files(root: RomfsDir, prefixes: Sequence[str] = ("weather/", "media/")) -> Dict[str, bytes]:
    """Recursively collect files from a parsed RomfsDir matching any prefix."""
    out: Dict[str, bytes] = {}

    def walk(d: RomfsDir, prefix: str = "") -> None:
        for e in d.entries:
            path = f"{prefix}/{e.name}" if prefix else e.name
            if isinstance(e, RomfsDir):
                if any(path.startswith(p.rstrip("/")) or p.startswith(path + "/") for p in prefixes):
                    walk(e, path)
            else:
                if any(path.startswith(p) for p in prefixes):
                    out[path] = e.data

    walk(root)
    return out


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        description="Port HyperOS 4 (grasslte) weather.res & media.res widget assets to o65m."
    )
    parser.add_argument("--o65m", type=Path, required=True, help="Path to o65m vela_app.bin")
    parser.add_argument("--grasslte", type=Path, required=True, help="Path to grasslte vela_app.bin")
    parser.add_argument("--out-dir", type=Path, required=True, help="Output directory for patched .res files")
    parser.add_argument("--no-dither", action="store_true", help="Disable Floyd-Steinberg dithering")
    parser.add_argument("--bg-colors", type=int, default=256, help="Palette size for background cards (default: 256)")
    args = parser.parse_args(argv)

    o_raw = load_bin(args.o65m, "vela_app.bin")
    g_raw = load_bin(args.grasslte, "vela_app.bin")
    _, o_root, _ = parse_romfs(o_raw, verify_checksums=False)
    _, g_root, _ = parse_romfs(g_raw, verify_checksums=False)

    o65_res_map: Dict[str, bytes] = {}
    for name in ("weather.res", "media.res"):
        rf = o_root.get_file(name)
        if rf is None:
            raise FileNotFoundError(f"{name} not found in {args.o65m}")
        o65_res_map[name] = rf.data

    grasslte_map = collect_romfs_files(g_root, ("weather/", "media/"))
    stats: Dict[str, object] = {}
    updated = port_weather_media_widgets(
        o65_res_map,
        grasslte_map,
        dither_bg=not args.no_dither,
        bg_colors=args.bg_colors,
        stats_out=stats,
    )

    args.out_dir.mkdir(parents=True, exist_ok=True)
    for name, data in sorted(updated.items()):
        out_path = args.out_dir / name
        out_path.write_bytes(data)
        s = stats.get(Path(name).stem, {})
        old_b = int(s.get("old_bytes", 0)) if isinstance(s, dict) else 0
        delta = len(data) - old_b
        sha = hashlib.sha256(data).hexdigest()[:12]
        print(f"[PORT] {name}: {old_b:,} -> {len(data):,} B ({delta:+,} B), entries={s}, sha256={sha}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
