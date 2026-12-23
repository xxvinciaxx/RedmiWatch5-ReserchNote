"""Unit tests for HyperOS 4 (q65) weather background sky+cloud compositing."""
import sys
import unittest
from pathlib import Path
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import port_q65_assets as pq


class TestPortQ65WeatherBg(unittest.TestCase):
    def test_no_raw_bg_clouds_in_renamed_assets(self):
        for res_name, entry_name, q65_path in pq.Q65_RENAMED_APP_ASSETS:
            self.assertNotIn(
                "bg_clouds/",
                q65_path,
                f"{res_name}:{entry_name} must use Q65_WEATHER_BG_COMPOSITES, not raw transparent {q65_path}",
            )

    def test_weather_composite_table_covers_all_25_backgrounds(self):
        self.assertEqual(len(pq.Q65_WEATHER_BG_COMPOSITES), 25)
        names = [e[0] for e in pq.Q65_WEATHER_BG_COMPOSITES]
        self.assertEqual(len(set(names)), 25)
        for entry_name, sky_path, cloud_path in pq.Q65_WEATHER_BG_COMPOSITES:
            self.assertTrue(entry_name.startswith("b_"))
            self.assertTrue(sky_path.startswith("app/weather/main/b_"))
            self.assertTrue(cloud_path.startswith("app/weather/main/bg_clouds/"))

    def test_composite_fills_transparent_corners_and_overlays_clouds(self):
        # Synthetic 16x16 sky with transparent corners (like q65 rounded corners)
        sky = Image.new("RGBA", (16, 16), (60, 120, 210, 255))
        for cx, cy in [(0, 0), (15, 0), (0, 15), (15, 15)]:
            sky.putpixel((cx, cy), (71, 112, 76, 0))

        # Synthetic 16x16 transparent cloud overlay with semi-transparent white cloud in center
        cloud = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
        for x in range(6, 10):
            for y in range(6, 10):
                cloud.putpixel((x, y), (255, 255, 255, 128))

        # Synthetic o65m target entry (16x16 RLE-compressed I8)
        o_target = Image.new("RGBA", (16, 16), (70, 140, 220, 255))
        q_sky_pay = pq.encode_lvgl_v9_i8(sky, compress=True)
        q_cloud_pay = pq.encode_lvgl_v9_i8(cloud, compress=True)
        o_pay = pq.encode_lvgl_v9_i8(o_target, compress=True)

        out_pay = pq.composite_weather_bg_to_o65m_entry(q_sky_pay, q_cloud_pay, o_pay)
        self.assertIsNotNone(out_pay)

        out_img = pq.decode_lvgl_v9_i8_to_pil(out_pay)
        self.assertIsNotNone(out_img)
        self.assertEqual(out_img.size, (16, 16))

        # Every single pixel must be 100% opaque (alpha=255)
        for y in range(16):
            for x in range(16):
                r, g, b, a = out_img.getpixel((x, y))
                self.assertEqual(a, 255, f"Pixel ({x},{y}) not opaque: {(r,g,b,a)}")

        # Corner must be filled with sky blue, NOT black or transparent
        cr, cg, cb, ca = out_img.getpixel((0, 0))
        self.assertGreater(cb, 180)
        self.assertLess(cr, 90)

        # Center must be brightened by the 50% white cloud overlay
        mr, mg, mb, ma = out_img.getpixel((8, 8))
        self.assertGreater(mr, 130)
        self.assertGreater(mg, 170)
        self.assertGreater(mb, 215)


if __name__ == "__main__":
    unittest.main()
