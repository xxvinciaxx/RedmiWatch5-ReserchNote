"""Unit tests for HyperOS 4 (q65) media.res icon glyph-size matching."""
import sys
import unittest
from pathlib import Path
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import port_q65_assets as pq


class TestPortQ65MediaIcons(unittest.TestCase):
    def test_media_controls_registered_for_glyph_matching(self):
        expected = {
            ("media.res", "media_resume.bin"),
            ("media.res", "media_pause.bin"),
            ("media.res", "media_select_last.bin"),
            ("media.res", "media_select_next.bin"),
            ("media.res", "minus.bin"),
            ("media.res", "plus.bin"),
        }
        self.assertTrue(expected.issubset(pq.DIFF_DIM_GLYPH_MATCH))

    def test_glyph_match_prevents_oversized_media_icons(self):
        # Stock o65m: 96x96 canvas with 40x46 centered visible glyph (48% fill)
        o_img = Image.new("RGBA", (96, 96), (0, 0, 0, 0))
        for x in range(28, 68):
            for y in range(25, 71):
                o_img.putpixel((x, y), (255, 255, 255, 255))

        # q65: 74x74 canvas with 46x52 centered visible glyph (70% fill)
        q_img = Image.new("RGBA", (74, 74), (0, 0, 0, 0))
        for x in range(14, 60):
            for y in range(11, 63):
                q_img.putpixel((x, y), (240, 244, 255, 255))

        o_pay = pq.encode_lvgl_v9_i8(o_img, compress=True)
        q_pay = pq.encode_lvgl_v9_i8(q_img, compress=True)

        # Generic canvas-to-canvas upscale would inflate visible glyph to ~60x67
        generic_out = pq.decode_lvgl_v9_i8_to_pil(pq.transcode_q65_to_o65m_entry(q_pay, o_pay))
        gb = generic_out.getbbox()
        self.assertGreater(gb[3] - gb[1], 60)

        # Glyph-matched port must keep visible glyph within stock o65m bounds (<= 40x46)
        matched_pay = pq.transcode_q65_match_o65m_glyph_box(q_pay, o_pay)
        self.assertIsNotNone(matched_pay)
        matched_img = pq.decode_lvgl_v9_i8_to_pil(matched_pay)
        self.assertEqual(matched_img.size, (96, 96))
        mb = matched_img.getbbox()
        self.assertIsNotNone(mb)
        mw = mb[2] - mb[0]
        mh = mb[3] - mb[1]
        self.assertLessEqual(mw, 41)
        self.assertLessEqual(mh, 47)
        self.assertGreaterEqual(mh, 44)
        # Centered on stock glyph center (48, 48)
        cx = (mb[0] + mb[2]) / 2.0
        cy = (mb[1] + mb[3]) / 2.0
        self.assertAlmostEqual(cx, 48.0, delta=1.5)
        self.assertAlmostEqual(cy, 48.0, delta=1.5)


if __name__ == "__main__":
    unittest.main()
