#!/usr/bin/env python3
"""
port_os4_widgets_sports_time.py — Branch 3 (Phase 1) HyperOS 4 widget porter
for Sports, Sport Record, Timer, Chronograph, and Alarm widgets on REDMI Watch 5
eSIM (`o65m`, FW 3.110.078).

Ports assets from `grasslte` (`vela_app.bin`) into `o65m` EGMI `.res` packs:
  - `sport_record.res`: 161/161 exact 48x48 sport icons (RLE-I8), 4x 416x200
    pre-composited opaque OS4 dark cards (+ RTL mirror), 2x 384x180 previews.
  - `sports.res`: 2x 384x180 widget preview cards (dark + dark-safe light).
  - `timer.res`: 3x 48x48 RAW I8 controls (shared by Timer & Stopwatch),
    80x80 logo, 416x200 light-safe 9-slice card, 384x184 dark card, 384x180
    preview.
  - `chronograph.res`: 80x80 light icon, 48x48 icon, 32x32 flag, and 384x180
    preview preserving exact stock typo filename hash `0x947c8fef`.
  - `alarm.res`: 80x80 hand, 96x96 alarm widget icon, and 384x180 card bg.

All untouched entries in each `.res` pack are preserved byte-for-byte.
"""

from __future__ import annotations

import argparse
import hashlib
import struct
import sys
from pathlib import Path
from typing import Dict, List, Optional, Tuple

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
    O65M_STOCK_APP_MAX_SIZE,
    bkdr1313,
    build_egmi_res,
    decode_lvgl_v9_i8_any,
    encode_lvgl_v9_i8,
    load_bin,
    lv_rle_compress,
    lv_rle_decompress,
    parse_egmi_res,
)
from patch_quickapp_romfs import (  # noqa: E402
    DATA_ALIGN,
    IMAGE_PAD_ALIGN,
    RomfsDir,
    build_romfs,
    parse_romfs,
)

# Stock o65m chronograph preview has a typo ("stopwach"). Keep exact hash.
STOPWACH_PREVIEW_KEY = "icon/widget_stopwach12_preview.bin"
STOPWACH_PREVIEW_HASH = 0x947C8FEF
assert bkdr1313(STOPWACH_PREVIEW_KEY) == STOPWACH_PREVIEW_HASH

GRASSLTE_SPORT_RECORD_ICON_PREFIX = "sports/record/widgets/"
O65M_SPORT_RECORD_ICON_PREFIX = "widgets/48/"

TARGET_RES_NAMES: Tuple[str, ...] = (
    "sport_record.res",
    "sports.res",
    "timer.res",
    "chronograph.res",
    "alarm.res",
)


def _decode_image(payload: bytes) -> Image.Image:
    w, h, rgba, _ = decode_lvgl_v9_i8_any(payload)
    return Image.frombytes("RGBA", (w, h), rgba)


def _fit_icon(img: Image.Image, target_size: Tuple[int, int]) -> Image.Image:
    """Zero-scaling pass-through when dimensions match; Lanczos otherwise."""
    rgba = img.convert("RGBA")
    if rgba.size == target_size:
        return rgba
    return rgba.resize(target_size, Image.Resampling.LANCZOS)


def _fit_nine_slice_card(
    src_img: Image.Image,
    target_size: Tuple[int, int],
    *,
    margin_x: int = 44,
    margin_y: int = 44,
) -> Image.Image:
    """Resize a rounded widget card using 9-slice scaling to keep corner radii crisp."""
    src = src_img.convert("RGBA")
    sw, sh = src.size
    tw, th = target_size
    if (sw, sh) == (tw, th):
        return src
    mx = min(margin_x, sw // 3, tw // 3)
    my = min(margin_y, sh // 3, th // 3)
    if mx <= 0 or my <= 0 or (sw - 2 * mx) <= 0 or (sh - 2 * my) <= 0:
        return src.resize(target_size, Image.Resampling.LANCZOS)

    sx = [0, mx, sw - mx, sw]
    sy = [0, my, sh - my, sh]
    dx = [0, mx, tw - mx, tw]
    dy = [0, my, th - my, th]

    out = Image.new("RGBA", (tw, th), (0, 0, 0, 0))
    for r in range(3):
        for c in range(3):
            patch = src.crop((sx[c], sy[r], sx[c + 1], sy[r + 1]))
            pw, ph = dx[c + 1] - dx[c], dy[r + 1] - dy[r]
            if pw <= 0 or ph <= 0:
                continue
            if patch.size != (pw, ph):
                patch = patch.resize((pw, ph), Image.Resampling.LANCZOS)
            out.paste(patch, (dx[c], dy[r]))
    return out


def _make_rounded_card_backdrop(
    size: Tuple[int, int],
    *,
    base_rgb: Tuple[int, int, int] = (24, 26, 30),
    rim_rgba: Tuple[int, int, int, int] = (255, 255, 255, 28),
    radius: int = 36,
) -> Image.Image:
    """Create an opaque rounded-rect OS4 card backdrop with a subtle 1px rim highlight."""
    w, h = size
    # Draw at 2x for smooth anti-aliased rounded corners
    ss = 2
    hi = Image.new("RGBA", (w * ss, h * ss), (0, 0, 0, 0))
    draw = ImageDraw.Draw(hi)
    r = min(radius, min(w, h) // 2) * ss
    draw.rounded_rectangle(
        [0, 0, w * ss - 1, h * ss - 1],
        radius=r,
        fill=(*base_rgb, 255),
    )
    if rim_rgba[3] > 0:
        # Subtle rim inside card edge
        draw.rounded_rectangle(
            [ss, ss, w * ss - 1 - ss, h * ss - 1 - ss],
            radius=max(0, r - ss),
            outline=rim_rgba,
            width=ss,
        )
    down = hi.resize(size, Image.Resampling.LANCZOS)
    r, g, b, a = down.split()
    a = a.point(lambda v: 255 if v >= 253 else v)
    return Image.merge("RGBA", (r, g, b, a))


def _stock_alpha_mask(entries: Dict[int, bytes], key: str) -> Optional[Image.Image]:
    raw = entries.get(bkdr1313(key))
    if raw is None:
        return None
    try:
        m = _decode_image(raw).getchannel("A")
        if m.getpixel((0, 0)) > 128:
            return None
        return m
    except Exception:
        return None


def _composite_rounded_card(
    src_img: Image.Image,
    target_size: Tuple[int, int],
    *,
    base_rgb: Tuple[int, int, int] = (24, 26, 30),
    rim_rgba: Tuple[int, int, int, int] = (255, 255, 255, 28),
    radius: int = 36,
    mirror: bool = False,
    use_nine_slice: bool = True,
    stock_mask: Optional[Image.Image] = None,
    fullbleed: bool = False,
) -> Image.Image:
    """Pre-composite an OS4 card onto an opaque backdrop matching o65m's exact corner mask."""
    tw, th = target_size
    if fullbleed:
        card = precomposite_os4_card(
            src_img,
            tw,
            th,
            bg_rgb=base_rgb,
            rim_alpha=rim_rgba[3],
            corner_radius=radius,
            stock_mask=stock_mask,
            fullbleed=True,
        )
        return ImageOps.mirror(card) if mirror else card

    backdrop = _make_rounded_card_backdrop(
        target_size, base_rgb=base_rgb, rim_rgba=rim_rgba, radius=radius
    )
    fg = (
        _fit_nine_slice_card(src_img, target_size)
        if use_nine_slice
        else _fit_icon(src_img, target_size)
    )
    if mirror:
        fg = ImageOps.mirror(fg)

    combined = Image.alpha_composite(backdrop, fg)
    mask_a = stock_mask.convert("L") if (stock_mask is not None and stock_mask.size == target_size) else backdrop.split()[3]
    r, g, b, _ = combined.split()
    return Image.merge("RGBA", (r, g, b, mask_a))


def _dark_tint_contrast_safe(
    img: Image.Image,
    *,
    base_rgb: Tuple[int, int, int] = (22, 26, 32),
    dark_weight: float = 0.80,
) -> Image.Image:
    """Tone down a bright card surface so white o65m foreground text stays legible."""
    rgba = img.convert("RGBA")
    r, g, b, a = rgba.split()
    br, bg, bb = base_rgb
    keep = 1.0 - dark_weight

    def _blend_chan(chan: Image.Image, base_val: int) -> Image.Image:
        return chan.point(lambda v: max(0, min(255, int(round(v * keep + base_val * dark_weight)))))

    return Image.merge("RGBA", (_blend_chan(r, br), _blend_chan(g, bg), _blend_chan(b, bb), a))


def _verify_encoded_roundtrip(payload: bytes, expected_size: Tuple[int, int], *, compress: bool) -> None:
    if len(payload) < 12 or payload[0] != LVGL_V9_MAGIC:
        raise ValueError("Encoded payload missing LVGL v9 magic")
    _, cf, flags, w, h, stride, _ = struct.unpack_from("<BBHHHHH", payload, 0)
    if cf != LV_COLOR_FORMAT_I8 or (w, h) != expected_size or stride != expected_size[0]:
        raise ValueError(f"Unexpected encoded header: cf={cf} {w}x{h} stride={stride}")
    if compress:
        if flags != LV_IMAGE_FLAGS_COMPRESSED:
            raise ValueError(f"Expected RLE compressed flag 0x0008, got 0x{flags:04x}")
        method_word = struct.unpack_from("<I", payload, 12)[0]
        if (method_word & 0xF) != LV_IMAGE_COMPRESS_RLE:
            raise ValueError(f"Expected RLE method=1, got {method_word & 0xF}")
    elif flags != 0:
        raise ValueError(f"Expected RAW flag 0x0000, got 0x{flags:04x}")
    rw, rh, _, _ = decode_lvgl_v9_i8_any(payload)
    if (rw, rh) != expected_size:
        raise ValueError(f"Round-trip decode size mismatch: {(rw, rh)} != {expected_size}")


def _snap_opaque_palette_alpha(payload: bytes, threshold: int = 253) -> bytes:
    """Snap FASTOCTREE-quantized nearly-opaque BGRA palette alpha (>=threshold) to 255."""
    magic, cf, flags, w, h, stride, reserved = struct.unpack_from("<BBHHHHH", payload, 0)
    if magic != LVGL_V9_MAGIC or cf != LV_COLOR_FORMAT_I8 or flags != LV_IMAGE_FLAGS_COMPRESSED:
        return payload
    method_word, comp_sz, decomp_sz = struct.unpack_from("<III", payload, 12)
    if (method_word & 0xF) != LV_IMAGE_COMPRESS_RLE:
        return payload
    body = bytearray(lv_rle_decompress(payload[24 : 24 + comp_sz], blk_size=1))
    if len(body) != decomp_sz or len(body) < 1024:
        return payload
    changed = False
    for i in range(256):
        off = i * 4 + 3
        if threshold <= body[off] < 255:
            body[off] = 255
            changed = True
    if not changed:
        return payload
    comp = lv_rle_compress(bytes(body))
    hdr = struct.pack("<BBHHHHH", magic, cf, flags, w, h, stride, reserved)
    comp_hdr = struct.pack("<III", method_word, len(comp), len(body))
    return hdr + comp_hdr + comp


def _encode_checked(img: Image.Image, expected_size: Tuple[int, int], *, compress: bool) -> bytes:
    if img.size != expected_size:
        img = img.resize(expected_size, Image.Resampling.LANCZOS)
    payload = encode_lvgl_v9_i8(img, compress=compress)
    if compress:
        payload = _snap_opaque_palette_alpha(payload)
    _verify_encoded_roundtrip(payload, expected_size, compress=compress)
    return payload


def _get_first_available(grasslte_map: Dict[str, bytes], candidates: Tuple[str, ...]) -> Optional[bytes]:
    for key in candidates:
        if key in grasslte_map:
            return grasslte_map[key]
    return None


def _patch_entry(
    entries: Dict[int, bytes],
    key: str,
    img: Image.Image,
    target_size: Tuple[int, int],
    *,
    compress: bool,
    expected_hash: Optional[int] = None,
) -> bool:
    h = bkdr1313(key)
    if expected_hash is not None and h != expected_hash:
        raise ValueError(f"Hash mismatch for {key!r}: 0x{h:08x} != 0x{expected_hash:08x}")
    if h not in entries:
        return False
    entries[h] = _encode_checked(img, target_size, compress=compress)
    return True


def _port_sport_record(
    res_bytes: bytes,
    grasslte_map: Dict[str, bytes],
) -> Tuple[bytes, Dict[str, object]]:
    app_hash, entries = parse_egmi_res(res_bytes)
    orig_len = len(res_bytes)
    ported_icons = 0
    ported_cards: List[str] = []

    # 1. Exact 161/161 48x48 sport icons (zero scaling, RLE-I8 method=1)
    for g_key, g_payload in sorted(grasslte_map.items()):
        if not (g_key.startswith(GRASSLTE_SPORT_RECORD_ICON_PREFIX) and g_key.endswith(".bin")):
            continue
        sport_name = g_key[len(GRASSLTE_SPORT_RECORD_ICON_PREFIX):]
        o_key = f"{O65M_SPORT_RECORD_ICON_PREFIX}{sport_name}"
        oh = bkdr1313(o_key)
        if oh not in entries:
            continue
        src_img = _decode_image(g_payload)
        # Zero scaling for exact 48x48 source icons
        if src_img.size != (48, 48):
            continue
        entries[oh] = _encode_checked(src_img, (48, 48), compress=True)
        ported_icons += 1

    # 2. 416x200 opaque OS4 dark cards (pre-composited; never leave translucent masks!)
    bg_raw = grasslte_map.get("sports/record/os4_widget/record_widget13_bg.bin")
    exist_raw = grasslte_map.get("sports/record/os4_widget/record_widget13_exist.bin") or bg_raw

    if bg_raw is not None:
        bg_img = _decode_image(bg_raw)
        for key in ("widgets/sprd_widget_bg.bin", "widgets/sprd_record_bg.bin", "widgets/sprd_widget_bg_go.bin"):
            card_416 = _composite_rounded_card(
                bg_img,
                (416, 200),
                base_rgb=(22, 25, 30),
                rim_rgba=(255, 255, 255, 28),
                radius=33,
                stock_mask=_stock_alpha_mask(entries, key),
                fullbleed=True,
            )
            if _patch_entry(entries, key, card_416, (416, 200), compress=True):
                ported_cards.append(key)

        go_rtl_mask = _stock_alpha_mask(entries, "widgets/sprd_widget_bg_go_rtl.bin")
        go_card_rtl = _composite_rounded_card(
            bg_img,
            (416, 200),
            base_rgb=(22, 25, 30),
            rim_rgba=(255, 255, 255, 28),
            radius=33,
            mirror=True,
            stock_mask=go_rtl_mask,
            fullbleed=True,
        )
        if _patch_entry(entries, "widgets/sprd_widget_bg_go_rtl.bin", go_card_rtl, (416, 200), compress=True):
            ported_cards.append("widgets/sprd_widget_bg_go_rtl.bin")

        # 384x180 previews
        card_384 = _composite_rounded_card(
            bg_img,
            (384, 180),
            base_rgb=(22, 25, 30),
            rim_rgba=(255, 255, 255, 28),
            radius=32,
            stock_mask=_stock_alpha_mask(entries, "widgets/sprd_widget_record.bin"),
            fullbleed=True,
        )
        if _patch_entry(entries, "widgets/sprd_widget_record.bin", card_384, (384, 180), compress=True):
            ported_cards.append("widgets/sprd_widget_record.bin")

    if exist_raw is not None:
        exist_img = _decode_image(exist_raw)
        report_384 = _composite_rounded_card(
            exist_img,
            (384, 180),
            base_rgb=(22, 25, 30),
            rim_rgba=(255, 255, 255, 28),
            radius=32,
            use_nine_slice=True,
            stock_mask=_stock_alpha_mask(entries, "widgets/sprd_widget_report.bin"),
        )
        if _patch_entry(entries, "widgets/sprd_widget_report.bin", report_384, (384, 180), compress=True):
            ported_cards.append("widgets/sprd_widget_report.bin")

    rebuilt = build_egmi_res(app_hash, entries)
    return rebuilt, {
        "sport_icons": ported_icons,
        "cards": ported_cards,
        "ported_count": ported_icons + len(ported_cards),
        "orig_bytes": orig_len,
        "new_bytes": len(rebuilt),
        "delta_bytes": len(rebuilt) - orig_len,
    }


def _port_sports(
    res_bytes: bytes,
    grasslte_map: Dict[str, bytes],
    *,
    dark_safe_sport_light: bool = True,
) -> Tuple[bytes, Dict[str, object]]:
    app_hash, entries = parse_egmi_res(res_bytes)
    orig_len = len(res_bytes)
    ported: List[str] = []

    dark_raw = grasslte_map.get("sports/widgets_preview/widget12_dark.bin")
    if dark_raw is not None:
        dark_img = _composite_rounded_card(
            _decode_image(dark_raw),
            (384, 180),
            base_rgb=(22, 26, 32),
            rim_rgba=(255, 255, 255, 28),
            radius=32,
            use_nine_slice=True,
            stock_mask=_stock_alpha_mask(entries, "widgets_preview/widget12_dark.bin"),
        )
        if _patch_entry(entries, "widgets_preview/widget12_dark.bin", dark_img, (384, 180), compress=True):
            ported.append("widgets_preview/widget12_dark.bin")

    light_raw = grasslte_map.get("sports/widgets_preview/widget12_light.bin")
    if light_raw is not None:
        light_img = _composite_rounded_card(
            _decode_image(light_raw),
            (384, 180),
            base_rgb=(22, 26, 32),
            rim_rgba=(255, 255, 255, 28),
            radius=32,
            use_nine_slice=True,
            stock_mask=_stock_alpha_mask(entries, "widgets_preview/widget12_light.bin"),
        )
        if dark_safe_sport_light:
            light_img = _dark_tint_contrast_safe(light_img, base_rgb=(22, 26, 32), dark_weight=0.80)
        if _patch_entry(entries, "widgets_preview/widget12_light.bin", light_img, (384, 180), compress=True):
            ported.append("widgets_preview/widget12_light.bin")

    rebuilt = build_egmi_res(app_hash, entries)
    return rebuilt, {
        "entries": ported,
        "ported_count": len(ported),
        "dark_safe_sport_light": dark_safe_sport_light,
        "orig_bytes": orig_len,
        "new_bytes": len(rebuilt),
        "delta_bytes": len(rebuilt) - orig_len,
    }


def _port_timer(
    res_bytes: bytes,
    grasslte_map: Dict[str, bytes],
) -> Tuple[bytes, Dict[str, object]]:
    app_hash, entries = parse_egmi_res(res_bytes)
    orig_len = len(res_bytes)
    ported: List[str] = []

    # Shared Timer + Stopwatch controls: exact 1:1 48x48 RAW (cf=10, flags=0)
    for o_key, g_key in (
        ("timer_start.bin", "timer/icon/widget_start.bin"),
        ("timer_pause.bin", "timer/icon/widget_pause.bin"),
        ("timer_end.bin", "timer/icon/widget_end.bin"),
    ):
        raw = grasslte_map.get(g_key)
        if raw is None:
            continue
        img = _fit_icon(_decode_image(raw), (48, 48))
        if _patch_entry(entries, o_key, img, (48, 48), compress=False):
            ported.append(o_key)

    logo_raw = grasslte_map.get("timer/icon/timer_logo.bin")
    if logo_raw is not None:
        logo_img = _fit_icon(_decode_image(logo_raw), (80, 80))
        if _patch_entry(entries, "timer_logo.bin", logo_img, (80, 80), compress=True):
            ported.append("timer_logo.bin")

    # Leave live widget_bg.bin as stock clean blank card (grasslte has no blank 416px light timer card).
    preview_src = _get_first_available(
        grasslte_map,
        (
            "timer/icon/widget_timer12_preview.bin",
            "timer/icon/widget_light12_five.bin",
            "timer/icon/widget_light12.bin",
        ),
    )
    if preview_src is not None:
        preview_img = _composite_rounded_card(
            _decode_image(preview_src),
            (384, 180),
            base_rgb=(238, 238, 240),
            rim_rgba=(255, 255, 255, 110),
            radius=32,
            use_nine_slice=True,
            stock_mask=_stock_alpha_mask(entries, "widget_timer12_preview.bin"),
        )
        if _patch_entry(entries, "widget_timer12_preview.bin", preview_img, (384, 180), compress=True):
            ported.append("widget_timer12_preview.bin")

    dark_raw = grasslte_map.get("timer/icon/widget_dark12.bin")
    if dark_raw is not None:
        dark_img = _composite_rounded_card(
            _decode_image(dark_raw),
            (384, 184),
            base_rgb=(22, 26, 32),
            rim_rgba=(255, 255, 255, 28),
            radius=41,
            use_nine_slice=True,
            stock_mask=_stock_alpha_mask(entries, "widget_dark12.bin"),
        )
        if _patch_entry(entries, "widget_dark12.bin", dark_img, (384, 184), compress=True):
            ported.append("widget_dark12.bin")

    rebuilt = build_egmi_res(app_hash, entries)
    return rebuilt, {
        "entries": ported,
        "ported_count": len(ported),
        "orig_bytes": orig_len,
        "new_bytes": len(rebuilt),
        "delta_bytes": len(rebuilt) - orig_len,
    }


def _port_chronograph(
    res_bytes: bytes,
    grasslte_map: Dict[str, bytes],
) -> Tuple[bytes, Dict[str, object]]:
    app_hash, entries = parse_egmi_res(res_bytes)
    orig_len = len(res_bytes)
    ported: List[str] = []

    icon_specs: Tuple[Tuple[str, Tuple[str, ...], Tuple[int, int]], ...] = (
        ("icon/stopwatch_80x80light.bin", ("chronograph/icon/stopwatch_80x80light.bin",), (80, 80)),
        ("icon/chronograph.bin", ("chronograph/icon/chronograph.bin", "chronograph/icon/systray_chronograph.bin"), (48, 48)),
        ("icon/tag_flag_img.bin", ("chronograph/icon/tag_flag_img.bin",), (32, 32)),
    )
    for o_key, g_candidates, size in icon_specs:
        raw = _get_first_available(grasslte_map, g_candidates)
        if raw is None:
            continue
        img = _fit_icon(_decode_image(raw), size)
        if _patch_entry(entries, o_key, img, size, compress=True):
            ported.append(o_key)

    preview_raw = grasslte_map.get("chronograph/icon/widget_chronograph_light12.bin")
    if preview_raw is not None:
        preview_img = _composite_rounded_card(
            _decode_image(preview_raw),
            (384, 180),
            base_rgb=(238, 238, 240),
            rim_rgba=(255, 255, 255, 110),
            radius=32,
            use_nine_slice=True,
            stock_mask=_stock_alpha_mask(entries, "icon/widget_stopwach12_preview.bin"),
        )
        if _patch_entry(
            entries,
            STOPWACH_PREVIEW_KEY,
            preview_img,
            (384, 180),
            compress=True,
            expected_hash=STOPWACH_PREVIEW_HASH,
        ):
            ported.append(STOPWACH_PREVIEW_KEY)

    rebuilt = build_egmi_res(app_hash, entries)
    return rebuilt, {
        "entries": ported,
        "ported_count": len(ported),
        "orig_bytes": orig_len,
        "new_bytes": len(rebuilt),
        "delta_bytes": len(rebuilt) - orig_len,
    }


def _port_alarm(
    res_bytes: bytes,
    grasslte_map: Dict[str, bytes],
) -> Tuple[bytes, Dict[str, object]]:
    app_hash, entries = parse_egmi_res(res_bytes)
    orig_len = len(res_bytes)
    ported: List[str] = []

    hand_raw = grasslte_map.get("alarm/icon/n62/hand.bin")
    if hand_raw is not None:
        hand_img = _fit_icon(_decode_image(hand_raw), (80, 80))
        if _patch_entry(entries, "hand.bin", hand_img, (80, 80), compress=True):
            ported.append("hand.bin")

    widget_raw = grasslte_map.get("alarm/icon/n62/alarm_80x80light.bin")
    if widget_raw is not None:
        widget_img = _fit_icon(_decode_image(widget_raw), (96, 96))
        if _patch_entry(entries, "alarmwidget.bin", widget_img, (96, 96), compress=True):
            ported.append("alarmwidget.bin")

    bg_raw = grasslte_map.get("alarm/widget/widget13_bg.bin")
    if bg_raw is not None:
        bg_img = _composite_rounded_card(
            _decode_image(bg_raw),
            (384, 180),
            base_rgb=(236, 236, 238),
            rim_rgba=(255, 255, 255, 110),
            radius=32,
            stock_mask=_stock_alpha_mask(entries, "black.bin"),
            fullbleed=True,
        )
        if _patch_entry(entries, "black.bin", bg_img, (384, 180), compress=True):
            ported.append("black.bin")

    rebuilt = build_egmi_res(app_hash, entries)
    return rebuilt, {
        "entries": ported,
        "ported_count": len(ported),
        "orig_bytes": orig_len,
        "new_bytes": len(rebuilt),
        "delta_bytes": len(rebuilt) - orig_len,
    }


def port_sports_time_widgets(
    o65_res_map: Dict[str, bytes],
    grasslte_map: Dict[str, bytes],
    *,
    dark_safe_sport_light: bool = True,
    stats: Optional[Dict[str, object]] = None,
) -> Dict[str, bytes]:
    """Port OS4 sports, sport_record, timer, chronograph, and alarm widgets.

    Returns a dict `{res_name: rebuilt_egmi_bytes}` for each present target `.res`.
    All untouched entries inside each `.res` pack are preserved byte-for-byte.
    """
    out: Dict[str, bytes] = {}
    pack_stats: Dict[str, Dict[str, object]] = {}

    if "sport_record.res" in o65_res_map:
        rebuilt, st = _port_sport_record(o65_res_map["sport_record.res"], grasslte_map)
        out["sport_record.res"] = rebuilt
        pack_stats["sport_record.res"] = st

    if "sports.res" in o65_res_map:
        rebuilt, st = _port_sports(
            o65_res_map["sports.res"],
            grasslte_map,
            dark_safe_sport_light=dark_safe_sport_light,
        )
        out["sports.res"] = rebuilt
        pack_stats["sports.res"] = st

    if "timer.res" in o65_res_map:
        rebuilt, st = _port_timer(o65_res_map["timer.res"], grasslte_map)
        out["timer.res"] = rebuilt
        pack_stats["timer.res"] = st

    if "chronograph.res" in o65_res_map:
        rebuilt, st = _port_chronograph(o65_res_map["chronograph.res"], grasslte_map)
        out["chronograph.res"] = rebuilt
        pack_stats["chronograph.res"] = st

    if "alarm.res" in o65_res_map:
        rebuilt, st = _port_alarm(o65_res_map["alarm.res"], grasslte_map)
        out["alarm.res"] = rebuilt
        pack_stats["alarm.res"] = st

    if stats is not None:
        stats["packs"] = pack_stats
        stats["total_ported"] = sum(int(v["ported_count"]) for v in pack_stats.values())
        stats["total_delta_bytes"] = sum(int(v["delta_bytes"]) for v in pack_stats.values())
    return out


def _collect_romfs_files(root: RomfsDir, prefix: str = "") -> Dict[str, bytes]:
    files: Dict[str, bytes] = {}
    for entry in root.entries:
        path = f"{prefix}/{entry.name}" if prefix else entry.name
        if isinstance(entry, RomfsDir):
            files.update(_collect_romfs_files(entry, path))
        else:
            files[path] = entry.data
    return files


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        description="Port HyperOS 4 sports, sport_record, timer, chronograph, and alarm widgets to o65m."
    )
    parser.add_argument("--o65m", type=Path, required=True, help="Path to o65m vela_app.bin")
    parser.add_argument("--grasslte", type=Path, required=True, help="Path to grasslte vela_app.bin")
    parser.add_argument("--out", type=Path, help="Optional output path for rebuilt vela_app.bin")
    parser.add_argument("--out-dir", type=Path, help="Optional directory to write patched .res files")
    parser.add_argument(
        "--dark-safe-sport-light",
        action=argparse.BooleanOptionalAction,
        default=True,
        help="Dark-tint sports/widgets_preview/widget12_light.bin so white o65m text stays legible (default: True)",
    )
    args = parser.parse_args(argv)

    o65_raw = load_bin(args.o65m, "vela_app.bin")
    vol_name, o_root, _ = parse_romfs(o65_raw, verify_checksums=False)
    o65_res_map: Dict[str, bytes] = {}
    for name in TARGET_RES_NAMES:
        rf = o_root.get_file(name)
        if rf is not None:
            o65_res_map[name] = rf.data

    g_raw = load_bin(args.grasslte, "vela_app.bin")
    _, g_root, _ = parse_romfs(g_raw, verify_checksums=False)
    grasslte_map = _collect_romfs_files(g_root)

    run_stats: Dict[str, object] = {}
    patched = port_sports_time_widgets(
        o65_res_map,
        grasslte_map,
        dark_safe_sport_light=args.dark_safe_sport_light,
        stats=run_stats,
    )

    packs: Dict[str, Dict[str, object]] = run_stats["packs"]  # type: ignore[assignment]
    for name in TARGET_RES_NAMES:
        if name not in packs:
            continue
        st = packs[name]
        print(
            f"[OS4_SPORTS_TIME] {name:18s} ported={st['ported_count']:3d}  "
            f"orig={st['orig_bytes']:>9,} B  new={st['new_bytes']:>9,} B  "
            f"delta={st['delta_bytes']:+,} B"
        )
    print(
        f"[OS4_SPORTS_TIME] TOTAL ported={run_stats['total_ported']}  "
        f"delta={run_stats['total_delta_bytes']:+,} B"
    )

    if args.out_dir is not None:
        args.out_dir.mkdir(parents=True, exist_ok=True)
        for name, data in patched.items():
            (args.out_dir / name).write_bytes(data)
        print(f"[OS4_SPORTS_TIME] Wrote {len(patched)} .res files -> {args.out_dir}")

    if args.out is not None:
        for name, data in patched.items():
            rf = o_root.get_file(name)
            if rf is not None:
                o_root.set_file(name, data, executable=rf.executable)
        rebuilt = build_romfs(vol_name, o_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
        if len(rebuilt) > O65M_STOCK_APP_MAX_SIZE:
            raise ValueError(
                f"Rebuilt vela_app.bin ({len(rebuilt):,} B) exceeds ceiling ({O65M_STOCK_APP_MAX_SIZE:,} B)"
            )
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_bytes(rebuilt)
        sha = hashlib.sha256(rebuilt).hexdigest()[:12]
        print(
            f"[OS4_SPORTS_TIME] Built {args.out} ({len(rebuilt):,} B, "
            f"delta={len(rebuilt) - len(o65_raw):+,} B, sha256={sha})"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
