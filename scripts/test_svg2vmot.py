import struct
import unittest

from scripts.svg2vmot import (
    VMOT_MAGIC,
    VMOT_VERSION,
    encode_vmot,
    parse_svg_path_to_cubics,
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


if __name__ == "__main__":
    unittest.main()
