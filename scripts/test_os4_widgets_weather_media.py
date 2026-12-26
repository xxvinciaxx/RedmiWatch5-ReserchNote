"""Unit and conditional real-firmware integration tests for port_os4_widgets_weather_media.py."""
from __future__ import annotations

import struct
import sys
import unittest
from pathlib import Path
from typing import Dict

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
    decode_lvgl_v9_i8_any,
    encode_lvgl_v9_i8,
    parse_egmi_res,
)
from patch_quickapp_romfs import parse_romfs  # noqa: E402
import port_os4_widgets_weather_media as pwm  # noqa: E402

O65M_STOCK_BIN = Path("/working_dir/c_815e110fddb7e3d5/o65m_stock/vela_app.bin")
GRASSLTE_BIN = Path("/working_dir/c_815e110fddb7e3d5/grasslte/bins/vela_app.bin")


def _encode_argb8888_raw(img: Image.Image) -> bytes:
    rgba = img.convert("RGBA")
    w, h = rgba.size
    stride = w * 4
    raw = bytearray(stride * h)
    src = rgba.tobytes()
    raw[0::4] = src[2::4]  # B
    raw[1::4] = src[1::4]  # G
    raw[2::4] = src[0::4]  # R
    raw[3::4] = src[3::4]  # A
    hdr = struct.pack("<BBHHHHH", LVGL_V9_MAGIC, pwm.LV_COLOR_FORMAT_ARGB8888, 0, w, h, stride, 0)
    return hdr + bytes(raw)


def _make_rounded_gradient(size: tuple[int, int], top_rgb: tuple[int, int, int], btm_rgb: tuple[int, int, int], radius: int = 28) -> Image.Image:
    w, h = size
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    draw = ImageDraw.Draw(img)
    for y in range(h):
        t = y / max(1, h - 1)
        r = int(round(top_rgb[0] * (1.0 - t) + btm_rgb[0] * t))
        g = int(round(top_rgb[1] * (1.0 - t) + btm_rgb[1] * t))
        b = int(round(top_rgb[2] * (1.0 - t) + btm_rgb[2] * t))
        draw.line([(0, y), (w - 1, y)], fill=(r, g, b, 255))
    mask = Image.new("L", (w, h), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, w - 1, h - 1), radius=radius, fill=255)
    img.putalpha(mask)
    return img


def _assert_valid_rle_i8(tc: unittest.TestCase, payload: bytes, expected_size: tuple[int, int], label: str) -> None:
    tc.assertGreaterEqual(len(payload), 24, f"{label}: payload too short")
    magic, cf, flags, w, h, stride, _ = struct.unpack_from("<BBHHHHH", payload, 0)
    tc.assertEqual(magic, LVGL_V9_MAGIC, f"{label}: bad LVGL magic")
    tc.assertEqual(cf, LV_COLOR_FORMAT_I8, f"{label}: expected I8 cf=10")
    tc.assertEqual(flags, LV_IMAGE_FLAGS_COMPRESSED, f"{label}: expected RLE flags=0x0008")
    tc.assertEqual((w, h), expected_size, f"{label}: size mismatch")
    tc.assertEqual(stride, w, f"{label}: unexpected stride")
    method_word, comp_sz, decomp_sz = struct.unpack_from("<III", payload, 12)
    tc.assertEqual(method_word & 0xF, LV_IMAGE_COMPRESS_RLE, f"{label}: expected RLE method=1")
    tc.assertEqual(24 + comp_sz, len(payload), f"{label}: compressed size mismatch")
    tc.assertGreaterEqual(decomp_sz, 1024 + w * h, f"{label}: decompressed size too small")
    rw, rh, _, rflags = decode_lvgl_v9_i8_any(payload)
    tc.assertEqual((rw, rh, rflags), (expected_size[0], expected_size[1], LV_IMAGE_FLAGS_COMPRESSED), label)


class TestOs4WidgetsWeatherMediaUnit(unittest.TestCase):
    def test_mapping_table_counts_and_uniqueness(self) -> None:
        self.assertEqual(len(pwm.WEATHER_WIDGET_BG_MAP), 44)
        self.assertEqual(len({d for d, _ in pwm.WEATHER_WIDGET_BG_MAP}), 44)
        self.assertEqual(len(pwm.WEATHER_WIDGET_PREVIEW_MAP), 4)
        self.assertEqual(len(pwm.WEATHER_WIDGET_ICON_MAP), 4)
        self.assertEqual(len(pwm.WEATHER_SUNTIME_CURVE_MAP), 9)
        self.assertEqual(len(pwm.MEDIA_WIDGET_MAP), 4)
        self.assertEqual(len(pwm.MEDIA_WIDGET_BG_VARIANTS), 4)

    def test_nine_slice_preserves_rounded_corners(self) -> None:
        src = _make_rounded_gradient((416, 176), (30, 80, 180), (10, 20, 60), radius=30)
        out = pwm.nine_slice_vertical_fit(src, (416, 200), cap_top=44, cap_bottom=44)
        self.assertEqual(out.size, (416, 200))
        self.assertEqual(out.getpixel((0, 0))[3], 0)
        self.assertEqual(out.getpixel((415, 0))[3], 0)
        self.assertEqual(out.getpixel((0, 199))[3], 0)
        self.assertEqual(out.getpixel((415, 199))[3], 0)
        self.assertEqual(out.getpixel((208, 100))[3], 255)

    def test_decode_argb8888_raw(self) -> None:
        src = Image.new("RGBA", (16, 12), (12, 34, 56, 200))
        src.putpixel((5, 7), (250, 100, 50, 255))
        enc = _encode_argb8888_raw(src)
        dec = pwm.decode_lvgl_v9_to_pil(enc)
        self.assertEqual(dec.size, (16, 12))
        self.assertEqual(dec.getpixel((0, 0)), (12, 34, 56, 200))
        self.assertEqual(dec.getpixel((5, 7)), (250, 100, 50, 255))

    def test_synthetic_port_weather_and_media_preserves_untouched(self) -> None:
        untouched_w_hash = bkdr1313("widget/untouched_sentinel.bin")
        untouched_w_pay = b"SENTINEL_WEATHER_RAW_BYTES_1234"
        w_entries: Dict[int, bytes] = {untouched_w_hash: untouched_w_pay}

        g_map: Dict[str, bytes] = {}
        bg_src = encode_lvgl_v9_i8(_make_rounded_gradient((416, 176), (40, 100, 200), (15, 35, 90)), compress=False)
        for dst_name, src_path in pwm.WEATHER_WIDGET_BG_MAP:
            w_entries[bkdr1313(dst_name)] = encode_lvgl_v9_i8(Image.new("RGBA", (416, 200), (0, 0, 0, 255)), compress=True)
            g_map[src_path] = bg_src

        prev_src = encode_lvgl_v9_i8(Image.new("RGBA", (416, 288), (50, 70, 120, 255)), compress=False)
        for dst_name, src_path in pwm.WEATHER_WIDGET_PREVIEW_MAP:
            w_entries[bkdr1313(dst_name)] = encode_lvgl_v9_i8(Image.new("RGBA", (384, 180), (0, 0, 0, 255)), compress=True)
            g_map[src_path] = prev_src

        icon_src = encode_lvgl_v9_i8(Image.new("RGBA", (64, 32), (255, 255, 255, 255)), compress=False)
        for dst_name, src_path, sz in pwm.WEATHER_WIDGET_ICON_MAP:
            w_entries[bkdr1313(dst_name)] = encode_lvgl_v9_i8(Image.new("RGBA", sz, (0, 0, 0, 0)), compress=True)
            g_map[src_path] = icon_src

        curve_src = _encode_argb8888_raw(_make_rounded_gradient((416, 112), (90, 80, 160), (140, 100, 120)))
        for dst_name, src_path in pwm.WEATHER_SUNTIME_CURVE_MAP:
            w_entries[bkdr1313(dst_name)] = encode_lvgl_v9_i8(Image.new("RGBA", (416, 200), (0, 0, 0, 255)), compress=True)
            g_map[src_path] = curve_src

        untouched_m_hash = bkdr1313("untouched_media_sentinel.bin")
        untouched_m_pay = b"SENTINEL_MEDIA_RAW_BYTES_5678"
        m_entries: Dict[int, bytes] = {untouched_m_hash: untouched_m_pay}
        for dst_name, src_path, sz in pwm.MEDIA_WIDGET_MAP:
            m_entries[bkdr1313(dst_name)] = encode_lvgl_v9_i8(Image.new("RGBA", sz, (0, 0, 0, 0)), compress=True)
            if dst_name == "widget_light12.bin":
                g_map[src_path] = encode_lvgl_v9_i8(Image.new("RGBA", (352, 176), (30, 40, 50, 255)), compress=False)
            else:
                g_map[src_path] = _encode_argb8888_raw(Image.new("RGBA", sz, (200, 220, 255, 255)))

        g_map[pwm.MEDIA_WIDGET_BG_SOURCE] = encode_lvgl_v9_i8(
            _make_rounded_gradient((416, 176), (12, 50, 40), (8, 24, 20)), compress=False
        )
        for dst_name, _, _ in pwm.MEDIA_WIDGET_BG_VARIANTS:
            m_entries[bkdr1313(dst_name)] = encode_lvgl_v9_i8(Image.new("RGBA", (416, 200), (0, 0, 0, 255)), compress=True)

        stats: Dict[str, object] = {}
        out = pwm.port_weather_media_widgets(
            {
                "weather.res": build_egmi_res(bkdr1313("weather"), w_entries),
                "media.res": build_egmi_res(bkdr1313("media"), m_entries),
            },
            g_map,
            stats_out=stats,
        )

        self.assertEqual(stats["weather"]["total"], 61)
        self.assertEqual(stats["media"]["total"], 8)

        _, out_w = parse_egmi_res(out["weather.res"])
        self.assertEqual(out_w[untouched_w_hash], untouched_w_pay)
        for dst_name, _ in pwm.WEATHER_WIDGET_BG_MAP:
            _assert_valid_rle_i8(self, out_w[bkdr1313(dst_name)], (416, 200), dst_name)
        for dst_name, _ in pwm.WEATHER_WIDGET_PREVIEW_MAP:
            _assert_valid_rle_i8(self, out_w[bkdr1313(dst_name)], (384, 180), dst_name)
        for dst_name, _, sz in pwm.WEATHER_WIDGET_ICON_MAP:
            _assert_valid_rle_i8(self, out_w[bkdr1313(dst_name)], sz, dst_name)
        for dst_name, _ in pwm.WEATHER_SUNTIME_CURVE_MAP:
            _assert_valid_rle_i8(self, out_w[bkdr1313(dst_name)], (416, 200), dst_name)

        _, out_m = parse_egmi_res(out["media.res"])
        self.assertEqual(out_m[untouched_m_hash], untouched_m_pay)
        for dst_name, _, sz in pwm.MEDIA_WIDGET_MAP:
            _assert_valid_rle_i8(self, out_m[bkdr1313(dst_name)], sz, dst_name)
        for dst_name, _, _ in pwm.MEDIA_WIDGET_BG_VARIANTS:
            _assert_valid_rle_i8(self, out_m[bkdr1313(dst_name)], (416, 200), dst_name)


@unittest.skipUnless(
    O65M_STOCK_BIN.is_file() and GRASSLTE_BIN.is_file(),
    "Real firmware bins not available in this environment",
)
class TestOs4WidgetsWeatherMediaIntegration(unittest.TestCase):
    def test_real_firmware_integration(self) -> None:
        _, o_root, _ = parse_romfs(O65M_STOCK_BIN.read_bytes(), verify_checksums=False)
        _, g_root, _ = parse_romfs(GRASSLTE_BIN.read_bytes(), verify_checksums=False)

        orig_w_bytes = o_root.get_file("weather.res").data
        orig_m_bytes = o_root.get_file("media.res").data
        grasslte_map = pwm.collect_romfs_files(g_root, ("weather/", "media/"))

        stats: Dict[str, object] = {}
        updated = pwm.port_weather_media_widgets(
            {"weather.res": orig_w_bytes, "media.res": orig_m_bytes},
            grasslte_map,
            stats_out=stats,
        )

        self.assertEqual(stats["weather"]["bg"], 44)
        self.assertEqual(stats["weather"]["preview"], 4)
        self.assertEqual(stats["weather"]["icon"], 4)
        self.assertEqual(stats["weather"]["suntime_curve"], 9)
        self.assertEqual(stats["weather"]["total"], 61)
        self.assertEqual(stats["media"]["mapped"], 4)
        self.assertEqual(stats["media"]["bg_variants"], 4)
        self.assertEqual(stats["media"]["total"], 8)

        # Verify weather.res size stays sane
        new_w_bytes = updated["weather.res"]
        self.assertLessEqual(len(new_w_bytes) - len(orig_w_bytes), 512 * 1024)

        _, orig_w = parse_egmi_res(orig_w_bytes)
        _, new_w = parse_egmi_res(new_w_bytes)
        touched_w = (
            {bkdr1313(d) for d, _ in pwm.WEATHER_WIDGET_BG_MAP}
            | {bkdr1313(d) for d, _ in pwm.WEATHER_WIDGET_PREVIEW_MAP}
            | {bkdr1313(d) for d, _, _ in pwm.WEATHER_WIDGET_ICON_MAP}
            | {bkdr1313(d) for d, _ in pwm.WEATHER_SUNTIME_CURVE_MAP}
        )
        for h, pay in orig_w.items():
            if h not in touched_w:
                self.assertEqual(new_w[h], pay, f"Untouched weather.res entry 0x{h:08x} changed")

        for dst_name, _ in pwm.WEATHER_WIDGET_BG_MAP:
            _assert_valid_rle_i8(self, new_w[bkdr1313(dst_name)], (416, 200), dst_name)
        for dst_name, _ in pwm.WEATHER_WIDGET_PREVIEW_MAP:
            _assert_valid_rle_i8(self, new_w[bkdr1313(dst_name)], (384, 180), dst_name)
        for dst_name, _, sz in pwm.WEATHER_WIDGET_ICON_MAP:
            _assert_valid_rle_i8(self, new_w[bkdr1313(dst_name)], sz, dst_name)
        for dst_name, _ in pwm.WEATHER_SUNTIME_CURVE_MAP:
            _assert_valid_rle_i8(self, new_w[bkdr1313(dst_name)], (416, 200), dst_name)

        bg_total = sum(len(new_w[bkdr1313(d)]) for d, _ in pwm.WEATHER_WIDGET_BG_MAP)
        self.assertLessEqual(bg_total, int(3.0 * 1024 * 1024), f"bg total too large: {bg_total:,} B")

        # Verify media.res untouched entries & ported entries
        _, orig_m = parse_egmi_res(orig_m_bytes)
        _, new_m = parse_egmi_res(updated["media.res"])
        touched_m = (
            {bkdr1313(d) for d, _, _ in pwm.MEDIA_WIDGET_MAP}
            | {bkdr1313(d) for d, _, _ in pwm.MEDIA_WIDGET_BG_VARIANTS}
        )
        for h, pay in orig_m.items():
            if h not in touched_m:
                self.assertEqual(new_m[h], pay, f"Untouched media.res entry 0x{h:08x} changed")

        for dst_name, _, sz in pwm.MEDIA_WIDGET_MAP:
            _assert_valid_rle_i8(self, new_m[bkdr1313(dst_name)], sz, dst_name)
        for dst_name, _, _ in pwm.MEDIA_WIDGET_BG_VARIANTS:
            _assert_valid_rle_i8(self, new_m[bkdr1313(dst_name)], (416, 200), dst_name)


if __name__ == "__main__":
    unittest.main()
