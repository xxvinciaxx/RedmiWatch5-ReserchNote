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
import json
import math
import re
import struct
import sys
import xml.etree.ElementTree as ET
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Tuple

VMOT_MAGIC = 0x544F4D56  # "VMOT"
VMOT_VERSION = 1
VMOT_HEADER_SIZE = 24
VMOT_SLOT_WORDS = 128
VMOT_MAX_KEYFRAMES = 8
VMOT_MAX_CUBICS = 17
VMOT_Q4_MIN = -2048.0
VMOT_Q4_MAX_EXCLUSIVE = 2048.0

VLC_OP_END = 0x00
VLC_OP_CLOSE = 0x01
VLC_OP_MOVE = 0x02
VLC_OP_MOVE_REL = 0x03
VLC_OP_LINE = 0x04
VLC_OP_LINE_REL = 0x05
VLC_OP_QUAD = 0x06
VLC_OP_QUAD_REL = 0x07
VLC_OP_CUBIC = 0x08
VLC_OP_CUBIC_REL = 0x09

Point = Tuple[float, float]
Cubic = Tuple[Point, Point, Point, Point]  # (p0, c1, c2, p3)

TOKEN_RE = re.compile(r"[MmLlHhVvCcQqZz]|[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?")
CUBIC_BEZIER_RE = re.compile(
    r"^cubic-bezier\(\s*([-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?)\s*,"
    r"\s*([-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?)\s*,"
    r"\s*([-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?)\s*,"
    r"\s*([-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?)\s*\)$",
    re.IGNORECASE,
)

EASING_PRESETS: Dict[str, Tuple[float, float, float, float]] = {
    "linear": (0.0, 0.0, 1.0, 1.0),
    "ease": (0.25, 0.1, 0.25, 1.0),
    "ease_in": (0.42, 0.0, 1.0, 1.0),
    "ease_out": (0.0, 0.0, 0.58, 1.0),
    "ease_in_out": (0.42, 0.0, 0.58, 1.0),
}


def op_point_count(op: int) -> int:
    """Return number of (x, y) coordinate pairs consumed by a VLC_OP_* opcode."""
    if op in (VLC_OP_MOVE, VLC_OP_MOVE_REL, VLC_OP_LINE, VLC_OP_LINE_REL):
        return 1
    if op in (VLC_OP_QUAD, VLC_OP_QUAD_REL):
        return 2
    if op in (VLC_OP_CUBIC, VLC_OP_CUBIC_REL):
        return 3
    return 0


def _validate_bezier_controls(x1: float, y1: float, x2: float, y2: float) -> None:
    for name, val in (("x1", x1), ("y1", y1), ("x2", x2), ("y2", y2)):
        if not math.isfinite(val):
            raise ValueError(f"Non-finite cubic-bezier control point {name}: {val}")
    if not (0.0 <= x1 <= 1.0 and 0.0 <= x2 <= 1.0):
        raise ValueError(
            f"cubic-bezier x control points must be within [0, 1], got x1={x1}, x2={x2}"
        )


def parse_easing_spec(spec: str) -> Tuple[float, float, float, float]:
    """Parse a preset name or CSS `cubic-bezier(x1, y1, x2, y2)` string."""
    if not isinstance(spec, str) or not spec.strip():
        raise ValueError("Easing specification must be a non-empty string")
    raw = spec.strip()
    key = raw.lower().replace("-", "_")
    if key in EASING_PRESETS:
        return EASING_PRESETS[key]
    m = CUBIC_BEZIER_RE.match(raw)
    if not m:
        raise ValueError(f"Unsupported easing specification: {spec!r}")
    x1, y1, x2, y2 = (float(g) for g in m.groups())
    _validate_bezier_controls(x1, y1, x2, y2)
    return (x1, y1, x2, y2)


def _bezier_sample(u: float, p1: float, p2: float) -> float:
    inv = 1.0 - u
    return (3.0 * inv * inv * u * p1) + (3.0 * inv * u * u * p2) + (u * u * u)


def _bezier_deriv(u: float, p1: float, p2: float) -> float:
    inv = 1.0 - u
    return (3.0 * inv * inv * p1) + (6.0 * inv * u * (p2 - p1)) + (3.0 * u * u * (1.0 - p2))


def cubic_bezier_ease(
    t: float, x1: float, y1: float, x2: float, y2: float, eps: float = 1e-10
) -> float:
    """Evaluate a CSS-style cubic-bezier(x1, y1, x2, y2) easing curve at progress t in [0, 1]."""
    _validate_bezier_controls(x1, y1, x2, y2)
    if not math.isfinite(t):
        raise ValueError(f"Non-finite easing progress t: {t}")
    if t <= 0.0:
        return 0.0
    if t >= 1.0:
        return 1.0
    if x1 == y1 and x2 == y2:
        return t

    # Solve Bx(u) = t with Newton-Raphson safeguarded by bisection on [lo, hi].
    lo, hi = 0.0, 1.0
    u = t
    for _ in range(16):
        x = _bezier_sample(u, x1, x2) - t
        if abs(x) <= eps:
            return _bezier_sample(u, y1, y2)
        if x < 0.0:
            lo = u
        else:
            hi = u
        dx = _bezier_deriv(u, x1, x2)
        if abs(dx) > 1e-8:
            cand = u - x / dx
            if lo < cand < hi:
                u = cand
                continue
        u = 0.5 * (lo + hi)

    for _ in range(60):
        u = 0.5 * (lo + hi)
        x = _bezier_sample(u, x1, x2) - t
        if abs(x) <= eps or (hi - lo) <= 1e-12:
            break
        if x < 0.0:
            lo = u
        else:
            hi = u
    return _bezier_sample(u, y1, y2)


def ease_in(t: float) -> float:
    """Evaluate standard CSS ease-in curve: cubic-bezier(0.42, 0.0, 1.0, 1.0)."""
    return cubic_bezier_ease(t, *EASING_PRESETS["ease_in"])


def ease_out(t: float) -> float:
    """Evaluate standard CSS ease-out curve: cubic-bezier(0.0, 0.0, 0.58, 1.0)."""
    return cubic_bezier_ease(t, *EASING_PRESETS["ease_out"])


def ease_in_out(t: float) -> float:
    """Evaluate standard CSS ease-in-out curve: cubic-bezier(0.42, 0.0, 0.58, 1.0)."""
    return cubic_bezier_ease(t, *EASING_PRESETS["ease_in_out"])


def evaluate_easing(t: float, easing: str = "linear") -> float:
    """Evaluate a named easing preset or `cubic-bezier(x1,y1,x2,y2)` string."""
    x1, y1, x2, y2 = parse_easing_spec(easing)
    return cubic_bezier_ease(t, x1, y1, x2, y2)


@dataclass(frozen=True)
class TransformKeyframe:
    """Single keyframe in a layer transform timeline."""

    t: float
    tx: float = 0.0
    ty: float = 0.0
    scale: float = 1.0
    rotate: float = 0.0
    opacity: float = 1.0
    easing: str = "linear"

    def __post_init__(self) -> None:
        for field_name, val in (
            ("t", self.t),
            ("tx", self.tx),
            ("ty", self.ty),
            ("scale", self.scale),
            ("rotate", self.rotate),
            ("opacity", self.opacity),
        ):
            if not math.isfinite(val):
                raise ValueError(f"Non-finite keyframe field {field_name}: {val}")
        if not (0.0 <= self.opacity <= 1.0):
            raise ValueError(f"Keyframe opacity must be within [0, 1], got {self.opacity}")
        parse_easing_spec(self.easing)


def _lerp(a: float, b: float, u: float) -> float:
    return a + (b - a) * u


def interpolate_transform(keyframes: List[TransformKeyframe], t: float) -> Dict[str, float]:
    """Interpolate a layer's transform properties across keyframes at time `t`."""
    if not keyframes:
        raise ValueError("Transform timeline requires at least one keyframe")
    if not math.isfinite(t):
        raise ValueError(f"Non-finite timeline time t: {t}")

    ordered = sorted(keyframes, key=lambda kf: kf.t)
    for i in range(1, len(ordered)):
        if ordered[i].t == ordered[i - 1].t:
            raise ValueError(f"Duplicate keyframe timestamp: {ordered[i].t}")

    if t <= ordered[0].t:
        kf = ordered[0]
        return {
            "tx": kf.tx,
            "ty": kf.ty,
            "scale": kf.scale,
            "rotate": kf.rotate,
            "opacity": kf.opacity,
        }
    if t >= ordered[-1].t:
        kf = ordered[-1]
        return {
            "tx": kf.tx,
            "ty": kf.ty,
            "scale": kf.scale,
            "rotate": kf.rotate,
            "opacity": kf.opacity,
        }

    for i in range(len(ordered) - 1):
        k0, k1 = ordered[i], ordered[i + 1]
        if k0.t <= t <= k1.t:
            raw_u = (t - k0.t) / (k1.t - k0.t)
            u = evaluate_easing(raw_u, k0.easing)
            opacity = min(1.0, max(0.0, _lerp(k0.opacity, k1.opacity, u)))
            return {
                "tx": _lerp(k0.tx, k1.tx, u),
                "ty": _lerp(k0.ty, k1.ty, u),
                "scale": _lerp(k0.scale, k1.scale, u),
                "rotate": _lerp(k0.rotate, k1.rotate, u),
                "opacity": opacity,
            }

    raise AssertionError("Unreachable timeline state")


def evaluate_layer_timeline(
    layers: Dict[str, List[TransformKeyframe]], t: float
) -> Dict[str, Dict[str, float]]:
    """Evaluate transform properties for all named layers at time `t`."""
    return {name: interpolate_transform(kfs, t) for name, kfs in layers.items()}


def validate_cubic_bounds(
    cubics: List[Cubic], min_coord: float = VMOT_Q4_MIN, max_coord: float = VMOT_Q4_MAX_EXCLUSIVE
) -> Tuple[float, float, float, float]:
    """Validate that all cubic control/end points are finite and within [min_coord, max_coord)."""
    if not cubics:
        raise ValueError("Empty SVG path")
    min_x = math.inf
    max_x = -math.inf
    min_y = math.inf
    max_y = -math.inf
    for seg in cubics:
        for x, y in seg:
            if not (math.isfinite(x) and math.isfinite(y)):
                raise ValueError("Non-finite SVG coordinate")
            if not (min_coord <= x < max_coord and min_coord <= y < max_coord):
                raise ValueError(
                    f"Coordinate ({x}, {y}) outside allowed bounds [{min_coord}, {max_coord})"
                )
            min_x = min(min_x, x)
            max_x = max(max_x, x)
            min_y = min(min_y, y)
            max_y = max(max_y, y)
    return (min_x, min_y, max_x, max_y)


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
    if not 1 <= len(keyframes) <= VMOT_MAX_KEYFRAMES:
        raise ValueError("Expected 1 to 8 keyframes")
    if bbox_w <= 0 or bbox_h <= 0:
        raise ValueError(f"Bounding box dimensions must be positive, got ({bbox_w}, {bbox_h})")
    if not (0 <= fill_color <= 0xFFFFFFFF and 0 <= accent_color <= 0xFFFFFFFF):
        raise ValueError("Colors must be unsigned 32-bit integers")
    for kf in keyframes:
        validate_cubic_bounds(kf)

    target_n = max(len(kf) for kf in keyframes)
    # One MOVE, N CUBIC, CLOSE, END occupy 5 + 7*N words after expansion.
    if 5 + 7 * target_n > VMOT_SLOT_WORDS:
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
    assert len(hdr) == VMOT_HEADER_SIZE

    cmd_bytes = bytes(cmds)
    pad_len = (4 - ((len(hdr) + len(cmd_bytes)) % 4)) % 4

    coord_chunks: List[bytes] = []
    for kf in matched:
        pts: List[Point] = [kf[0][0]]
        for seg in kf:
            pts.extend([seg[1], seg[2], seg[3]])
        assert len(pts) == point_count
        for x, y in pts:
            if not (VMOT_Q4_MIN <= x < VMOT_Q4_MAX_EXCLUSIVE and VMOT_Q4_MIN <= y < VMOT_Q4_MAX_EXCLUSIVE):
                raise ValueError("Coordinate outside signed Q4 range")
            qx, qy = round(x * 16), round(y * 16)
            if not (-32768 <= qx <= 32767 and -32768 <= qy <= 32767):
                raise ValueError("Coordinate rounds outside signed Q4 range")
            coord_chunks.append(struct.pack("<hh", qx, qy))

    return hdr + cmd_bytes + (b"\x00" * pad_len) + b"".join(coord_chunks)


def validate_vmot(data: bytes) -> Dict[str, object]:
    """Validate `.vmot` binary header, command stream, alignment, and Q4 payload bounds."""
    if not isinstance(data, (bytes, bytearray, memoryview)):
        raise ValueError("vmot payload must be bytes-like")
    buf = bytes(data)
    if len(buf) < VMOT_HEADER_SIZE:
        raise ValueError(f"Truncated .vmot header: {len(buf)} < {VMOT_HEADER_SIZE} bytes")

    (
        magic,
        version,
        kf_count,
        cmd_count,
        point_count,
        flags,
        bbox_w,
        bbox_h,
        fill_color,
        accent_color,
    ) = struct.unpack_from("<IBBHHHhhII", buf, 0)

    if magic != VMOT_MAGIC:
        raise ValueError(f"Invalid .vmot magic: 0x{magic:08X} (expected 0x{VMOT_MAGIC:08X})")
    if version != VMOT_VERSION:
        raise ValueError(f"Unsupported .vmot version: {version} (expected {VMOT_VERSION})")
    if not (1 <= kf_count <= VMOT_MAX_KEYFRAMES):
        raise ValueError(f"Invalid keyframe_count: {kf_count} (expected 1..{VMOT_MAX_KEYFRAMES})")
    if cmd_count < 3:
        raise ValueError(f"Invalid cmd_count: {cmd_count} (minimum 3)")
    if flags & ~1:
        raise ValueError(f"Unsupported .vmot flags: 0x{flags:04X}")
    if bbox_w <= 0 or bbox_h <= 0:
        raise ValueError(f"Invalid bounding box: ({bbox_w}, {bbox_h})")
    if cmd_count + 2 * point_count > VMOT_SLOT_WORDS:
        raise ValueError(
            f"Expanded path exceeds VG-Lite slot ({cmd_count + 2 * point_count} > {VMOT_SLOT_WORDS} words)"
        )

    pts_off = (VMOT_HEADER_SIZE + cmd_count + 3) & ~3
    if len(buf) < pts_off:
        raise ValueError(f"Truncated .vmot command stream: {len(buf)} < {pts_off} bytes")

    cmds = buf[VMOT_HEADER_SIZE : VMOT_HEADER_SIZE + cmd_count]
    if cmds[0] not in (VLC_OP_MOVE, VLC_OP_MOVE_REL):
        raise ValueError(f"First opcode must be MOVE/MOVE_REL, got 0x{cmds[0]:02X}")
    if cmds[-1] != VLC_OP_END:
        raise ValueError(f"Last opcode must be END (0x00), got 0x{cmds[-1]:02X}")

    counted_points = 0
    cubic_count = 0
    for idx, op in enumerate(cmds[:-1]):
        pts = op_point_count(op)
        if pts == 0 and op != VLC_OP_CLOSE:
            raise ValueError(f"Invalid opcode 0x{op:02X} at command index {idx}")
        counted_points += pts
        if op in (VLC_OP_CUBIC, VLC_OP_CUBIC_REL):
            cubic_count += 1

    if counted_points != point_count:
        raise ValueError(
            f"Point count mismatch: header declares {point_count}, commands consume {counted_points}"
        )

    pad = buf[VMOT_HEADER_SIZE + cmd_count : pts_off]
    if any(b != 0 for b in pad):
        raise ValueError("Non-zero padding bytes between command stream and coordinate table")

    frame_bytes = point_count * 4
    expected_len = pts_off + frame_bytes * kf_count
    if len(buf) != expected_len:
        raise ValueError(f"Invalid .vmot length: {len(buf)} != expected {expected_len} bytes")

    min_x = math.inf
    max_x = -math.inf
    min_y = math.inf
    max_y = -math.inf
    off = pts_off
    for _ in range(kf_count):
        for _ in range(point_count):
            qx, qy = struct.unpack_from("<hh", buf, off)
            off += 4
            x = qx / 16.0
            y = qy / 16.0
            min_x = min(min_x, x)
            max_x = max(max_x, x)
            min_y = min(min_y, y)
            max_y = max(max_y, y)

    return {
        "valid": True,
        "magic": f"0x{magic:08X}",
        "version": version,
        "keyframe_count": kf_count,
        "cmd_count": cmd_count,
        "point_count": point_count,
        "cubic_count": cubic_count,
        "flags": flags,
        "even_odd": bool(flags & 1),
        "bbox_w": bbox_w,
        "bbox_h": bbox_h,
        "fill_color": f"0x{fill_color:08X}",
        "accent_color": f"0x{accent_color:08X}",
        "pts_offset": pts_off,
        "byte_length": len(buf),
        "expanded_words": cmd_count + 2 * point_count,
        "coord_bounds": {
            "min_x": min_x,
            "min_y": min_y,
            "max_x": max_x,
            "max_y": max_y,
        },
    }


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
    ap.add_argument("--inspect", type=Path, help="Validate and inspect an existing .vmot binary")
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

    if args.inspect:
        try:
            info = validate_vmot(args.inspect.read_bytes())
        except (OSError, ValueError) as exc:
            print(f"INVALID {args.inspect}: {exc}", file=sys.stderr)
            return 1
        print(json.dumps(info, indent=2))
        return 0

    d0 = args.from_d or (extract_first_path_d(args.from_svg) if args.from_svg else None)
    if not d0:
        ap.error("Provide --from <svg>, --from-d <path>, or --inspect <.vmot>")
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
    validate_vmot(blob)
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
