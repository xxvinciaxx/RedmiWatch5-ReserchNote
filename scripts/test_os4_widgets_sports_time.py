#!/usr/bin/env python3
"""
test_os4_widgets_sports_time.py — Unit and integration tests for Branch 3
(`scripts/port_os4_widgets_sports_time.py`).
"""

from __future__ import annotations

import struct
import sys
import unittest
from pathlib import Path
from typing import Dict

from PIL import Image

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
from patch_quickapp_romfs import RomfsDir, parse_romfs  # noqa: E402
from port_os4_widgets_sports_time import (  # noqa: E402
    STOPWACH_PREVIEW_HASH,
    STOPWACH_PREVIEW_KEY,
    port_sports_time_widgets,
)

O65M_BIN = Path("/working_dir/c_815e110fddb7e3d5/o65m_stock/vela_app.bin")
GRASSLTE_BIN = Path("/working_dir/c_815e110fddb7e3d5/grasslte/bins/vela_app.bin")


def _make_solid(w: int, h: int, rgba: tuple[int, int, int, int], *, compress: bool = True) -> bytes:
    im = Image.new("RGBA", (w, h), rgba)
    return encode_lvgl_v9_i8(im, compress=compress)


def _make_asymmetric_card(w: int, h: int, bg_rgba: tuple[int, int, int, int]) -> bytes:
    """Translucent card with an opaque marker on the left side to test RTL mirroring."""
    im = Image.new("RGBA", (w, h), bg_rgba)
    for y in range(h // 4, 3 * h // 4):
        for x in range(16, 48):
            im.putpixel((x, y), (40, 220, 120, 255))
    return encode_lvgl_v9_i8(im, compress=False)


def _avg_lum(im: Image.Image) -> float:
    px = list(im.getdata())
    vis = [p for p in px if p[3] > 128]
    if not vis:
        return 0.0
    return sum(0.299 * r + 0.587 * g + 0.114 * b for r, g, b, _ in vis) / len(vis)


def _assert_rle_i8(tc: unittest.TestCase, payload: bytes, size: tuple[int, int]) -> Image.Image:
    tc.assertEqual(payload[0], LVGL_V9_MAGIC)
    _, cf, flags, w, h, stride, _ = struct.unpack_from("<BBHHHHH", payload, 0)
    tc.assertEqual(cf, LV_COLOR_FORMAT_I8)
    tc.assertEqual(flags, LV_IMAGE_FLAGS_COMPRESSED)
    tc.assertEqual((w, h, stride), (size[0], size[1], size[0]))
    method_word = struct.unpack_from("<I", payload, 12)[0]
    tc.assertEqual(method_word & 0xF, LV_IMAGE_COMPRESS_RLE)
    rw, rh, rgba, _ = decode_lvgl_v9_i8_any(payload)
    tc.assertEqual((rw, rh), size)
    return Image.frombytes("RGBA", (rw, rh), rgba)


def _assert_raw_i8(tc: unittest.TestCase, payload: bytes, size: tuple[int, int]) -> Image.Image:
    tc.assertEqual(payload[0], LVGL_V9_MAGIC)
    _, cf, flags, w, h, stride, _ = struct.unpack_from("<BBHHHHH", payload, 0)
    tc.assertEqual(cf, LV_COLOR_FORMAT_I8)
    tc.assertEqual(flags, 0)
    tc.assertEqual((w, h, stride), (size[0], size[1], size[0]))
    rw, rh, rgba, _ = decode_lvgl_v9_i8_any(payload)
    tc.assertEqual((rw, rh), size)
    return Image.frombytes("RGBA", (rw, rh), rgba)


class TestPortOs4WidgetsSportsTimeSynthetic(unittest.TestCase):
    def _build_synthetic_inputs(self) -> tuple[Dict[str, bytes], Dict[str, bytes]]:
        sentinel = b"\xde\xad\xbe\xef" * 8
        grasslte: Dict[str, bytes] = {}

        # sport_record.res: 161 sport icons + 6 card/preview entries + sentinel
        sr_entries: Dict[int, bytes] = {bkdr1313("untouched/sr.bin"): sentinel}
        for i in range(161):
            sport = f"sport_{i:03d}.bin"
            sr_entries[bkdr1313(f"widgets/48/{sport}")] = _make_solid(48, 48, (i, 120, 200, 255), compress=True)
            grasslte[f"sports/record/widgets/{sport}"] = _make_solid(48, 48, (200, i, 80, 255), compress=False)
        for k, sz in (
            ("widgets/sprd_widget_bg.bin", (416, 200)),
            ("widgets/sprd_record_bg.bin", (416, 200)),
            ("widgets/sprd_widget_bg_go.bin", (416, 200)),
            ("widgets/sprd_widget_bg_go_rtl.bin", (416, 200)),
            ("widgets/sprd_widget_record.bin", (384, 180)),
            ("widgets/sprd_widget_report.bin", (384, 180)),
        ):
            sr_entries[bkdr1313(k)] = _make_solid(sz[0], sz[1], (10, 10, 10, 255), compress=True)
        grasslte["sports/record/os4_widget/record_widget13_bg.bin"] = _make_solid(416, 176, (25, 25, 25, 200), compress=False)
        grasslte["sports/record/os4_widget/record_widget13_exist.bin"] = _make_asymmetric_card(416, 176, (25, 25, 25, 200))

        # sports.res
        sp_entries: Dict[int, bytes] = {
            bkdr1313("untouched/sp.bin"): sentinel,
            bkdr1313("widgets_preview/widget12_dark.bin"): _make_solid(384, 180, (20, 20, 20, 255)),
            bkdr1313("widgets_preview/widget12_light.bin"): _make_solid(384, 180, (20, 20, 20, 255)),
        }
        grasslte["sports/widgets_preview/widget12_dark.bin"] = _make_solid(352, 176, (28, 30, 34, 255), compress=False)
        grasslte["sports/widgets_preview/widget12_light.bin"] = _make_solid(352, 176, (245, 225, 40, 255), compress=False)

        # timer.res
        tm_entries: Dict[int, bytes] = {
            bkdr1313("untouched/tm.bin"): sentinel,
            bkdr1313("timer_start.bin"): _make_solid(48, 48, (1, 2, 3, 255), compress=False),
            bkdr1313("timer_pause.bin"): _make_solid(48, 48, (1, 2, 3, 255), compress=False),
            bkdr1313("timer_end.bin"): _make_solid(48, 48, (1, 2, 3, 255), compress=False),
            bkdr1313("timer_logo.bin"): _make_solid(80, 80, (1, 2, 3, 255)),
            bkdr1313("widget_bg.bin"): _make_solid(416, 200, (230, 230, 230, 255)),
            bkdr1313("widget_dark12.bin"): _make_solid(384, 184, (20, 20, 20, 255)),
            bkdr1313("widget_timer12_preview.bin"): _make_solid(384, 180, (230, 230, 230, 255)),
        }
        grasslte["timer/icon/widget_start.bin"] = _make_solid(48, 48, (0, 200, 100, 255), compress=False)
        grasslte["timer/icon/widget_pause.bin"] = _make_solid(48, 48, (255, 180, 0, 255), compress=False)
        grasslte["timer/icon/widget_end.bin"] = _make_solid(48, 48, (240, 60, 60, 255), compress=False)
        grasslte["timer/icon/timer_logo.bin"] = _make_solid(80, 80, (255, 140, 0, 255), compress=False)
        grasslte["timer/icon/widget_light12.bin"] = _make_solid(416, 288, (242, 242, 244, 240), compress=False)
        grasslte["timer/icon/widget_dark12.bin"] = _make_solid(352, 176, (26, 26, 28, 255), compress=False)

        # chronograph.res
        ch_entries: Dict[int, bytes] = {
            bkdr1313("untouched/ch.bin"): sentinel,
            bkdr1313("icon/stopwatch_80x80light.bin"): _make_solid(80, 80, (1, 1, 1, 255)),
            bkdr1313("icon/chronograph.bin"): _make_solid(48, 48, (1, 1, 1, 255)),
            bkdr1313("icon/tag_flag_img.bin"): _make_solid(32, 32, (1, 1, 1, 255)),
            STOPWACH_PREVIEW_HASH: _make_solid(384, 180, (230, 230, 230, 255)),
        }
        grasslte["chronograph/icon/stopwatch_80x80light.bin"] = _make_solid(80, 80, (50, 140, 255, 255), compress=False)
        grasslte["chronograph/icon/systray_chronograph.bin"] = _make_solid(48, 48, (255, 255, 255, 255), compress=False)
        grasslte["chronograph/icon/tag_flag_img.bin"] = _make_solid(32, 32, (255, 200, 0, 255), compress=False)
        grasslte["chronograph/icon/widget_chronograph_light12.bin"] = _make_solid(416, 288, (238, 238, 238, 255), compress=False)

        # alarm.res
        al_entries: Dict[int, bytes] = {
            bkdr1313("untouched/al.bin"): sentinel,
            bkdr1313("hand.bin"): _make_solid(80, 80, (1, 1, 1, 255)),
            bkdr1313("alarmwidget.bin"): _make_solid(96, 96, (1, 1, 1, 255)),
            bkdr1313("black.bin"): _make_solid(384, 180, (220, 220, 220, 255)),
        }
        grasslte["alarm/icon/n62/hand.bin"] = _make_solid(80, 80, (255, 160, 0, 255), compress=False)
        grasslte["alarm/icon/n62/alarm_80x80light.bin"] = _make_solid(80, 80, (255, 120, 0, 255), compress=False)
        grasslte["alarm/widget/widget13_bg.bin"] = _make_solid(416, 176, (240, 240, 242, 235), compress=False)

        o65_res_map = {
            "sport_record.res": build_egmi_res(bkdr1313("sport_record"), sr_entries),
            "sports.res": build_egmi_res(bkdr1313("sports"), sp_entries),
            "timer.res": build_egmi_res(bkdr1313("timer"), tm_entries),
            "chronograph.res": build_egmi_res(bkdr1313("chronograph"), ch_entries),
            "alarm.res": build_egmi_res(bkdr1313("alarm"), al_entries),
        }
        return o65_res_map, grasslte

    def test_synthetic_full_roundtrip(self) -> None:
        o65_map, grasslte = self._build_synthetic_inputs()
        stats: Dict[str, object] = {}
        patched = port_sports_time_widgets(o65_map, grasslte, dark_safe_sport_light=True, stats=stats)

        self.assertEqual(set(patched.keys()), set(o65_map.keys()))
        self.assertEqual(stats["total_ported"], 161 + 6 + 2 + 6 + 4 + 3)

        # sport_record.res checks
        _, sr = parse_egmi_res(patched["sport_record.res"])
        _, sr_orig = parse_egmi_res(o65_map["sport_record.res"])
        self.assertEqual(sr[bkdr1313("untouched/sr.bin")], sr_orig[bkdr1313("untouched/sr.bin")])
        for i in range(161):
            im = _assert_rle_i8(self, sr[bkdr1313(f"widgets/48/sport_{i:03d}.bin")], (48, 48))
            self.assertEqual(im.getpixel((24, 24))[:3], (200, i, 80))

        bg_im = _assert_rle_i8(self, sr[bkdr1313("widgets/sprd_widget_bg.bin")], (416, 200))
        self.assertEqual(bg_im.getpixel((208, 100))[3], 255)  # opaque center
        self.assertEqual(bg_im.getpixel((0, 0))[3], 0)  # rounded corner transparent

        # Live sprd_widget_bg_go uses clean blank record_widget13_bg.bin (never baked GPS preview exist.bin)
        go_im = _assert_rle_i8(self, sr[bkdr1313("widgets/sprd_widget_bg_go.bin")], (416, 200))
        rtl_im = _assert_rle_i8(self, sr[bkdr1313("widgets/sprd_widget_bg_go_rtl.bin")], (416, 200))
        self.assertLess(go_im.getpixel((30, 100))[1], 100)
        self.assertGreaterEqual(go_im.getpixel((20, 20))[3], 250)
        self.assertGreaterEqual(rtl_im.getpixel((395, 20))[3], 250)

        # sports.res checks
        _, sp = parse_egmi_res(patched["sports.res"])
        sp_light_darksafe = _assert_rle_i8(self, sp[bkdr1313("widgets_preview/widget12_light.bin")], (384, 180))
        self.assertLess(_avg_lum(sp_light_darksafe), 100.0)

        patched_bright = port_sports_time_widgets(o65_map, grasslte, dark_safe_sport_light=False)
        _, sp_b = parse_egmi_res(patched_bright["sports.res"])
        sp_light_raw = _assert_rle_i8(self, sp_b[bkdr1313("widgets_preview/widget12_light.bin")], (384, 180))
        self.assertGreater(_avg_lum(sp_light_raw), 180.0)

        # timer.res checks
        _, tm = parse_egmi_res(patched["timer.res"])
        for k in ("timer_start.bin", "timer_pause.bin", "timer_end.bin"):
            _assert_raw_i8(self, tm[bkdr1313(k)], (48, 48))
        _assert_rle_i8(self, tm[bkdr1313("timer_logo.bin")], (80, 80))
        t_bg = _assert_rle_i8(self, tm[bkdr1313("widget_bg.bin")], (416, 200))
        self.assertEqual(t_bg.getpixel((208, 100))[3], 255)
        self.assertGreater(_avg_lum(t_bg), 200.0)
        _assert_rle_i8(self, tm[bkdr1313("widget_dark12.bin")], (384, 184))
        _assert_rle_i8(self, tm[bkdr1313("widget_timer12_preview.bin")], (384, 180))

        # chronograph.res checks (exact typo hash 0x947c8fef)
        _, ch = parse_egmi_res(patched["chronograph.res"])
        _assert_rle_i8(self, ch[bkdr1313("icon/stopwatch_80x80light.bin")], (80, 80))
        _assert_rle_i8(self, ch[bkdr1313("icon/chronograph.bin")], (48, 48))
        _assert_rle_i8(self, ch[bkdr1313("icon/tag_flag_img.bin")], (32, 32))
        self.assertEqual(bkdr1313(STOPWACH_PREVIEW_KEY), 0x947C8FEF)
        _assert_rle_i8(self, ch[STOPWACH_PREVIEW_HASH], (384, 180))

        # alarm.res checks
        _, al = parse_egmi_res(patched["alarm.res"])
        _assert_rle_i8(self, al[bkdr1313("hand.bin")], (80, 80))
        _assert_rle_i8(self, al[bkdr1313("alarmwidget.bin")], (96, 96))
        al_bg = _assert_rle_i8(self, al[bkdr1313("black.bin")], (384, 180))
        self.assertEqual(al_bg.getpixel((192, 90))[3], 255)


@unittest.skipUnless(
    O65M_BIN.is_file() and GRASSLTE_BIN.is_file(),
    "Real firmware bins not available in this environment",
)
class TestPortOs4WidgetsSportsTimeRealFirmware(unittest.TestCase):
    def test_real_firmware_roundtrip_and_preservation(self) -> None:
        _, o_root, _ = parse_romfs(O65M_BIN.read_bytes(), verify_checksums=False)
        _, g_root, _ = parse_romfs(GRASSLTE_BIN.read_bytes(), verify_checksums=False)

        g_map: Dict[str, bytes] = {}

        def _walk(d: RomfsDir, prefix: str = "") -> None:
            for e in d.entries:
                p = f"{prefix}/{e.name}" if prefix else e.name
                if isinstance(e, RomfsDir):
                    _walk(e, p)
                else:
                    g_map[p] = e.data

        _walk(g_root)

        names = ("sport_record.res", "sports.res", "timer.res", "chronograph.res", "alarm.res")
        o65_res_map = {n: o_root.get_file(n).data for n in names}

        stats: Dict[str, object] = {}
        patched = port_sports_time_widgets(o65_res_map, g_map, dark_safe_sport_light=True, stats=stats)
        packs = stats["packs"]  # type: ignore[index]

        self.assertEqual(packs["sport_record.res"]["sport_icons"], 161)
        self.assertEqual(packs["sport_record.res"]["ported_count"], 167)
        self.assertEqual(packs["sports.res"]["ported_count"], 2)
        self.assertEqual(packs["timer.res"]["ported_count"], 6)
        self.assertEqual(packs["chronograph.res"]["ported_count"], 4)
        self.assertEqual(packs["alarm.res"]["ported_count"], 3)

        # Verify all untouched entries are byte-for-byte identical
        for res_name in names:
            orig_app, orig_entries = parse_egmi_res(o65_res_map[res_name])
            new_app, new_entries = parse_egmi_res(patched[res_name])
            self.assertEqual(orig_app, new_app)
            self.assertEqual(set(orig_entries.keys()), set(new_entries.keys()))
            changed = sum(1 for h in orig_entries if orig_entries[h] != new_entries[h])
            self.assertGreater(changed, 0)

        # Verify exact opaque center on sport_record OS4 cards & bright surface on timer widget_bg
        _, sr = parse_egmi_res(patched["sport_record.res"])
        for k in ("widgets/sprd_widget_bg.bin", "widgets/sprd_record_bg.bin", "widgets/sprd_widget_bg_go.bin", "widgets/sprd_widget_bg_go_rtl.bin"):
            im = _assert_rle_i8(self, sr[bkdr1313(k)], (416, 200))
            self.assertEqual(im.getpixel((208, 100))[3], 255, f"{k} center must be opaque")

        _, tm = parse_egmi_res(patched["timer.res"])
        for k in ("timer_start.bin", "timer_pause.bin", "timer_end.bin"):
            _assert_raw_i8(self, tm[bkdr1313(k)], (48, 48))
        t_bg = _assert_rle_i8(self, tm[bkdr1313("widget_bg.bin")], (416, 200))
        self.assertEqual(t_bg.getpixel((208, 100))[3], 255)
        self.assertGreater(_avg_lum(t_bg), 200.0)

        _, ch = parse_egmi_res(patched["chronograph.res"])
        _assert_rle_i8(self, ch[STOPWACH_PREVIEW_HASH], (384, 180))

        _, sp = parse_egmi_res(patched["sports.res"])
        sp_light = _assert_rle_i8(self, sp[bkdr1313("widgets_preview/widget12_light.bin")], (384, 180))
        self.assertLess(_avg_lum(sp_light), 100.0)

        _, al = parse_egmi_res(patched["alarm.res"])
        _assert_rle_i8(self, al[bkdr1313("hand.bin")], (80, 80))
        _assert_rle_i8(self, al[bkdr1313("alarmwidget.bin")], (96, 96))
        al_bg = _assert_rle_i8(self, al[bkdr1313("black.bin")], (384, 180))
        self.assertEqual(al_bg.getpixel((192, 90))[3], 255)


if __name__ == "__main__":
    unittest.main()
