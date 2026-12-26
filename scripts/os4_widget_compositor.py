#!/usr/bin/env python3
"""
os4_widget_compositor.py — Reusable LVGL v9 image decoder/encoder and HyperOS 4
widget card compositor for REDMI Watch 5 eSIM (`o65m`, FW 3.110.078).

Provides pure-Python + Pillow helpers (with graceful error if Pillow is missing):
  - decode_lvgl_v9_rgba(blob) -> PIL.Image.Image
      Decodes LVGL v9 cf=10 (I8, raw or RLE method=1), cf=16/17 (ARGB8888/XRGB8888,
      raw or RLE method=1), and cf=9 (I4, raw or RLE method=1) to RGBA.
  - encode_lvgl_v9_i8(img, compress=True, dither=True) -> bytes
      Quantizes RGBA to a 256-color BGRA palette (cf=10 I8) with optional
      Floyd-Steinberg dithering and outputs raw (flags=0x0000) or RLE
      (flags=0x0008, method=1) LVGL v9 payload.
  - nine_slice_resize(img, target_w, target_h, corner_px=28) -> PIL.Image.Image
      Resizes a rounded widget card preserving corner radii without distortion.
  - precomposite_os4_card(fg, target_w, target_h, bg_rgb=(18, 22, 28),
                          rim_alpha=36, corner_radius=28) -> PIL.Image.Image
      Composites translucent OS4 layers onto a dark rounded-rect OLED backdrop
      with a subtle 1px glass rim highlight and transparent outer corners.
  - mirror_rtl(img) -> PIL.Image.Image
      Horizontal flip for `_rtl.bin` / `_RTL.bin` widget variants.
"""

from __future__ import annotations

import struct
import sys
from pathlib import Path
from typing import List, Optional, TYPE_CHECKING, Tuple

if TYPE_CHECKING:
    from PIL import Image

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from egmi_res_tool import (  # noqa: E402
    LV_COLOR_FORMAT_I8,
    LV_IMAGE_COMPRESS_RLE,
    LV_IMAGE_FLAGS_COMPRESSED,
    LVGL_V9_MAGIC,
    lv_rle_compress,
    lv_rle_decompress,
)

LV_COLOR_FORMAT_I4 = 9
LV_COLOR_FORMAT_ARGB8888 = 16
LV_COLOR_FORMAT_XRGB8888 = 17


def _require_pillow():
    """Import Pillow lazily and raise a clear RuntimeError if unavailable."""
    try:
        from PIL import Image, ImageDraw
    except ImportError as exc:
        raise RuntimeError(
            "Pillow is required for os4_widget_compositor image operations. "
            "Install it with `pip install Pillow`."
        ) from exc
    return Image, ImageDraw


def _lv_rle_decompress_blk(data: bytes, blk_size: int) -> bytes:
    """Decompress LVGL v9 RLE stream for arbitrary pixel block size."""
    if blk_size == 1:
        return lv_rle_decompress(data, blk_size=1)
    if blk_size <= 0:
        raise ValueError(f"Invalid RLE blk_size: {blk_size}")
    out = bytearray()
    i = 0
    n = len(data)
    while i < n:
        ctrl = data[i]
        i += 1
        if ctrl & 0x80:
            cnt = ctrl & 0x7F
            need = cnt * blk_size
            if cnt == 0 or i + need > n:
                raise ValueError(
                    f"Corrupt RLE literal run: cnt={cnt}, blk_size={blk_size}, rem={n - i}"
                )
            out.extend(data[i : i + need])
            i += need
        else:
            cnt = ctrl
            if cnt == 0 or i + blk_size > n:
                raise ValueError(
                    f"Corrupt RLE repeat run: cnt={cnt}, blk_size={blk_size}, rem={n - i}"
                )
            out.extend(data[i : i + blk_size] * cnt)
            i += blk_size
    return bytes(out)


def decode_lvgl_v9_rgba(blob: bytes) -> "Image.Image":
    """Decode an LVGL v9 binary image blob to an RGBA ``PIL.Image.Image``.

    Supported color formats:
      - ``cf=10`` (I8): 256-entry BGRA palette + 8-bit indices (RAW or RLE method=1)
      - ``cf=9``  (I4): 16-entry BGRA palette + 4-bit packed indices (RAW or RLE method=1)
      - ``cf=16`` (ARGB8888): BGRA pixels (RAW or RLE method=1, blk_size=4)
      - ``cf=17`` (XRGB8888): BGRX pixels with alpha forced to 255 (RAW or RLE method=1)
    """
    Image, _ = _require_pillow()

    if len(blob) < 12:
        raise ValueError(f"Data too short for LVGL v9 header ({len(blob)} < 12 B)")
    magic, cf, flags, w, h, stride, _ = struct.unpack_from("<BBHHHHH", blob, 0)
    if magic != LVGL_V9_MAGIC:
        raise ValueError(f"Invalid LVGL v9 magic: 0x{magic:02x} (expected 0x{LVGL_V9_MAGIC:02x})")
    if w == 0 or h == 0:
        raise ValueError(f"Invalid LVGL v9 dimensions: {w}x{h}")

    if flags == 0:
        body = blob[12:]
    elif flags == LV_IMAGE_FLAGS_COMPRESSED:
        if len(blob) < 24:
            raise ValueError(f"Data too short for LVGL v9 compressed header ({len(blob)} < 24 B)")
        method_word, comp_sz, decomp_sz = struct.unpack_from("<III", blob, 12)
        method = method_word & 0xF
        if method != LV_IMAGE_COMPRESS_RLE:
            raise ValueError(f"Unsupported LVGL v9 compression method: {method} (only RLE=1)")
        if 24 + comp_sz > len(blob):
            raise ValueError(
                f"Truncated RLE payload: need {24 + comp_sz} B, have {len(blob)} B"
            )
        blk_size = 4 if cf in (LV_COLOR_FORMAT_ARGB8888, LV_COLOR_FORMAT_XRGB8888) else 1
        body = _lv_rle_decompress_blk(blob[24 : 24 + comp_sz], blk_size=blk_size)
        if len(body) != decomp_sz:
            raise ValueError(f"RLE decompressed len {len(body)} != header {decomp_sz}")
    else:
        raise ValueError(f"Unsupported LVGL v9 flags: 0x{flags:04x}")

    rgba = bytearray(w * h * 4)

    if cf == LV_COLOR_FORMAT_I8:
        need = 1024 + stride * h
        if len(body) < need:
            raise ValueError(f"Truncated I8 body: {len(body)} < {need}")
        pal = body[:1024]
        pixels = body[1024:]
        dst = 0
        for y in range(h):
            row_off = y * stride
            for x in range(w):
                idx = pixels[row_off + x] * 4
                rgba[dst] = pal[idx + 2]
                rgba[dst + 1] = pal[idx + 1]
                rgba[dst + 2] = pal[idx]
                rgba[dst + 3] = pal[idx + 3]
                dst += 4

    elif cf == LV_COLOR_FORMAT_I4:
        need = 64 + stride * h
        if len(body) < need:
            raise ValueError(f"Truncated I4 body: {len(body)} < {need}")
        pal = body[:64]
        pixels = body[64:]
        dst = 0
        for y in range(h):
            row_off = y * stride
            for x in range(w):
                byte_val = pixels[row_off + (x >> 1)]
                nibble = (byte_val >> 4) if (x & 1) == 0 else (byte_val & 0x0F)
                idx = nibble * 4
                rgba[dst] = pal[idx + 2]
                rgba[dst + 1] = pal[idx + 1]
                rgba[dst + 2] = pal[idx]
                rgba[dst + 3] = pal[idx + 3]
                dst += 4

    elif cf in (LV_COLOR_FORMAT_ARGB8888, LV_COLOR_FORMAT_XRGB8888):
        row_bytes = w * 4
        if stride < row_bytes:
            raise ValueError(f"Invalid stride {stride} < {row_bytes} for cf={cf}")
        need = stride * h
        if len(body) < need:
            raise ValueError(f"Truncated cf={cf} body: {len(body)} < {need}")
        opaque = cf == LV_COLOR_FORMAT_XRGB8888
        dst = 0
        for y in range(h):
            row_off = y * stride
            for x in range(w):
                src = row_off + x * 4
                rgba[dst] = body[src + 2]
                rgba[dst + 1] = body[src + 1]
                rgba[dst + 2] = body[src]
                rgba[dst + 3] = 255 if opaque else body[src + 3]
                dst += 4
    else:
        raise ValueError(f"Unsupported LVGL v9 color format: cf={cf}")

    return Image.frombytes("RGBA", (w, h), bytes(rgba))


def encode_lvgl_v9_i8(
    img: "Image.Image",
    compress: bool = True,
    dither: bool = True,
) -> bytes:
    """Quantize an RGBA PIL Image to 256-color BGRA palette (`cf=10` I8).

    Uses ``FASTOCTREE`` (full 32-bit RGBA alpha-aware quantization) with
    ``FLOYDSTEINBERG`` dithering when ``dither=True``, outputting either RAW
    (``flags=0x0000``) or RLE (``flags=0x0008``, ``method=1``) LVGL v9 payload.
    """
    Image, _ = _require_pillow()

    rgba_img = img.convert("RGBA")
    w, h = rgba_img.size
    if w == 0 or h == 0:
        raise ValueError(f"Cannot encode empty image {w}x{h}")

    dither_mode = Image.Dither.FLOYDSTEINBERG if dither else Image.Dither.NONE
    q = rgba_img.quantize(colors=256, method=Image.Quantize.FASTOCTREE, dither=dither_mode)
    raw_pal = q.getpalette(rawmode="RGBA") or []

    pal_bgra = bytearray(1024)
    n_colors = min(256, len(raw_pal) // 4)
    for i in range(n_colors):
        r, g, b, a = raw_pal[i * 4 : i * 4 + 4]
        pal_bgra[i * 4 + 0] = b
        pal_bgra[i * 4 + 1] = g
        pal_bgra[i * 4 + 2] = r
        pal_bgra[i * 4 + 3] = a

    indices = q.tobytes()
    if len(indices) != w * h:
        raise ValueError(f"Quantized index buffer length {len(indices)} != {w * h}")
    raw_body = bytes(pal_bgra) + indices

    if not compress:
        hdr = struct.pack("<BBHHHHH", LVGL_V9_MAGIC, LV_COLOR_FORMAT_I8, 0, w, h, w, 0)
        return hdr + raw_body

    # Xiaomi LVGL v9 RLE convention: trailing 0x00 sentinel byte in decompressed stream.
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


def nine_slice_resize(
    img: "Image.Image",
    target_w: int,
    target_h: int,
    corner_px: int = 28,
) -> "Image.Image":
    """Resize a rounded widget card using 9-slice scaling to preserve corner radii."""
    Image, _ = _require_pillow()

    src = img.convert("RGBA")
    sw, sh = src.size
    if target_w <= 0 or target_h <= 0:
        raise ValueError(f"Invalid target dimensions: {target_w}x{target_h}")
    if (sw, sh) == (target_w, target_h):
        return src.copy()

    # Clamp corner size so middle slices remain non-empty on both source and target.
    c = max(0, min(corner_px, (sw - 1) // 2, (sh - 1) // 2, (target_w - 1) // 2, (target_h - 1) // 2))
    if c == 0:
        return src.resize((target_w, target_h), Image.Resampling.LANCZOS)

    out = Image.new("RGBA", (target_w, target_h), (0, 0, 0, 0))
    mw_src = sw - 2 * c
    mh_src = sh - 2 * c
    mw_dst = target_w - 2 * c
    mh_dst = target_h - 2 * c

    resample = Image.Resampling.LANCZOS

    # 4 corners (1:1 copy, no distortion)
    out.paste(src.crop((0, 0, c, c)), (0, 0))
    out.paste(src.crop((sw - c, 0, sw, c)), (target_w - c, 0))
    out.paste(src.crop((0, sh - c, c, sh)), (0, target_h - c))
    out.paste(src.crop((sw - c, sh - c, sw, sh)), (target_w - c, target_h - c))

    # 4 edges (1D stretch)
    out.paste(src.crop((c, 0, sw - c, c)).resize((mw_dst, c), resample), (c, 0))
    out.paste(src.crop((c, sh - c, sw - c, sh)).resize((mw_dst, c), resample), (c, target_h - c))
    out.paste(src.crop((0, c, c, sh - c)).resize((c, mh_dst), resample), (0, c))
    out.paste(src.crop((sw - c, c, sw, sh - c)).resize((c, mh_dst), resample), (target_w - c, c))

    # Center fill
    if mw_src > 0 and mh_src > 0 and mw_dst > 0 and mh_dst > 0:
        out.paste(src.crop((c, c, sw - c, sh - c)).resize((mw_dst, mh_dst), resample), (c, c))

    return out


def extract_fullbleed_os4_surface(
    src: "Image.Image",
    target_w: int,
    target_h: int,
    bg_rgb: Optional[Tuple[int, int, int]] = None,
) -> "Image.Image":
    """Strip grasslte's circular/stadium pill padding & corners, returning a full-bleed RGBA surface.

    grasslte's 416x176 OS4 widget cards have R~82px transparent stadium-pill corners and
    (4,5,4,5) outer padding. Extending each opaque interior row outward to the full image
    width eliminates circular-watch corner cutouts and flat-gray corner seams before
    applying o65m's exact rectangular squircle mask (R=36 for 416x200, R=32 for 384x180).
    """
    Image, _ = _require_pillow()
    rgba = src.convert("RGBA")
    sw, sh = rgba.size
    px = rgba.load()
    alpha_band = rgba.getchannel("A")
    _, max_a = alpha_band.getextrema()
    if max_a == 0:
        fill = (bg_rgb[0], bg_rgb[1], bg_rgb[2], 255) if bg_rgb else (18, 22, 28, 255)
        return Image.new("RGBA", (target_w, target_h), fill)

    thr = max(16, int(max_a * 0.85))
    row_spans: List[Optional[Tuple[int, int]]] = []
    for y in range(sh):
        xl = -1
        xr = -1
        for x in range(sw):
            if px[x, y][3] >= thr:
                xl = x
                break
        if xl >= 0:
            for x in range(sw - 1, xl - 1, -1):
                if px[x, y][3] >= thr:
                    xr = x
                    break
        row_spans.append((xl, xr) if xl >= 0 and xr >= xl else None)

    active_ys = [y for y, sp in enumerate(row_spans) if sp is not None]
    if not active_ys:
        fill = (bg_rgb[0], bg_rgb[1], bg_rgb[2], 255) if bg_rgb else (18, 22, 28, 255)
        return Image.new("RGBA", (target_w, target_h), fill)

    y_top, y_bot = active_ys[0], active_ys[-1]
    # Inset vertically by 2px when tall enough to avoid top/bottom AA fringe pixels.
    if y_bot - y_top >= 12:
        y_top += 2
        y_bot -= 2

    crop_h = y_bot - y_top + 1
    full = Image.new("RGBA", (sw, crop_h), (0, 0, 0, 255))
    fpx = full.load()
    for oy, y in enumerate(range(y_top, y_bot + 1)):
        sp = row_spans[y]
        if sp is None:
            continue
        xl, xr = sp
        # Inset horizontally by 2px when wide enough to sample clean interior gradient pixels.
        if xr - xl >= 12:
            xl += 2
            xr -= 2
        left_p = px[xl, y]
        right_p = px[xr, y]
        for x in range(0, xl):
            fpx[x, oy] = left_p
        for x in range(xl, xr + 1):
            fpx[x, oy] = px[x, y]
        for x in range(xr + 1, sw):
            fpx[x, oy] = right_p

    resized = full.resize((target_w, target_h), Image.Resampling.LANCZOS)
    if bg_rgb is not None:
        base = Image.new("RGBA", (target_w, target_h), (bg_rgb[0], bg_rgb[1], bg_rgb[2], 255))
        resized = Image.alpha_composite(base, resized)
    return resized


def precomposite_os4_card(
    fg: "Image.Image",
    target_w: int,
    target_h: int,
    bg_rgb: Tuple[int, int, int] = (18, 22, 28),
    rim_alpha: int = 28,
    corner_radius: int = 36,
    stock_mask: Optional["Image.Image"] = None,
    fullbleed: bool = True,
) -> "Image.Image":
    """Composite an OS4 foreground onto a clean OLED card matching o65m's exact corner mask.

    When ``stock_mask`` (an L-mode alpha image from o65m stock) is provided, the output
    matches o65m's exact squircle corner geometry pixel-for-pixel. When ``fullbleed=True``
    (default for live widget backgrounds), grasslte's R~82px stadium-pill corners are
    edge-extended to full bleed before masking so corners never clip o65m text.
    """
    Image, ImageDraw = _require_pillow()
    from PIL import ImageChops, ImageFilter

    if target_w <= 0 or target_h <= 0:
        raise ValueError(f"Invalid target card dimensions: {target_w}x{target_h}")

    r = max(0, min(corner_radius, target_w // 2, target_h // 2))

    if stock_mask is not None and stock_mask.size == (target_w, target_h):
        mask = stock_mask.convert("L")
    else:
        ss = 2
        mask_hi = Image.new("L", (target_w * ss, target_h * ss), 0)
        mdraw = ImageDraw.Draw(mask_hi)
        mdraw.rounded_rectangle(
            (0, 0, target_w * ss - 1, target_h * ss - 1),
            radius=r * ss,
            fill=255,
        )
        mask = mask_hi.resize((target_w, target_h), Image.Resampling.LANCZOS)

    fg_rgba = fg.convert("RGBA")
    if fullbleed:
        card = extract_fullbleed_os4_surface(fg_rgba, target_w, target_h, bg_rgb=bg_rgb)
    else:
        card = Image.new("RGBA", (target_w, target_h), (bg_rgb[0], bg_rgb[1], bg_rgb[2], 255))
        if fg_rgba.size != (target_w, target_h):
            fg_rgba = nine_slice_resize(fg_rgba, target_w, target_h, corner_px=min(r, 28))
        card = Image.alpha_composite(card, fg_rgba)

    clipped = Image.new("RGBA", (target_w, target_h), (0, 0, 0, 0))
    clipped.paste(card, (0, 0), mask)

    # Subtle 1px HyperOS 4 glass rim highlight following the exact o65m mask perimeter.
    if rim_alpha > 0:
        padded = Image.new("L", (target_w + 2, target_h + 2), 0)
        padded.paste(mask, (1, 1))
        eroded = padded.filter(ImageFilter.MinFilter(3)).crop((1, 1, target_w + 1, target_h + 1))
        rim_edge = ImageChops.subtract(mask, eroded)
        scale = max(0, min(255, rim_alpha)) / 255.0
        rim_a = rim_edge.point(lambda v: int(round(v * scale)))
        rim_layer = Image.new("RGBA", (target_w, target_h), (255, 255, 255, 0))
        rim_layer.putalpha(rim_a)
        clipped = Image.alpha_composite(clipped, rim_layer)

    return clipped


def mirror_rtl(img: "Image.Image") -> "Image.Image":
    """Return a horizontally mirrored copy of ``img`` for `_rtl.bin` / `_RTL.bin`."""
    Image, _ = _require_pillow()
    return img.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
