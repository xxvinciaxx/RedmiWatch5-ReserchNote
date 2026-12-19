"""Check o65m health page assets before building the CLI (Python 3.11+)."""
from pathlib import Path
import struct
import tomllib
import unittest

MODULES = Path(__file__).resolve().parents[1] / "canopus" / "modules"
HEADER = struct.Struct("<BBHHHHH")


class TestH4Resources(unittest.TestCase):
    def test_health_page_assets(self):
        for app in ("sleep", "pressure", "breath"):
            folder = MODULES / f"{app}-h4-o65m"
            with (folder / "Canopus.toml").open("rb") as src:
                declared = tomllib.load(src)["resources"]["files"]
            bundled = {p.relative_to(folder).as_posix() for p in (folder / "resources").glob("*.bin")}
            with self.subTest(app=app):
                self.assertIn(f"resources/{app}_launcher.bin", declared)
                self.assertCountEqual(declared, bundled)
            for name in declared:
                with self.subTest(app=app, asset=name):
                    data = (folder / name).read_bytes()
                    magic, cf, flags, w, h, stride, _ = HEADER.unpack_from(data)
                    # Current modules package raw LVGL v9 I8 assets with a 256-entry palette.
                    self.assertEqual((magic, cf, flags), (0x19, 10, 0))
                    self.assertGreaterEqual(stride, w)
                    self.assertEqual(len(data), HEADER.size + 1024 + stride * h)
                    side = 128 if name.endswith("_launcher.bin") else (
                        160 if name.startswith("resources/tier_") else
                        64 if name == "resources/breath_hero.bin" else 80
                    )
                    self.assertEqual((w, h), (side, side))


if __name__ == "__main__":
    unittest.main()
