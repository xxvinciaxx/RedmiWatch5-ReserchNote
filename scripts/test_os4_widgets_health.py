#!/usr/bin/env python3
"""
Unit tests and conditional real-firmware integration test for
`os4_widget_compositor.py` and `port_os4_widgets_health.py`.
"""

from __future__ import annotations

import struct
import sys
import unittest
from pathlib import Path

from PIL import Image, ImageDraw

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from egmi_res_tool import (  # noqa: E402
    LV_COLOR_FORMAT_I8,
    LV_IMAGE_COMPRESS_RLE,
    LV_IMAGE_FLAGS_COMPRESSED,
    LVGL_V9_MAGIC,
    bkdr1313,
    build_egmi_res,
    lv_rle_compress,
    parse_egmi_res,
    parse_romfs,
)
from os4_widget_compositor import (  # noqa: E402
    LV_COLOR_FORMAT_ARGB8888,
    LV_COLOR_FORMAT_I4,
    LV_COLOR_FORMAT_XRGB8888,
    decode_lvgl_v9_rgba,
    encode_lvgl_v9_i8,
    mirror_rtl,
    nine_slice_resize,
    precomposite_os4_card,
)
from patch_quickapp_romfs import RomfsDir  # noqa: E402
from port_os4_widgets_health import (  # noqa: E402
    HEALTH_RES_FILES,
    port_health_widgets,
)

O65M_BIN = Path("/working_dir/c_815e110fddb7e3d5/o65m_stock/vela_app.bin")
GRASSLTE_BIN = Path("/working_dir/c_815e110fddb7e3d5/grasslte/bins/vela_app.bin")


def _make_rle_blk4(raw: bytes) -> bytes:
    """Minimal literal-run RLE encoder for 4-byte pixel blocks (for test fixtures)."""
    out = bytearray()
    n_blk = len(raw) // 4
    i = 0
    while i < n_blk:
        chunk = min(127, n_blk - i)
        out.append(0x80 | chunk)
        out.extend(raw[i * 4 : (i + chunk) * 4])
        i += chunk
    return bytes(out)


def _walk_romfs(d: RomfsDir, prefix: str = "") -> dict[str, bytes]:
    res: dict[str, bytes] = {}
    for e in d.entries:
        p = f"{prefix}/{e.name}" if prefix else e.name
        if isinstance(e, RomfsDir):
            res.update(_walk_romfs(e, p))
        else:
            res[p] = e.data
    return res


class TestOs4WidgetCompositor(unittest.TestCase):
    def test_encode_decode_i8_raw_and_rle(self) -> None:
        im = Image.new("RGBA", (32, 24), (0, 0, 0, 0))
        d = ImageDraw.Draw(im)
        d.rectangle((2, 2, 29, 21), fill=(240, 80, 40, 255))
        d.ellipse((10, 6, 22, 18), fill=(40, 200, 120, 180))

        for compress in (False, True):
            for dither in (False, True):
                blob = encode_lvgl_v9_i8(im, compress=compress, dither=dither)
                magic, cf, flags, w, h, stride, _ = struct.unpack_from("<BBHHHHH", blob, 0)
                self.assertEqual(magic, LVGL_V9_MAGIC)
                self.assertEqual(cf, LV_COLOR_FORMAT_I8)
                self.assertEqual((w, h, stride), (32, 24, 32))
                self.assertEqual(flags, LV_IMAGE_FLAGS_COMPRESSED if compress else 0)
                dec = decode_lvgl_v9_rgba(blob)
                self.assertEqual(dec.mode, "RGBA")
                self.assertEqual(dec.size, (32, 24))
                # Corner stays transparent.
                self.assertEqual(dec.getpixel((0, 0))[3], 0)
                # Solid rectangle interior stays opaque and warm red-orange.
                r, g, b, a = dec.getpixel((5, 5))
                self.assertEqual(a, 255)
                self.assertGreater(r, 200)
                self.assertLess(b, 80)

    def test_decode_argb8888_and_xrgb8888(self) -> None:
        w, h = 4, 2
        # BGRA order: red (semi-transparent), green, blue, white
        pixels = bytes(
            [
                10, 20, 240, 128,
                30, 220, 40, 255,
                250, 50, 60, 200,
                255, 255, 255, 0,
            ]
            * 2
        )
        raw_argb = struct.pack("<BBHHHHH", LVGL_V9_MAGIC, LV_COLOR_FORMAT_ARGB8888, 0, w, h, w * 4, 0) + pixels
        im_argb = decode_lvgl_v9_rgba(raw_argb)
        self.assertEqual(im_argb.getpixel((0, 0)), (240, 20, 10, 128))
        self.assertEqual(im_argb.getpixel((1, 0)), (40, 220, 30, 255))
        self.assertEqual(im_argb.getpixel((3, 0)), (255, 255, 255, 0))

        # XRGB8888 forces alpha=255.
        raw_xrgb = struct.pack("<BBHHHHH", LVGL_V9_MAGIC, LV_COLOR_FORMAT_XRGB8888, 0, w, h, w * 4, 0) + pixels
        im_xrgb = decode_lvgl_v9_rgba(raw_xrgb)
        self.assertEqual(im_xrgb.getpixel((3, 0)), (255, 255, 255, 255))

        # RLE-compressed ARGB8888 (blk_size=4).
        comp = _make_rle_blk4(pixels)
        rle_argb = (
            struct.pack(
                "<BBHHHHHIII",
                LVGL_V9_MAGIC,
                LV_COLOR_FORMAT_ARGB8888,
                LV_IMAGE_FLAGS_COMPRESSED,
                w,
                h,
                w * 4,
                0,
                LV_IMAGE_COMPRESS_RLE,
                len(comp),
                len(pixels),
            )
            + comp
        )
        im_rle = decode_lvgl_v9_rgba(rle_argb)
        self.assertEqual(im_rle.tobytes(), im_argb.tobytes())

    def test_decode_i4_raw_and_rle(self) -> None:
        w, h = 4, 2
        pal = bytearray(64)
        # Index 0: transparent, Index 1: red, Index 2: blue
        pal[4:8] = bytes([0, 0, 255, 255])
        pal[8:12] = bytes([255, 0, 0, 255])
        # Row 0: [0, 1, 2, 1] -> 0x01, 0x21
        # Row 1: [2, 2, 0, 1] -> 0x22, 0x01
        idx = bytes([0x01, 0x21, 0x22, 0x01])
        body = bytes(pal) + idx

        raw_i4 = struct.pack("<BBHHHHH", LVGL_V9_MAGIC, LV_COLOR_FORMAT_I4, 0, w, h, 2, 0) + body
        im = decode_lvgl_v9_rgba(raw_i4)
        self.assertEqual(im.getpixel((0, 0)), (0, 0, 0, 0))
        self.assertEqual(im.getpixel((1, 0)), (255, 0, 0, 255))
        self.assertEqual(im.getpixel((2, 0)), (0, 0, 255, 255))
        self.assertEqual(im.getpixel((0, 1)), (0, 0, 255, 255))
        self.assertEqual(im.getpixel((3, 1)), (255, 0, 0, 255))

        comp = lv_rle_compress(body)
        rle_i4 = (
            struct.pack(
                "<BBHHHHHIII",
                LVGL_V9_MAGIC,
                LV_COLOR_FORMAT_I4,
                LV_IMAGE_FLAGS_COMPRESSED,
                w,
                h,
                2,
                0,
                LV_IMAGE_COMPRESS_RLE,
                len(comp),
                len(body),
            )
            + comp
        )
        im_rle = decode_lvgl_v9_rgba(rle_i4)
        self.assertEqual(im_rle.tobytes(), im.tobytes())

    def test_decode_invalid_errors(self) -> None:
        with self.assertRaises(ValueError):
            decode_lvgl_v9_rgba(b"short")
        with self.assertRaises(ValueError):
            decode_lvgl_v9_rgba(b"\x00" * 16)

    def test_nine_slice_resize_preserves_corners(self) -> None:
        src = Image.new("RGBA", (100, 80), (40, 60, 80, 255))
        # Paint distinctive 10x10 corner markers.
        d = ImageDraw.Draw(src)
        d.rectangle((0, 0, 9, 9), fill=(255, 0, 0, 255))
        d.rectangle((90, 0, 99, 9), fill=(0, 255, 0, 255))
        d.rectangle((0, 70, 9, 79), fill=(0, 0, 255, 255))
        d.rectangle((90, 70, 99, 79), fill=(255, 255, 0, 255))

        out = nine_slice_resize(src, 220, 140, corner_px=12)
        self.assertEqual(out.size, (220, 140))
        self.assertEqual(out.getpixel((5, 5)), (255, 0, 0, 255))
        self.assertEqual(out.getpixel((215, 5)), (0, 255, 0, 255))
        self.assertEqual(out.getpixel((5, 135)), (0, 0, 255, 255))
        self.assertEqual(out.getpixel((215, 135)), (255, 255, 0, 255))

        # Clamps gracefully when target is smaller than 2*corner_px.
        small = nine_slice_resize(src, 20, 16, corner_px=28)
        self.assertEqual(small.size, (20, 16))

    def test_precomposite_os4_card(self) -> None:
        fg = Image.new("RGBA", (352, 176), (100, 150, 200, 128))
        card = precomposite_os4_card(
            fg, 416, 200, bg_rgb=(18, 22, 28), rim_alpha=36, corner_radius=28
        )
        self.assertEqual(card.size, (416, 200))
        self.assertEqual(card.mode, "RGBA")
        # Outer corner must stay transparent.
        self.assertEqual(card.getpixel((0, 0))[3], 0)
        # Center must be opaque and blended between bg_rgb and fg.
        r, g, b, a = card.getpixel((208, 100))
        self.assertEqual(a, 255)
        self.assertGreater(r, 18)
        self.assertLess(r, 100)
        # Top center rim pixel should be brighter than interior pixel below it.
        rim_lum = sum(card.getpixel((208, 0))[:3])
        in_lum = sum(card.getpixel((208, 2))[:3])
        self.assertGreater(rim_lum, in_lum)

    def test_mirror_rtl(self) -> None:
        im = Image.new("RGBA", (10, 4), (0, 0, 0, 255))
        im.putpixel((1, 2), (255, 0, 0, 255))
        mir = mirror_rtl(im)
        self.assertEqual(mir.getpixel((8, 2)), (255, 0, 0, 255))
        self.assertEqual(mir.getpixel((1, 2)), (0, 0, 0, 255))

    def test_port_health_widgets_synthetic_preserves_untouched(self) -> None:
        untouched_hash = bkdr1313("untouched_keep_me.bin")
        untouched_payload = b"CUSTOM_RAW_SENTINEL_DATA"

        card_416 = encode_lvgl_v9_i8(Image.new("RGBA", (416, 200), (30, 40, 50, 255)), compress=True)
        icon_32 = encode_lvgl_v9_i8(Image.new("RGBA", (32, 32), (200, 100, 50, 255)), compress=True)
        dark_384 = encode_lvgl_v9_i8(Image.new("RGBA", (384, 180), (20, 20, 25, 255)), compress=True)

        o_map = {
            "heartrate.res": build_egmi_res(
                0x11111111,
                {
                    bkdr1313("heartrate_widget.bin"): card_416,
                    bkdr1313("heartrate_widget_RTL.bin"): card_416,
                    bkdr1313("heartrate_12_dark.bin"): dark_384,
                    untouched_hash: untouched_payload,
                },
            ),
            "oxygen.res": build_egmi_res(
                0x22222222,
                {
                    bkdr1313("oxygen_widget.bin"): card_416,
                    bkdr1313("oxygen_widget_RTL.bin"): card_416,
                    bkdr1313("widget12_dark.bin"): dark_384,
                    untouched_hash: untouched_payload,
                },
            ),
            "activities.res": build_egmi_res(
                0x33333333,
                {
                    bkdr1313("widget/calorie_light12_ui20.bin"): card_416,
                    bkdr1313("widget/calories_32px.bin"): icon_32,
                    untouched_hash: untouched_payload,
                },
            ),
        }

        g_map = {
            "activities/widget/widget_13_background.bin": encode_lvgl_v9_i8(
                Image.new("RGBA", (416, 176), (30, 30, 35, 180)), compress=False
            ),
            "activities/widget/calories_32px.bin": icon_32,
            "heartrate/icon/hr_widget_13_bg.bin": encode_lvgl_v9_i8(
                Image.new("RGBA", (416, 176), (40, 20, 25, 180)), compress=False
            ),
            "heartrate/icon/chart_bg.bin": encode_lvgl_v9_i8(
                Image.new("RGBA", (304, 80), (200, 50, 50, 120)), compress=False
            ),
            "oxygen/icon/bg_widget13.bin": encode_lvgl_v9_i8(
                Image.new("RGBA", (416, 176), (20, 35, 50, 180)), compress=False
            ),
            "oxygen/icon/widget12_dark.bin": encode_lvgl_v9_i8(
                Image.new("RGBA", (352, 176), (15, 25, 45, 200)), compress=False
            ),
        }

        stats: dict[str, dict[str, int]] = {}
        updated = port_health_widgets(o_map, g_map, dither=False, stats=stats)
        self.assertEqual(set(updated.keys()), {"activities.res", "heartrate.res", "oxygen.res"})

        for name in updated:
            _, entries = parse_egmi_res(updated[name])
            self.assertEqual(entries[untouched_hash], untouched_payload)

        # Verify activities card is RAW I8 (flags=0x0000).
        _, act_entries = parse_egmi_res(updated["activities.res"])
        act_card = act_entries[bkdr1313("widget/calorie_light12_ui20.bin")]
        _, cf, flags, w, h, _, _ = struct.unpack_from("<BBHHHHH", act_card, 0)
        self.assertEqual((cf, flags, w, h), (10, 0, 416, 200))
        self.assertEqual(stats["activities.res"]["ported_entries"], 2)
        self.assertEqual(stats["heartrate.res"]["ported_entries"], 3)
        self.assertEqual(stats["oxygen.res"]["ported_entries"], 3)


@unittest.skipUnless(
    O65M_BIN.is_file() and GRASSLTE_BIN.is_file(),
    "Real firmware bins not present (CI mode)",
)
class TestOs4WidgetsHealthIntegration(unittest.TestCase):
    def test_real_firmware_roundtrip(self) -> None:
        o_raw = O65M_BIN.read_bytes()
        g_raw = GRASSLTE_BIN.read_bytes()

        _, o_root, _ = parse_romfs(o_raw, verify_checksums=False)
        _, g_root, _ = parse_romfs(g_raw, verify_checksums=False)

        o_res_map = {}
        for name in HEALTH_RES_FILES:
            rf = o_root.get_file(name)
            self.assertIsNotNone(rf, f"Missing {name} in o65m stock vela_app.bin")
            o_res_map[name] = rf.data

        g_map = _walk_romfs(g_root)
        stats: dict[str, dict[str, int]] = {}
        updated = port_health_widgets(o_res_map, g_map, dither=True, stats=stats)

        self.assertEqual(set(updated.keys()), set(HEALTH_RES_FILES))
        self.assertEqual(stats["activities.res"]["ported_entries"], 26)  # 22 cards + 3 icons + 1 rainbow stencil
        self.assertEqual(stats["heartrate.res"]["ported_entries"], 3)
        self.assertEqual(stats["oxygen.res"]["ported_entries"], 3)
        self.assertEqual(stats["sleep.res"]["ported_entries"], 6)
        self.assertEqual(stats["pressure.res"]["ported_entries"], 14)

        # Verify every container parses cleanly, entry counts match, and untouched entries stay byte-identical.
        for name in HEALTH_RES_FILES:
            orig_app, orig_entries = parse_egmi_res(o_res_map[name])
            new_app, new_entries = parse_egmi_res(updated[name])
            self.assertEqual(orig_app, new_app)
            self.assertEqual(set(orig_entries.keys()), set(new_entries.keys()))
            changed = sum(1 for h in orig_entries if orig_entries[h] != new_entries[h])
            self.assertEqual(changed, stats[name]["ported_entries"])
            # All ported entries must decode cleanly via decode_lvgl_v9_rgba.
            for h in orig_entries:
                if orig_entries[h] != new_entries[h]:
                    img = decode_lvgl_v9_rgba(new_entries[h])
                    self.assertEqual(img.mode, "RGBA")


if __name__ == "__main__":
    unittest.main()
