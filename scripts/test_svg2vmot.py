import json
import math
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from scripts.svg2vmot import (
    VMOT_MAGIC,
    VMOT_VERSION,
    VLC_OP_CUBIC,
    VLC_OP_END,
    VLC_OP_MOVE,
    TransformKeyframe,
    cubic_bezier_ease,
    ease_in,
    ease_in_out,
    ease_out,
    encode_vmot,
    evaluate_easing,
    evaluate_layer_timeline,
    interpolate_transform,
    parse_easing_spec,
    parse_svg_path_to_cubics,
    validate_cubic_bounds,
    validate_vmot,
)


class TestSvg2Vmot(unittest.TestCase):
    def test_morph_triangle_to_rounded_square(self):
        # Play triangle (3 edges) -> Stop square (4 edges)
        kf0 = parse_svg_path_to_cubics("M 26 16 L 84 50 L 26 84 Z")
        kf1 = parse_svg_path_to_cubics("M 22 22 L 78 22 L 78 78 L 22 78 Z")
        blob = encode_vmot([kf0, kf1], bbox_w=100, bbox_h=100)

        magic, ver, kf_cnt, cmd_cnt, pt_cnt, flags, bw, bh, fill, accent = struct.unpack_from(
            "<IBBHHHhhII", blob, 0
        )
        self.assertEqual(magic, VMOT_MAGIC)
        self.assertEqual(ver, VMOT_VERSION)
        self.assertEqual(kf_cnt, 2)
        self.assertEqual(cmd_cnt, 1 + 4 + 2)  # MOVE + 4 CUBIC + CLOSE + END
        self.assertEqual(pt_cnt, 1 + 4 * 3)
        self.assertEqual((bw, bh), (100, 100))

        # Check exact binary size: 24 + cmd_cnt aligned to 4 + 2 * pt_cnt * 4
        pts_off = (24 + cmd_cnt + 3) & ~3
        self.assertEqual(len(blob), pts_off + 2 * pt_cnt * 4)

    def test_cubic_and_quad_paths(self):
        kf0 = parse_svg_path_to_cubics(
            "M 50 12 C 71 12 88 29 88 50 C 88 71 71 88 50 88 C 29 88 12 71 12 50 C 12 29 29 12 50 12 Z"
        )
        kf1 = parse_svg_path_to_cubics(
            "M 50 12 Q 80 20 84 50 Q 80 80 50 88 Q 36 74 36 50 Q 36 26 50 12 Z"
        )
        blob = encode_vmot([kf0, kf1])
        self.assertGreater(len(blob), 24)
        self.assertLess(len(blob), 300)

    def test_easing_endpoints_and_presets(self):
        for name, fn in (("ease_in", ease_in), ("ease_out", ease_out), ("ease_in_out", ease_in_out)):
            self.assertEqual(fn(0.0), 0.0, name)
            self.assertEqual(fn(1.0), 1.0, name)
            self.assertEqual(fn(-0.2), 0.0, name)
            self.assertEqual(fn(1.5), 1.0, name)
        self.assertAlmostEqual(evaluate_easing(0.37, "linear"), 0.37, places=10)
        self.assertLess(ease_in(0.25), 0.25)
        self.assertGreater(ease_out(0.25), 0.25)

    def test_easing_monotonicity_and_ease_in_out_symmetry(self):
        steps = [i / 40.0 for i in range(41)]
        for fn in (ease_in, ease_out, ease_in_out):
            vals = [fn(t) for t in steps]
            for a, b in zip(vals, vals[1:]):
                self.assertLessEqual(a, b + 1e-12)
        for t in steps:
            self.assertAlmostEqual(ease_in_out(t) + ease_in_out(1.0 - t), 1.0, places=9)
        self.assertAlmostEqual(ease_in_out(0.5), 0.5, places=9)

    def test_custom_cubic_bezier_and_overshoot(self):
        # Standard custom curve via parser
        self.assertEqual(parse_easing_spec("cubic-bezier(0.2, 0.0, 0.0, 1.0)"), (0.2, 0.0, 0.0, 1.0))
        v = evaluate_easing(0.5, "cubic-bezier(0.2, 0.0, 0.0, 1.0)")
        self.assertGreater(v, 0.5)
        self.assertLess(v, 1.0)
        # Spring-like overshoot y2 > 1.0 is valid in CSS cubic-bezier
        vals = [cubic_bezier_ease(i / 20.0, 0.34, 1.56, 0.64, 1.0) for i in range(21)]
        self.assertEqual(vals[0], 0.0)
        self.assertEqual(vals[-1], 1.0)
        self.assertGreater(max(vals), 1.0)

    def test_invalid_easing_rejected(self):
        for bad in (
            (-0.1, 0.0, 1.0, 1.0),
            (0.0, 0.0, 1.01, 1.0),
            (float("nan"), 0.0, 1.0, 1.0),
            (0.2, float("inf"), 0.8, 1.0),
        ):
            with self.assertRaises(ValueError):
                cubic_bezier_ease(0.5, *bad)
        for bad_spec in ("", "bounce", "cubic-bezier(1.2, 0, 0.5, 1)", "cubic-bezier(0, 0, 1)"):
            with self.assertRaises(ValueError):
                parse_easing_spec(bad_spec)
        with self.assertRaises(ValueError):
            ease_in(float("nan"))

    def test_multi_keyframe_transform_interpolation(self):
        kfs = [
            TransformKeyframe(t=1.0, tx=100.0, ty=50.0, scale=2.0, rotate=180.0, opacity=0.0, easing="linear"),
            TransformKeyframe(t=0.0, tx=0.0, ty=0.0, scale=1.0, rotate=0.0, opacity=1.0, easing="ease_in_out"),
            TransformKeyframe(t=2.0, tx=200.0, ty=-50.0, scale=0.5, rotate=360.0, opacity=0.5, easing="linear"),
        ]
        # Clamping before start and after end
        self.assertEqual(interpolate_transform(kfs, -1.0)["tx"], 0.0)
        self.assertEqual(interpolate_transform(kfs, 5.0)["tx"], 200.0)
        # Midpoint of symmetric ease_in_out segment is exact 0.5
        mid = interpolate_transform(kfs, 0.5)
        self.assertAlmostEqual(mid["tx"], 50.0, places=6)
        self.assertAlmostEqual(mid["ty"], 25.0, places=6)
        self.assertAlmostEqual(mid["scale"], 1.5, places=6)
        self.assertAlmostEqual(mid["rotate"], 90.0, places=6)
        self.assertAlmostEqual(mid["opacity"], 0.5, places=6)
        # Multi-layer timeline
        state = evaluate_layer_timeline(
            {
                "bg": kfs,
                "fg": [
                    TransformKeyframe(t=0.0, tx=-10.0, opacity=0.2),
                    TransformKeyframe(t=2.0, tx=10.0, opacity=1.0),
                ],
            },
            1.0,
        )
        self.assertAlmostEqual(state["bg"]["tx"], 100.0)
        self.assertAlmostEqual(state["fg"]["tx"], 0.0)
        self.assertAlmostEqual(state["fg"]["opacity"], 0.6)

    def test_invalid_transform_timeline_rejected(self):
        with self.assertRaises(ValueError):
            interpolate_transform([], 0.0)
        with self.assertRaises(ValueError):
            interpolate_transform([TransformKeyframe(t=0.5), TransformKeyframe(t=0.5)], 0.5)
        with self.assertRaises(ValueError):
            TransformKeyframe(t=0.0, opacity=1.5)
        with self.assertRaises(ValueError):
            TransformKeyframe(t=0.0, easing="not-a-curve")

    def test_svg_bounds_and_command_validation(self):
        with self.assertRaises(ValueError):
            parse_svg_path_to_cubics("M 0 0 A 10 10 0 0 1 20 20")
        with self.assertRaises(ValueError):
            parse_svg_path_to_cubics("M 0 0 L 10 10 M 20 20 L 30 30")
        with self.assertRaises(ValueError):
            parse_svg_path_to_cubics("L 10 10")
        oob = parse_svg_path_to_cubics("M 0 0 L 3000 0 L 0 10 Z")
        with self.assertRaises(ValueError):
            validate_cubic_bounds(oob)
        with self.assertRaises(ValueError):
            encode_vmot([oob])
        valid = parse_svg_path_to_cubics("M 10 20 L 90 80 Z")
        with self.assertRaises(ValueError):
            encode_vmot([valid], bbox_w=0, bbox_h=100)

    def test_validate_vmot_roundtrip_and_corruption(self):
        kf0 = parse_svg_path_to_cubics("M 26 16 L 84 50 L 26 84 Z")
        kf1 = parse_svg_path_to_cubics("M 22 22 L 78 22 L 78 78 L 22 78 Z")
        blob = encode_vmot([kf0, kf1], bbox_w=100, bbox_h=100, even_odd=True)

        info = validate_vmot(blob)
        self.assertTrue(info["valid"])
        self.assertEqual(info["keyframe_count"], 2)
        self.assertEqual(info["cubic_count"], 4)
        self.assertTrue(info["even_odd"])
        self.assertEqual(info["byte_length"], len(blob))
        self.assertEqual(info["coord_bounds"]["min_x"], 22.0)
        self.assertEqual(info["coord_bounds"]["max_x"], 84.0)

        # Truncated header
        with self.assertRaises(ValueError):
            validate_vmot(blob[:10])
        # Bad magic
        bad = bytearray(blob)
        bad[0] ^= 0xFF
        with self.assertRaises(ValueError):
            validate_vmot(bytes(bad))
        # Bad version
        bad = bytearray(blob)
        bad[4] = 99
        with self.assertRaises(ValueError):
            validate_vmot(bytes(bad))
        # Bad keyframe count
        bad = bytearray(blob)
        bad[5] = 0
        with self.assertRaises(ValueError):
            validate_vmot(bytes(bad))
        # Unsupported flags
        bad = bytearray(blob)
        struct.pack_into("<H", bad, 10, 0x0002)
        with self.assertRaises(ValueError):
            validate_vmot(bytes(bad))
        # Non-zero padding byte (cmd_count=7, header=24 -> pad at offset 31)
        bad = bytearray(blob)
        bad[31] = 0xAA
        with self.assertRaises(ValueError):
            validate_vmot(bytes(bad))
        # Trailing garbage
        with self.assertRaises(ValueError):
            validate_vmot(blob + b"\x00\x00\x00\x00")
        # Truncated coordinate payload
        with self.assertRaises(ValueError):
            validate_vmot(blob[:-4])
        # Bad opcode mid-stream
        bad = bytearray(blob)
        bad[24] = 0xFF
        with self.assertRaises(ValueError):
            validate_vmot(bytes(bad))
        # Missing END opcode
        bad = bytearray(blob)
        bad[24 + 6] = VLC_OP_CUBIC
        with self.assertRaises(ValueError):
            validate_vmot(bytes(bad))

    def test_cli_inspect_roundtrip_and_failure(self):
        kf = parse_svg_path_to_cubics("M 10 10 L 90 10 L 50 90 Z")
        blob = encode_vmot([kf])
        with tempfile.TemporaryDirectory() as tmp:
            good_path = Path(tmp) / "good.vmot"
            bad_path = Path(tmp) / "bad.vmot"
            good_path.write_bytes(blob)
            bad_path.write_bytes(b"NOT_VMOT")

            res_ok = subprocess.run(
                [sys.executable, "-m", "scripts.svg2vmot", "--inspect", str(good_path)],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(res_ok.returncode, 0, res_ok.stderr)
            parsed = json.loads(res_ok.stdout)
            self.assertTrue(parsed["valid"])
            self.assertEqual(parsed["keyframe_count"], 1)

            res_bad = subprocess.run(
                [sys.executable, "-m", "scripts.svg2vmot", "--inspect", str(bad_path)],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertNotEqual(res_bad.returncode, 0)
            self.assertIn("INVALID", res_bad.stderr)


if __name__ == "__main__":
    unittest.main()
