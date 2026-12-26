#!/usr/bin/env python3
"""
liquid_glass_control_center.py — Restyle REDMI Watch 5 eSIM (`o65m`) Control Center
(`control_center.res`) 128x128 circular toggle buttons into HyperOS 4 / WatchOS-style
Liquid Glass tiles (translucent optical glass body + directional Fresnel specular rim
+ crisp opaque center glyph).

Runs after `port_q65_assets.py` Step 3b so both q65-ported HyperOS 4 glyphs and
o65m-exclusive / stock glyphs receive identical, cohesive Liquid Glass styling while
strictly preserving native 128x128 dimensions and RAW/RLE LVGL v9 I8 flags.
"""

from __future__ import annotations

import argparse
import math
import sys
from pathlib import Path
from typing import Dict, Optional, Tuple

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from egmi_res_tool import (  # noqa: E402
    LV_IMAGE_FLAGS_COMPRESSED,
    bkdr1313,
    build_egmi_res,
    encode_lvgl_v9_i8,
    parse_egmi_res,
    parse_romfs,
    DATA_ALIGN,
    IMAGE_PAD_ALIGN,
    build_romfs,
)

# Exact classification of all 26 known 128x128 Control Center circular buttons in o65m.
CONTROL_CENTER_TILE_MODES: Dict[int, str] = {
    # Off / default tiles (15)
    bkdr1313("disturb_close.bin"): "close",
    bkdr1313("flashlight_all.bin"): "close",
    bkdr1313("interconnect_close.bin"): "close",
    bkdr1313("bright_close_OS2.bin"): "close",
    bkdr1313("setting_all.bin"): "close",
    bkdr1313("mobile_network_close.bin"): "close",
    bkdr1313("raise_close.bin"): "close",
    bkdr1313("drain_all_OS2.bin"): "close",
    bkdr1313("mute_close.bin"): "close",
    bkdr1313("drain_all.bin"): "close",
    bkdr1313("bright_close.bin"): "close",
    bkdr1313("findphone_all.bin"): "close",
    bkdr1313("air_mode_close.bin"): "close",
    bkdr1313("battery_all.bin"): "close",
    bkdr1313("earphone_close.bin"): "close",
    # Active / toggled-on tiles (9)
    bkdr1313("air_mode_open.bin"): "open",
    bkdr1313("interconnect_open.bin"): "open",
    bkdr1313("disturb_open.bin"): "open",
    bkdr1313("bright_open_OS2.bin"): "open",
    bkdr1313("raise_open.bin"): "open",
    bkdr1313("earphone_open.bin"): "open",
    bkdr1313("bright_open.bin"): "open",
    bkdr1313("mute_open.bin"): "open",
    bkdr1313("mobile_network_open.bin"): "open",
    # Disabled / unavailable tiles (2)
    bkdr1313("air_mode_forbid.bin"): "forbid",
    bkdr1313("mobile_network_forbid.bin"): "forbid",
}


def _decode_i8_body(data: bytes) -> Optional[Tuple[int, int, int, int, bytes]]:
    from port_q65_assets import decode_lvgl_v9_i8_body

    return decode_lvgl_v9_i8_body(data)


def _decode_i8_pil(data: bytes):
    from port_q65_assets import decode_lvgl_v9_i8_to_pil

    return decode_lvgl_v9_i8_to_pil(data)


def _is_circular_tile(img) -> bool:
    """Verify the 128x128 image has transparent corners and an interior circular fill."""
    w, h = img.size
    if (w, h) != (128, 128):
        return False
    corners = (
        img.getpixel((0, 0))[3],
        img.getpixel((w - 1, 0))[3],
        img.getpixel((0, h - 1))[3],
        img.getpixel((w - 1, h - 1))[3],
    )
    if max(corners) > 16:
        return False
    ring_samples = (
        img.getpixel((64, 15))[3],
        img.getpixel((64, 112))[3],
        img.getpixel((15, 64))[3],
        img.getpixel((112, 64))[3],
    )
    return min(ring_samples) >= 24


def infer_tile_mode(entry_hash: int, img) -> str:
    """Return 'close', 'open', or 'forbid' for a 128x128 Control Center tile."""
    known = CONTROL_CENTER_TILE_MODES.get(entry_hash)
    if known is not None:
        return known
    bg_r, bg_g, bg_b, bg_a = img.getpixel((64, 15))
    l_bg = (bg_r + bg_g + bg_b) / 3.0
    # q65 ice-white open or stock blue open
    if bg_a >= 200 and (l_bg > 195.0 or (bg_b - bg_r) > 60):
        return "open"
    return "close"


def extract_glyph_mask(img) -> list[list[float]]:
    """Extract a crisp anti-aliased glyph mask t in [0.0, 1.0] from any 128x128 tile.

    Handles all 4 source conventions cleanly:
      1) o65m stock dark-gray close (opaque dark bg, white or dimmed-gray glyph)
      2) o65m stock blue open (opaque blue bg, white glyph)
      3) q65 frosted-glass close (translucent bg_a < 200, opaque white glyph)
      4) q65 ice-white open (opaque bright bg l_bg > 195, colored glyph)
    """
    w, h = img.size
    px = img.load()
    # Sample 4 interior ring points away from center glyph and outer rim
    samples = [px[64, 14], px[64, 113], px[14, 64], px[113, 64]]
    bg_r = sum(s[0] for s in samples) / 4.0
    bg_g = sum(s[1] for s in samples) / 4.0
    bg_b = sum(s[2] for s in samples) / 4.0
    bg_a = sum(s[3] for s in samples) / 4.0
    l_bg = (bg_r + bg_g + bg_b) / 3.0

    cx = (w - 1) / 2.0
    cy = (h - 1) / 2.0
    glyph_radius_limit = 52.0  # stay strictly inside the circle rim

    raw = [[0.0] * w for _ in range(h)]
    max_val = 0.0

    if bg_a < 200.0:
        # Case 3: q65 frosted translucent close tile -> glyph stands out by higher alpha & brightness
        denom_a = max(1.0, 255.0 - bg_a)
        for y in range(h):
            dy = y - cy
            for x in range(w):
                if math.hypot(x - cx, dy) > glyph_radius_limit:
                    continue
                r, g, b, a = px[x, y]
                t_a = (a - bg_a) / denom_a
                if t_a > 0.02:
                    v = min(1.0, max(0.0, t_a))
                    raw[y][x] = v
                    if v > max_val:
                        max_val = v
    elif l_bg > 195.0:
        # Case 4: q65 ice-white open tile -> colored glyph stands out by chromatic distance from bg
        for y in range(h):
            dy = y - cy
            for x in range(w):
                if math.hypot(x - cx, dy) > glyph_radius_limit:
                    continue
                r, g, b, a = px[x, y]
                if a < 16:
                    continue
                dist = max(abs(r - bg_r), abs(g - bg_g), abs(b - bg_b))
                if dist > 8.0:
                    raw[y][x] = dist
                    if dist > max_val:
                        max_val = dist
    else:
        # Cases 1 & 2: o65m stock dark-gray close/forbid or blue open -> glyph is brighter than bg
        for y in range(h):
            dy = y - cy
            for x in range(w):
                if math.hypot(x - cx, dy) > glyph_radius_limit:
                    continue
                r, g, b, a = px[x, y]
                if a < 16:
                    continue
                l_cur = (r + g + b) / 3.0
                diff = l_cur - l_bg
                if diff > 4.0:
                    raw[y][x] = diff
                    if diff > max_val:
                        max_val = diff

    if max_val <= 1e-6:
        return raw

    # Normalize so dimmed forbid glyphs and colored q65 glyphs both reach full crisp mask 1.0
    inv = 1.0 / max_val
    for y in range(h):
        row = raw[y]
        for x in range(w):
            v = row[x] * inv
            if v <= 0.02:
                row[x] = 0.0
            elif v >= 0.96:
                row[x] = 1.0
            else:
                row[x] = v
    return raw


def render_liquid_glass_tile(glyph_mask: list[list[float]], mode: str = "close"):
    """Render a 128x128 WatchOS-26 / HyperOS-4 Liquid Glass circular button."""
    from PIL import Image

    w, h = 128, 128
    cx, cy = 63.5, 63.5
    radius = 62.5

    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    px = out.load()

    for y in range(h):
        dy = y - cy
        row = glyph_mask[y]
        for x in range(w):
            dx = x - cx
            dist = math.hypot(dx, dy)
            if dist > radius + 0.75:
                continue

            # Smooth 1.2px anti-aliased outer circle coverage
            circle_cov = max(0.0, min(1.0, (radius + 0.5 - dist) / 1.15))
            if circle_cov <= 0.0:
                continue

            # Normalized radial position (0 at center, 1 at rim)
            r_norm = min(1.0, dist / radius)
            # Directional light vector: top-left primary light (-135 deg) + opposite bottom-right caustic bounce (+45 deg)
            angle = math.atan2(dy, dx)
            tl_align = 0.5 + 0.5 * math.cos(angle + 2.35619449)  # peak at -135 deg (top-left)
            br_align = 0.5 + 0.5 * math.cos(angle - 0.78539816)  # peak at +45 deg (bottom-right)
            rim_dir = 0.68 * (tl_align ** 2.2) + 0.32 * (br_align ** 2.6)

            # Razor-sharp ~1.0px optical Fresnel specular rim right inside the outer edge
            rim_dist = abs(dist - (radius - 0.85))
            rim_band = max(0.0, 1.0 - rim_dist / 0.98)
            rim_band = rim_band * rim_band * (3.0 - 2.0 * rim_band)  # smoothstep

            if mode == "open":
                # Active Liquid Glass v2: clean uniform sheer sapphire-blue glass + single crisp Fresnel rim
                # (no inner bevel band so 256-color I8 quantization never creates a double-ring halo).
                body_r, body_g, body_b = 34.0, 128.0, 255.0
                body_a = 104.0 + 14.0 * (r_norm ** 3.0)
                rim_a = rim_band * (68.0 + 158.0 * rim_dir)
                rim_r, rim_g, rim_b = 232.0, 246.0, 255.0
                glyph_rgb = (255.0, 255.0, 255.0)
                glyph_a = 255.0
            elif mode == "forbid":
                # Disabled Liquid Glass v2: ultra-sheer smoked glass + muted icon
                body_r, body_g, body_b = 196.0, 204.0, 220.0
                body_a = 16.0 + 6.0 * (r_norm ** 3.0)
                rim_a = rim_band * (26.0 + 66.0 * rim_dir)
                rim_r, rim_g, rim_b = 238.0, 244.0, 255.0
                glyph_rgb = (228.0, 232.0, 240.0)
                glyph_a = 115.0
            else:
                # Default / Off Liquid Glass v2: silky-clean sheer crystal glass (alpha ~24..34)
                # with a single razor-sharp directional Fresnel specular rim and zero inner ring.
                body_r, body_g, body_b = 205.0, 214.0, 232.0
                body_a = 24.0 + 10.0 * (r_norm ** 3.0)
                rim_a = rim_band * (42.0 + 158.0 * rim_dir)
                rim_r, rim_g, rim_b = 255.0, 255.0, 255.0
                glyph_rgb = (255.0, 255.0, 255.0)
                glyph_a = 255.0

            # Porter-Duff "rim over body" inside the circle
            ba = min(255.0, body_a) / 255.0
            ra = min(255.0, rim_a) / 255.0
            out_a = ra + ba * (1.0 - ra)
            if out_a > 1e-6:
                out_r = (rim_r * ra + body_r * ba * (1.0 - ra)) / out_a
                out_g = (rim_g * ra + body_g * ba * (1.0 - ra)) / out_a
                out_b = (rim_b * ra + body_b * ba * (1.0 - ra)) / out_a
            else:
                out_r = out_g = out_b = 0.0

            # Composite opaque/anti-aliased center glyph over the glass disc
            t = row[x]
            if t > 0.0:
                ga = (glyph_a / 255.0) * t
                comp_a = ga + out_a * (1.0 - ga)
                if comp_a > 1e-6:
                    out_r = (glyph_rgb[0] * ga + out_r * out_a * (1.0 - ga)) / comp_a
                    out_g = (glyph_rgb[1] * ga + out_g * out_a * (1.0 - ga)) / comp_a
                    out_b = (glyph_rgb[2] * ga + out_b * out_a * (1.0 - ga)) / comp_a
                out_a = comp_a

            final_a = int(round(max(0.0, min(255.0, out_a * 255.0 * circle_cov))))
            if final_a == 0:
                px[x, y] = (0, 0, 0, 0)
            else:
                px[x, y] = (
                    int(round(max(0.0, min(255.0, out_r)))),
                    int(round(max(0.0, min(255.0, out_g)))),
                    int(round(max(0.0, min(255.0, out_b)))),
                    final_a,
                )

    return out


def restyle_control_center_liquid_glass(entries: Dict[int, bytes]) -> Dict[int, bytes]:
    """Convert all 128x128 circular Control Center tiles in `entries` to Liquid Glass I8.

    Returns a dict of `{entry_hash: encoded_i8_payload}` for every modified tile.
    """
    staged: Dict[int, bytes] = {}
    for entry_hash, payload in entries.items():
        dec = _decode_i8_body(payload)
        if dec is None or dec[:2] != (128, 128):
            continue
        src_img = _decode_i8_pil(payload)
        if src_img is None or not _is_circular_tile(src_img):
            continue
        mode = infer_tile_mode(entry_hash, src_img)
        glyph_mask = extract_glyph_mask(src_img)
        glass_img = render_liquid_glass_tile(glyph_mask, mode=mode)
        compress = dec[3] == LV_IMAGE_FLAGS_COMPRESSED
        new_payload = encode_lvgl_v9_i8(glass_img, compress=compress)
        # Round-trip header verification
        chk = _decode_i8_body(new_payload)
        if chk is None or chk[:2] != (128, 128) or chk[3] != dec[3]:
            raise ValueError(f"Invalid Liquid Glass Control Center tile 0x{entry_hash:08x}")
        staged[entry_hash] = new_payload
    return staged


def render_preview_mockup(entries: Dict[int, bytes], preview_path: Path) -> None:
    """Render a realistic 432x514 Control Center preview over a blurred watchface."""
    from PIL import Image, ImageDraw, ImageFilter

    # Build a rich blurred watchface backdrop (violet/indigo/rose gradient similar to reference photo)
    bg = Image.new("RGB", (432, 514), (24, 16, 36))
    draw = ImageDraw.Draw(bg)
    draw.ellipse((-60, -40, 290, 280), fill=(118, 72, 148))
    draw.ellipse((150, 120, 490, 480), fill=(142, 84, 168))
    draw.ellipse((-40, 280, 280, 560), fill=(86, 112, 178))
    draw.ellipse((190, -20, 460, 230), fill=(68, 52, 122))
    bg = bg.filter(ImageFilter.GaussianBlur(radius=42))
    # Simulate watch's subtle dim overlay over blurred watchface
    dim = Image.new("RGBA", (432, 514), (10, 8, 18, 72))
    canvas = Image.alpha_composite(bg.convert("RGBA"), dim)

    # 3x3 grid: mix of off-state glass buttons and 2 on-state blue glass buttons
    grid_names = [
        "findphone_all.bin", "flashlight_all.bin", "drain_all_OS2.bin",
        "setting_all.bin", "raise_close.bin", "mute_open.bin",
        "battery_all.bin", "bright_close_OS2.bin", "disturb_open.bin",
    ]
    xs = [18, 152, 286]
    ys = [74, 208, 342]
    for idx, name in enumerate(grid_names):
        h = bkdr1313(name)
        if h not in entries:
            continue
        tile = _decode_i8_pil(entries[h])
        if tile is None:
            continue
        r, c = divmod(idx, 3)
        canvas.alpha_composite(tile, (xs[c], ys[r]))

    preview_path.parent.mkdir(parents=True, exist_ok=True)
    canvas.convert("RGB").save(preview_path)


def restyle_common_battery_mask(entries: Dict[int, bytes]) -> Dict[int, bytes]:
    """Fix stock `common.res/battery_around.bin` opaque black outer stencil.

    Stock o65m draws a progress bar behind `battery_around.bin` (64x34 I8), whose
    621 outer opaque-black pixels `(0, 0, 0, 255)` blended into OS 3's pure-black
    Control Center but show up as a black rectangle over the blurred watchface.
    This clears all opaque outer stencil pixels to transparent while drawing a
    crisp 1px translucent glass rim along the battery cutout perimeter.
    """
    h_bat = bkdr1313("battery_around.bin")
    raw = entries.get(h_bat)
    if raw is None:
        return {}
    decoded = _decode_i8_body(raw)
    if decoded is None:
        return {}
    w, h_px, flags, _stride, _body = decoded
    img = _decode_i8_pil(raw)
    if img is None:
        return {}

    rgba = img.convert("RGBA")
    px = rgba.load()

    # Identify opaque-black stencil pixels vs transparent battery interior cutout
    is_stencil = [
        [
            (px[x, y][3] > 200 and px[x, y][0] < 30 and px[x, y][1] < 30 and px[x, y][2] < 30)
            for x in range(w)
        ]
        for y in range(h_px)
    ]
    is_cutout = [[(px[x, y][3] < 30) for x in range(w)] for y in range(h_px)]

    from PIL import Image
    out = Image.new("RGBA", (w, h_px), (0, 0, 0, 0))
    opx = out.load()
    for y in range(h_px):
        for x in range(w):
            if is_stencil[y][x]:
                # Keep a 1px crisp translucent white glass rim right along the battery cutout
                touches_cutout = False
                for dy in (-1, 0, 1):
                    ny = y + dy
                    if ny < 0 or ny >= h_px:
                        continue
                    for dx in (-1, 0, 1):
                        nx = x + dx
                        if 0 <= nx < w and is_cutout[ny][nx]:
                            touches_cutout = True
                            break
                    if touches_cutout:
                        break
                opx[x, y] = (255, 255, 255, 165) if touches_cutout else (0, 0, 0, 0)
            else:
                opx[x, y] = px[x, y]

    compressed = bool(flags & LV_IMAGE_FLAGS_COMPRESSED)
    return {h_bat: encode_lvgl_v9_i8(out, compress=compressed)}


def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Restyle o65m Control Center tiles into Liquid Glass.")
    parser.add_argument("--in-app", type=Path, required=True, help="Input o65m vela_app.bin")
    parser.add_argument("--out-app", type=Path, help="Output patched vela_app.bin")
    parser.add_argument("--preview", type=Path, help="Optional PNG preview mockup path")
    args = parser.parse_args(argv)

    raw = args.in_app.read_bytes()
    vol_name, root, orig_size = parse_romfs(raw, verify_checksums=False)
    cc_rf = root.get_file("control_center.res")
    if cc_rf is None:
        raise SystemExit("control_center.res not found in input vela_app.bin")

    app_hash, entries = parse_egmi_res(cc_rf.data)
    staged = restyle_control_center_liquid_glass(entries)
    delta = sum(len(v) - len(entries[k]) for k, v in staged.items())
    entries.update(staged)
    print(f"Liquid Glass Control Center: restyled {len(staged)} tiles (delta {delta:+d} bytes)")

    if args.preview is not None:
        render_preview_mockup(entries, args.preview)
        print(f"Preview saved to {args.preview}")

    if args.out_app is not None:
        root.set_file("control_center.res", build_egmi_res(app_hash, entries), executable=cc_rf.executable)
        rebuilt = build_romfs(vol_name, root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
        args.out_app.write_bytes(rebuilt)
        print(f"Wrote patched ROMFS ({len(rebuilt)} bytes) to {args.out_app}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
