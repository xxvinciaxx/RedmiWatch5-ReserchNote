"""Unit tests for scripts/liquid_glass_control_center.py."""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

from PIL import Image, ImageDraw

SCRIPTS_DIR = Path(__file__).resolve().parent
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

from egmi_res_tool import LV_IMAGE_FLAGS_COMPRESSED, bkdr1313, encode_lvgl_v9_i8  # noqa: E402
from liquid_glass_control_center import (  # noqa: E402
    extract_glyph_mask,
    infer_tile_mode,
    render_liquid_glass_tile,
    restyle_control_center_liquid_glass,
)
from port_q65_assets import decode_lvgl_v9_i8_body, decode_lvgl_v9_i8_to_pil  # noqa: E402


def _make_circle_tile(bg_rgba, glyph_rgba) -> Image.Image:
    img = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.ellipse((1, 1, 126, 126), fill=bg_rgba)
    d.rectangle((52, 44, 76, 84), fill=glyph_rgba)
    return img


class LiquidGlassControlCenterTests(unittest.TestCase):
    def test_extract_glyph_all_four_source_formats(self) -> None:
        cases = [
            ("o65m_close", (34, 34, 34, 255), (255, 255, 255, 255)),
            ("o65m_open", (39, 122, 247, 255), (255, 255, 255, 255)),
            ("q65_frosted_close", (180, 180, 180, 72), (255, 255, 255, 255)),
            ("q65_ice_white_open", (246, 248, 252, 255), (32, 118, 246, 255)),
            ("o65m_forbid", (34, 34, 34, 255), (105, 105, 105, 255)),
        ]
        for label, bg, glyph in cases:
            with self.subTest(label=label):
                img = _make_circle_tile(bg, glyph)
                mask = extract_glyph_mask(img)
                self.assertGreater(mask[64][64], 0.95)
                self.assertLess(mask[14][64], 0.05)
                self.assertEqual(mask[0][0], 0.0)

    def test_render_optical_properties_close_open_forbid(self) -> None:
        img = _make_circle_tile((34, 34, 34, 255), (255, 255, 255, 255))
        mask = extract_glyph_mask(img)

        close_tile = render_liquid_glass_tile(mask, mode="close")
        self.assertEqual(close_tile.getpixel((0, 0))[3], 0)
        # Translucent interior lets blurred watchface show through
        self.assertTrue(35 <= close_tile.getpixel((64, 20))[3] <= 75)
        # Bright Fresnel rim near top-left edge
        self.assertGreater(close_tile.getpixel((20, 20))[3], 130)
        # Crisp opaque white center glyph
        self.assertEqual(close_tile.getpixel((64, 64)), (255, 255, 255, 255))

        open_tile = render_liquid_glass_tile(mask, mode="open")
        self.assertEqual(open_tile.getpixel((0, 0))[3], 0)
        open_bg = open_tile.getpixel((64, 20))
        self.assertTrue(145 <= open_bg[3] <= 195)
        self.assertGreater(open_bg[2], open_bg[0] + 150)  # vibrant blue
        self.assertEqual(open_tile.getpixel((64, 64)), (255, 255, 255, 255))

        forbid_tile = render_liquid_glass_tile(mask, mode="forbid")
        self.assertTrue(20 <= forbid_tile.getpixel((64, 20))[3] <= 50)
        self.assertTrue(100 <= forbid_tile.getpixel((64, 64))[3] <= 155)

    def test_restyle_preserves_flags_and_skips_non_tiles(self) -> None:
        h_close = bkdr1313("flashlight_all.bin")
        h_open = bkdr1313("disturb_open.bin")
        h_small = bkdr1313("phone_conn.bin")

        entries = {
            h_close: encode_lvgl_v9_i8(_make_circle_tile((34, 34, 34, 255), (255, 255, 255, 255)), compress=True),
            h_open: encode_lvgl_v9_i8(_make_circle_tile((246, 248, 252, 255), (39, 122, 247, 255)), compress=False),
            h_small: encode_lvgl_v9_i8(Image.new("RGBA", (48, 48), (255, 255, 255, 255)), compress=True),
        }
        staged = restyle_control_center_liquid_glass(entries)
        self.assertIn(h_close, staged)
        self.assertIn(h_open, staged)
        self.assertNotIn(h_small, staged)

        dec_close = decode_lvgl_v9_i8_body(staged[h_close])
        dec_open = decode_lvgl_v9_i8_body(staged[h_open])
        self.assertEqual(dec_close[:2], (128, 128))
        self.assertEqual(dec_close[3], LV_IMAGE_FLAGS_COMPRESSED)
        self.assertEqual(dec_open[:2], (128, 128))
        self.assertEqual(dec_open[3], 0)

        pil_close = decode_lvgl_v9_i8_to_pil(staged[h_close])
        pil_open = decode_lvgl_v9_i8_to_pil(staged[h_open])
        self.assertTrue(35 <= pil_close.getpixel((64, 20))[3] <= 80)
        self.assertTrue(145 <= pil_open.getpixel((64, 20))[3] <= 200)
        self.assertEqual(infer_tile_mode(h_open, pil_open), "open")


if __name__ == "__main__":
    unittest.main()
