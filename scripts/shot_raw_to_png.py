#!/usr/bin/env python3
"""Convert o65m_core raw screenshot dumps (O65S header) to lossless PNG.

Zero external dependencies (uses only Python stdlib struct + zlib).

Usage:
    python3 scripts/shot_raw_to_png.py shot.raw [out.png]
    python3 scripts/shot_raw_to_png.py /tmp/shot_*.raw
"""

from __future__ import annotations

import struct
import sys
import zlib
from pathlib import Path

SHOT_MAGIC = 0x5335364F  # "O65S" little-endian
CF_RGB888 = 0x0F
CF_ARGB8888 = 0x10
CF_XRGB8888 = 0x11
CF_RGB565 = 0x12


def _png_chunk(tag: bytes, data: bytes) -> bytes:
    crc = zlib.crc32(tag + data) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)


def encode_rgb_png(rgb: bytes, width: int, height: int) -> bytes:
    row_bytes = width * 3
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # filter type None
        raw.extend(rgb[y * row_bytes : (y + 1) * row_bytes])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    idat = zlib.compress(bytes(raw), level=6)
    return b"\x89PNG\r\n\x1a\n" + _png_chunk(b"IHDR", ihdr) + _png_chunk(b"IDAT", idat) + _png_chunk(b"IEND", b"")


def convert_raw_to_png(in_path: Path, out_path: Path | None = None) -> Path:
    blob = in_path.read_bytes()
    if len(blob) < 16:
        raise ValueError(f"{in_path}: too small ({len(blob)} B)")

    magic, width, height, stride, cf, _rsv, data_size = struct.unpack_from("<IHHHBB I", blob, 0)
    if magic != SHOT_MAGIC:
        raise ValueError(f"{in_path}: invalid magic 0x{magic:08x} (expected 0x{SHOT_MAGIC:08x})")
    if len(blob) < 16 + data_size:
        raise ValueError(f"{in_path}: truncated payload ({len(blob) - 16} < {data_size})")

    pix = blob[16 : 16 + data_size]
    rgb = bytearray(width * height * 3)
    out_i = 0

    for y in range(height):
        row = y * stride
        if cf == CF_RGB565:
            for x in range(width):
                p = pix[row + x * 2] | (pix[row + x * 2 + 1] << 8)
                rgb[out_i] = ((p >> 11) & 0x1F) * 255 // 31
                rgb[out_i + 1] = ((p >> 5) & 0x3F) * 255 // 63
                rgb[out_i + 2] = (p & 0x1F) * 255 // 31
                out_i += 3
        elif cf in (CF_ARGB8888, CF_XRGB8888):
            for x in range(width):
                b = pix[row + x * 4]
                g = pix[row + x * 4 + 1]
                r = pix[row + x * 4 + 2]
                rgb[out_i] = r
                rgb[out_i + 1] = g
                rgb[out_i + 2] = b
                out_i += 3
        elif cf == CF_RGB888:
            for x in range(width):
                rgb[out_i] = pix[row + x * 3 + 2]
                rgb[out_i + 1] = pix[row + x * 3 + 1]
                rgb[out_i + 2] = pix[row + x * 3]
                out_i += 3
        else:
            raise ValueError(f"{in_path}: unsupported LVGL color format 0x{cf:02x}")

    dest = out_path or in_path.with_suffix(".png")
    dest.write_bytes(encode_rgb_png(bytes(rgb), width, height))
    return dest


def main(argv: list[str]) -> int:
    if len(argv) < 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    if len(argv) == 3 and argv[2].lower().endswith(".png"):
        out = convert_raw_to_png(Path(argv[1]), Path(argv[2]))
        print(f"Wrote {out}")
        return 0
    for arg in argv[1:]:
        out = convert_raw_to_png(Path(arg))
        print(f"Wrote {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
