#!/usr/bin/env python3
"""
svg2vmot.py — Compile 1 to 8 SVG <path d="..."> keyframes into compact `.vmot`
binary vector-morph assets (or zero-dependency C header arrays) for VelaMotion
(`motion-vg-o65m`) on REDMI Watch 5 eSIM (Vivante VG-Lite GPU).

Features:
  - Pure Python stdlib only (no cairo, no svgpathtools, no external deps).
  - Parses SVG path commands M/m, L/l, H/h, V/v, C/c, Q/q, Z/z.
  - Normalizes all segments to cubic Beziers, and automatically subdivides
    segments via De Casteljau so single-contour SVG silhouettes (even with different
    segment counts!) smoothly morph into each other on VG-Lite.
  - Outputs binary `.vmot` (Q4 fixed-point int16 coordinates = 4 B/point) or
    a ready-to-embed C `static const uint8_t` array.

Example:
  python3 scripts/svg2vmot.py --from play.svg --to pause.svg --out play_pause.vmot
  python3 scripts/svg2vmot.py --from-d "M 20 15 L 85 50 L 20 85 Z" \
      --to-d "M 22 18 L 78 18 L 78 82 L 22 82 Z" --c-name vm_play_stop --c-out icon.h
"""

from __future__ import annotations

import argparse
import math
import re
import struct
import xml.etree.ElementTree as ET
from pathlib import Path
from typing import List, Tuple

VMOT_MAGIC = 0x544F4D56  # "VMOT"
VMOT_VERSION = 1

VLC_OP_END = 0x00
VLC_OP_CLOSE = 0x01
VLC_OP_MOVE = 0x02
VLC_OP_CUBIC = 0x08

Point = Tuple[float, float]
Cubic = Tuple[Point, Point, Point, Point]  # (p0, c1, c2, p3)

TOKEN_RE = re.compile(r"[MmLlHhVvCcQqZz]|[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?")


def parse_svg_path_to_cubics(d: str) -> List[Cubic]:
    """Parse an SVG path `d` string into a normalized list of absolute cubic Beziers."""
    if TOKEN_RE.sub("", d).strip(" ,\t\n\r"):
        raise ValueError("Unsupported SVG path command or character")
    tokens = TOKEN_RE.findall(d)
    if not tokens or tokens[0] not in ("M", "m"):
        raise ValueError("Expected an initial SVG move")
    idx = 0
    cmd = ""
    cx, cy = 0.0, 0.0
    sx, sy = 0.0, 0.0
    cubics: List[Cubic] = []

    def next_f() -> float:
        nonlocal idx
        if idx >= len(tokens) or tokens[idx].isalpha():
            raise ValueError(f"Missing coordinate for {cmd}")
        val = float(tokens[idx])
        if not math.isfinite(val):
            raise ValueError("Non-finite SVG coordinate")
        idx += 1
        return val

    def line_to_cubic(p0: Point, p1: Point) -> Cubic:
        c1 = (p0[0] + (p1[0] - p0[0]) / 3.0, p0[1] + (p1[1] - p0[1]) / 3.0)
        c2 = (p0[0] + 2.0 * (p1[0] - p0[0]) / 3.0, p0[1] + 2.0 * (p1[1] - p0[1]) / 3.0)
        return (p0, c1, c2, p1)

    def quad_to_cubic(p0: Point, q: Point, p1: Point) -> Cubic:
        c1 = (p0[0] + 2.0 / 3.0 * (q[0] - p0[0]), p0[1] + 2.0 / 3.0 * (q[1] - p0[1]))
        c2 = (p1[0] + 2.0 / 3.0 * (q[0] - p1[0]), p1[1] + 2.0 / 3.0 * (q[1] - p1[1]))
        return (p0, c1, c2, p1)

    while idx < len(tokens):
        t = tokens[idx]
        if t.isalpha():
            cmd = t
            idx += 1
        if cmd in ("M", "m"):
            if cubics:
                raise ValueError("Only one SVG contour is supported")
            x, y = next_f(), next_f()
            if cmd == "m":
                x += cx
                y += cy
            cx, cy = x, y
            sx, sy = x, y
            cmd = "L" if cmd == "M" else "l"
        elif cmd in ("L", "l"):
            x, y = next_f(), next_f()
            if cmd == "l":
                x += cx
                y += cy
            cubics.append(line_to_cubic((cx, cy), (x, y)))
            cx, cy = x, y
        elif cmd in ("H", "h"):
            x = next_f()
            if cmd == "h":
                x += cx
            cubics.append(line_to_cubic((cx, cy), (x, cy)))
            cx = x
        elif cmd in ("V", "v"):
            y = next_f()
            if cmd == "v":
                y += cy
            cubics.append(line_to_cubic((cx, cy), (cx, y)))
            cy = y
        elif cmd in ("C", "c"):
            x1, y1, x2, y2, x, y = next_f(), next_f(), next_f(), next_f(), next_f(), next_f()
            if cmd == "c":
                x1 += cx; y1 += cy
                x2 += cx; y2 += cy
                x += cx; y += cy
            cubics.append(((cx, cy), (x1, y1), (x2, y2), (x, y)))
            cx, cy = x, y
        elif cmd in ("Q", "q"):
            qx, qy, x, y = next_f(), next_f(), next_f(), next_f()
            if cmd == "q":
                qx += cx; qy += cy
                x += cx; y += cy
            cubics.append(quad_to_cubic((cx, cy), (qx, qy), (x, y)))
            cx, cy = x, y
        elif cmd in ("Z", "z"):
            if math.hypot(cx - sx, cy - sy) > 1e-4:
                cubics.append(line_to_cubic((cx, cy), (sx, sy)))
            cx, cy = sx, sy
            cmd = ""
        else:
            raise ValueError(f"Unsupported SVG command: {cmd!r}")

    return cubics


def split_cubic_mid(seg: Cubic) -> Tuple[Cubic, Cubic]:
    """De Casteljau subdivision at t = 0.5."""
    p0, p1, p2, p3 = seg

    def mid(a: Point, b: Point) -> Point:
        return ((a[0] + b[0]) * 0.5, (a[1] + b[1]) * 0.5)

    m01 = mid(p0, p1)
    m12 = mid(p1, p2)
    m23 = mid(p2, p3)
    m012 = mid(m01, m12)
    m123 = mid(m12, m23)
    m0123 = mid(m012, m123)
    return (p0, m01, m012, m0123), (m0123, m123, m23, p3)


def cubic_approx_len(seg: Cubic) -> float:
    p0, p1, p2, p3 = seg
    return (
        math.hypot(p1[0] - p0[0], p1[1] - p0[1])
        + math.hypot(p2[0] - p1[0], p2[1] - p1[1])
        + math.hypot(p3[0] - p2[0], p3[1] - p2[1])
    )


def match_cubic_count(segs: List[Cubic], target_count: int) -> List[Cubic]:
    """Subdivide longest segments until len(segs) == target_count."""
    out = list(segs)
    if not out:
        raise ValueError("Empty SVG path")
    while len(out) < target_count:
        best_i = max(range(len(out)), key=lambda i: cubic_approx_len(out[i]))
        left, right = split_cubic_mid(out[best_i])
        out[best_i : best_i + 1] = [left, right]
    return out


def encode_vmot(
    keyframes: List[List[Cubic]],
    bbox_w: int = 100,
    bbox_h: int = 100,
    fill_color: int = 0xFFFFFFFF,
    accent_color: int = 0xFF38BDF8,
    even_odd: bool = False,
) -> bytes:
    """Encode 1..8 matched cubic-Bezier keyframes into `.vmot` binary format."""
    if not 1 <= len(keyframes) <= 8:
        raise ValueError("Expected 1 to 8 keyframes")
    target_n = max(len(kf) for kf in keyframes)
    # One MOVE, N CUBIC, CLOSE, END occupy 5 + 7*N words after expansion.
    if 5 + 7 * target_n > 128:
        raise ValueError("Path exceeds motion_vg slot (17 cubic segments maximum)")
    matched = [match_cubic_count(kf, target_n) for kf in keyframes]

    # Build opcode list: MOVE + N * CUBIC + CLOSE + END
    cmds = [VLC_OP_MOVE] + [VLC_OP_CUBIC] * target_n + [VLC_OP_CLOSE, VLC_OP_END]
    point_count = 1 + target_n * 3  # 1 start point + 3 points per cubic

    hdr = struct.pack(
        "<IBBHHHhhII",
        VMOT_MAGIC,
        VMOT_VERSION,
        len(matched),
        len(cmds),
        point_count,
        1 if even_odd else 0,
        bbox_w,
        bbox_h,
        fill_color,
        accent_color,
    )
    assert len(hdr) == 24

    cmd_bytes = bytes(cmds)
    pad_len = (4 - ((len(hdr) + len(cmd_bytes)) % 4)) % 4

    coord_chunks: List[bytes] = []
    for kf in matched:
        pts: List[Point] = [kf[0][0]]
        for seg in kf:
            pts.extend([seg[1], seg[2], seg[3]])
        assert len(pts) == point_count
        for x, y in pts:
            if not (-2048 <= x < 2048 and -2048 <= y < 2048):
                raise ValueError("Coordinate outside signed Q4 range")
            qx, qy = round(x * 16), round(y * 16)
            if max(qx, qy) > 32767:
                raise ValueError("Coordinate rounds outside signed Q4 range")
            coord_chunks.append(struct.pack("<hh", qx, qy))

    return hdr + cmd_bytes + (b"\x00" * pad_len) + b"".join(coord_chunks)


def extract_first_path_d(svg_path: Path) -> str:
    tree = ET.parse(svg_path)
    root = tree.getroot()
    for elem in root.iter():
        if elem.tag.endswith("path") and "d" in elem.attrib:
            return elem.attrib["d"]
    raise ValueError(f"No <path d='...'> found in {svg_path}")


def format_c_array(name: str, data: bytes) -> str:
    lines = [f"static const uint8_t {name}[{len(data)}] = {{"]
    for i in range(0, len(data), 12):
        chunk = data[i : i + 12]
        comma = "," if i + 12 < len(data) else ""
        lines.append("    " + ", ".join(f"0x{b:02X}u" for b in chunk) + comma)
    lines.append("};")
    return "\n".join(lines)


def main() -> int:
    ap = argparse.ArgumentParser(description="Compile SVG paths to VelaMotion .vmot binary")
    ap.add_argument("--from", dest="from_svg", type=Path, help="Keyframe 0 SVG file")
    ap.add_argument("--to", dest="to_svg", type=Path, help="Keyframe 1 SVG file (optional)")
    ap.add_argument("--from-d", type=str, help="Keyframe 0 raw SVG path d string")
    ap.add_argument("--to-d", type=str, help="Keyframe 1 raw SVG path d string")
    ap.add_argument("--via", dest="via", action="append", type=lambda s: ("file", s),
                    help="Intermediate SVG file, repeat in playback order before --to")
    ap.add_argument("--via-d", dest="via", action="append", type=lambda s: ("path", s),
                    help="Intermediate raw SVG path, repeat in playback order")
    ap.add_argument("--even-odd", action="store_true", help="Use even-odd fill")
    ap.add_argument("--bbox-w", type=int, default=100)
    ap.add_argument("--bbox-h", type=int, default=100)
    ap.add_argument("--fill", type=lambda x: int(x, 0), default=0xFFFFFFFF)
    ap.add_argument("--accent", type=lambda x: int(x, 0), default=0xFF38BDF8)
    ap.add_argument("--out", type=Path, help="Output .vmot binary path")
    ap.add_argument("--c-out", type=Path, help="Output C header snippet path")
    ap.add_argument("--c-name", type=str, default="s_vmot_asset")
    args = ap.parse_args()

    d0 = args.from_d or (extract_first_path_d(args.from_svg) if args.from_svg else None)
    if not d0:
        ap.error("Provide --from <svg> or --from-d <path>")
    d1 = args.to_d or (extract_first_path_d(args.to_svg) if args.to_svg else None)

    if args.via and not d1:
        ap.error("Intermediate frames require --to or --to-d")
    kfs = [parse_svg_path_to_cubics(d0)]
    for kind, value in args.via or []:
        kfs.append(parse_svg_path_to_cubics(
            extract_first_path_d(Path(value)) if kind == "file" else value
        ))
    if d1:
        kfs.append(parse_svg_path_to_cubics(d1))

    blob = encode_vmot(kfs, args.bbox_w, args.bbox_h, args.fill, args.accent, args.even_odd)
    if args.out:
        args.out.write_bytes(blob)
        print(f"Wrote {args.out} ({len(blob)} bytes, {len(kfs)} keyframes)")
    if args.c_out:
        args.c_out.write_text(format_c_array(args.c_name, blob) + "\n", encoding="utf-8")
        print(f"Wrote {args.c_out} ({args.c_name}[{len(blob)}])")
    if not args.out and not args.c_out:
        print(format_c_array(args.c_name, blob))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
