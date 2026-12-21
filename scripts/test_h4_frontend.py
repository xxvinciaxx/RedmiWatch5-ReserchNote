"""Native motion math, generated assets, and resource-only SpO2 migration."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from scripts import build_vmot_demos, port_q65_assets as q65
from scripts.svg2vmot import encode_vmot, parse_svg_path_to_cubics

ROOT = Path(__file__).resolve().parents[1]
MOTION = ROOT / "canopus/modules/o65m-core-o65m"


class TestMotion(unittest.TestCase):
    def test_generated_demos_and_sdk(self):
        self.assertEqual(build_vmot_demos.OUTPUT, MOTION / "vmot_demos.h")
        self.assertEqual(build_vmot_demos.OUTPUT.read_text(), build_vmot_demos.render_header())
        for header in ("o65m_motion_vg.h", "o65m_frosted_glass.h", "o65m_vg_lite.h"):
            self.assertEqual((MOTION / header).read_bytes(),
                             (ROOT / "canopus/templates" / header).read_bytes())
        self.assertEqual((MOTION / "o65m_frosted_glass.h").read_bytes(),
                         (MOTION.parent / "frosted-glass-o65m/o65m_frosted_glass.h").read_bytes())

    def test_reject_truncated_or_unrepresentable_shapes(self):
        for d in ("M0 0 A2 2 0 0 0 4 4", "M1 1 L2", "M1 1 L2 2 M3 3 L4 4", "M1 1 L2 1e999"):
            with self.assertRaises(ValueError):
                parse_svg_path_to_cubics(d)
        shape = parse_svg_path_to_cubics("M0 0 L1 1")
        for frames in ([shape] * 9, [shape * 18], [parse_svg_path_to_cubics("M0 0 L2048 0")]):
            with self.assertRaises(ValueError):
                encode_vmot(frames)
        self.assertEqual(encode_vmot([shape * 17] * 8)[5], 8)

    def test_cli_intermediate_frames(self):
        with tempfile.TemporaryDirectory() as d:
            out = Path(d) / "icon.vmot"
            via = Path(d) / "middle.svg"
            via.write_text('<svg><path d="M2 2 H5 V5 Z"/></svg>')
            subprocess.run([sys.executable, str(ROOT / "scripts/svg2vmot.py"),
                            "--from-d", "M0 0 H3 V3 Z", "--via-d", "M1 1 H4 V4 Z",
                            "--via", str(via), "--to-d", "M3 3 H6 V6 Z", "--even-odd",
                            "--out", str(out)], check=True, capture_output=True)
            blob = out.read_bytes()
            self.assertEqual((blob[5], blob[10]), (4, 1))

    def test_device_math_on_host(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / "check"
            subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra",
                            "-Werror", "-Wno-unused-function", "-I", str(MOTION),
                            str(ROOT / "scripts/test_motion_native.c"), "-lm", "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


class TestBreathing(unittest.TestCase):
    def test_crop_and_dedup(self):
        from scripts import egmi_res_tool as res
        header = struct.pack("<BBHHHHH", 25, 10, 0, 4, 4, 5, 0)
        raw = header + bytes(1024) + bytes(range(20))
        frame = res._crop_lvgl_v9_i8_rle_center(raw, 2, 2)
        self.assertEqual(res.lv_rle_decompress(frame[24:])[1024:], bytes([6, 7, 11, 12, 0]))
        self.assertEqual(res._crop_lvgl_v9_i8_rle_center(frame, 2, 2), frame)
        for broken in (frame[:-1], raw[:-1], header[:6]):
            with self.assertRaises(ValueError):
                res._crop_lvgl_v9_i8_rle_center(broken, 2, 2)
        entries = {2: frame, 1: raw, 3: frame}
        original = res.build_egmi_res(101, entries)
        self.assertEqual(len(original), 16 + 3 * 12 + 2 * len(frame) + len(raw))
        self.assertEqual(res.parse_egmi_res(original), (101, entries))
        pack = res.build_egmi_res(101, entries, deduplicate=True)
        self.assertEqual(len(pack), 16 + 3 * 12 + len(frame) + len(raw))
        self.assertEqual(res.parse_egmi_res(pack), (101, entries))


class TestOxygen(unittest.TestCase):
    def test_cycle(self):
        frames = [q65.spo2_frame_index(i) for i in range(1, 27)]
        self.assertEqual(frames[0], 0)
        self.assertEqual({b - a for a, b in zip(frames, frames[1:] + [50])}, {1, 2})
        for slot in (0, 27):
            with self.assertRaises(ValueError):
                q65.spo2_frame_index(slot)

    def test_complete_or_unchanged(self):
        def asset(size):
            w, h = size
            return q65.encode_lvgl_v9_i8_body_native(w, h, w, bytes(1024 + w*h), True)

        try:
            import PIL  # noqa: F401
        except ImportError:
            self.skipTest("Pillow required for resource conversion")
        old = {q65.bkdr1313("oxygen_remind_icon.bin"): asset((80, 80)),
               q65.bkdr1313("oxygen_remind_bigicon.bin"): asset((160, 160))}
        src = {"health/spo2/icon/spo2_icon_80.bin": asset((72, 72)),
               "health/spo2/icon/spo2_icon_192.bin": asset((200, 200))}
        ring, wave = asset((240, 240)), asset((432, 200))
        for i in range(1, 27):
            old[q65.bkdr1313(f"measure{i}.bin")] = ring
            src[f"health/spo2/measure/oxygan_measure{q65.spo2_frame_index(i)}.bin"] = wave
        staged = q65.port_spo2_assets(src, old)
        self.assertEqual(staged.keys(), old.keys())
        self.assertEqual(len(staged), 28)
        for key, data in staged.items():
            w, h, _, flags = q65.decode_lvgl_v9_i8_any(data)
            self.assertEqual(flags, q65.LV_IMAGE_FLAGS_COMPRESSED)
            if key in (q65.bkdr1313("oxygen_remind_icon.bin"), q65.bkdr1313("oxygen_remind_bigicon.bin")):
                self.assertEqual(data[:12], old[key][:12])
            else:
                self.assertEqual((w, h), (432, 200))
        del src["health/spo2/measure/oxygan_measure0.bin"]
        self.assertEqual(q65.port_spo2_assets(src, old), {})
        self.assertIs(old[q65.bkdr1313("measure1.bin")], ring)


class TestFullQ65Porting(unittest.TestCase):
    def _asset(self, size):
        w, h = size
        return q65.encode_lvgl_v9_i8_body_native(w, h, w, bytes(1024 + w * h), True)

    def test_phase_frame_index_bounds_and_monotonicity(self):
        hr = [q65.phase_frame_index(i, 22, 15, src_base=1) for i in range(1, 23)]
        self.assertEqual(hr[0], 1)
        self.assertEqual(hr[-1], 15)
        self.assertEqual(hr, sorted(hr))

        stress = [q65.phase_frame_index(i, 30, 25, src_base=1) for i in range(1, 31)]
        self.assertEqual(stress[0], 1)
        self.assertEqual(stress[-1], 25)
        self.assertEqual(stress, sorted(stress))

        drain = [q65.phase_frame_index(i, 249, 154, src_base=1) for i in range(1, 250)]
        self.assertEqual(drain[0], 1)
        self.assertEqual(drain[-1], 154)
        self.assertEqual(drain, sorted(drain))

    def test_heartrate_and_pressure_anim_ports(self):
        try:
            import PIL  # noqa: F401
        except ImportError:
            self.skipTest("Pillow required for resource conversion")

        hr_old = {q65.bkdr1313(f"hr_L_anim_{i}.bin"): self._asset((240, 240)) for i in range(1, 23)}
        hr_src = {f"health/heartrate/icon/hr_L_anim_{i}.bin": self._asset((368, 240)) for i in range(1, 16)}
        hr_staged = q65.port_heartrate_anim(hr_src, hr_old)
        self.assertEqual(len(hr_staged), 22)
        for k, v in hr_staged.items():
            w, h, _, flags = q65.decode_lvgl_v9_i8_any(v)
            self.assertEqual((w, h, flags), (368, 240, q65.LV_IMAGE_FLAGS_COMPRESSED))

        pr_old = {q65.bkdr1313(f"measure{i}.bin"): self._asset((240, 240)) for i in range(1, 31)}
        pr_src = {f"health/stress/nodata/measure_star{i}.bin": self._asset((280, 280)) for i in range(1, 26)}
        pr_staged = q65.port_pressure_anim(pr_src, pr_old)
        self.assertEqual(len(pr_staged), 30)
        for k, v in pr_staged.items():
            w, h, _, flags = q65.decode_lvgl_v9_i8_any(v)
            self.assertEqual((w, h, flags), (280, 280, q65.LV_IMAGE_FLAGS_COMPRESSED))

    def test_frontend_audit_skip_list_and_anim_crop_boxes(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("Pillow required for resource conversion")

        for bad in (
            ("settings.res", "battery.bin"),
            ("control_center.res", "add.bin"),
            ("common.res", "instruction.bin"),
            ("recorder.res", "main.bin"),
            ("recorder.res", "mark.bin"),
            ("womenhealth.res", "left_icon.bin"),
            ("womenhealth.res", "right_icon.bin"),
            ("watchface.res", "rect_edit_box.bin"),
            ("sport_record.res", "dashed_line.bin"),
            ("sport_reminder.res", "target_flag.bin"),
            ("activities.res", "calories.bin"),
        ):
            self.assertIn(bad, q65.DIFF_DIM_SKIP)
            self.assertNotIn(bad, q65.DIFF_DIM_ALLOW)

        q_img = Image.new("RGBA", (432, 514), (0, 0, 0, 255))
        for y in range(100, 380):
            for x in range(80, 380):
                q_img.putpixel((x, y), (0, 180, 255, 255))
        q_pay = q65.encode_lvgl_v9_i8(q_img, compress=True)
        o_pay = self._asset((240, 208))
        out_pay = q65.transcode_q65_to_o65m_entry(
            q_pay, o_pay, bg_rgba=(0, 0, 0, 255), crop_box=q65.Q65_DRAIN_CROP_BOX
        )
        self.assertIsNotNone(out_pay)
        rw, rh, _, _ = q65.decode_lvgl_v9_i8_any(out_pay)
        self.assertEqual((rw, rh), (240, 208))

        # Keep-Screen-On (bright_*_OS2.bin) must NOT be mapped to Raise-to-Wake (raise_bright_*.bin)
        renamed_pairs = {(r, e) for r, e, _ in q65.Q65_RENAMED_APP_ASSETS}
        self.assertNotIn(("control_center.res", "bright_close_OS2.bin"), renamed_pairs)
        self.assertNotIn(("control_center.res", "bright_open_OS2.bin"), renamed_pairs)
        self.assertIn(
            ("control_center.res", "raise_close.bin", "app/control_center/icon/raise_bright_close.bin"),
            q65.Q65_RENAMED_APP_ASSETS,
        )

    def test_control_center_grasslte_airmode_upgrade(self):
        try:
            from PIL import Image, ImageDraw
        except ImportError:
            self.skipTest("Pillow required for resource conversion")

        # Synthetic q65 raise_bright_{close,open}.bin 128x128 references
        q_close = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
        ImageDraw.Draw(q_close).ellipse((2, 2, 125, 125), fill=(48, 50, 56, 235))
        q_open = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
        ImageDraw.Draw(q_open).ellipse((2, 2, 125, 125), fill=(232, 235, 243, 255))
        ImageDraw.Draw(q_open).rectangle((48, 48, 80, 80), fill=(71, 136, 255, 255))
        q_files = {
            "app/control_center/icon/raise_bright_close.bin": q65.encode_lvgl_v9_i8(q_close, compress=True),
            "app/control_center/icon/raise_bright_open.bin": q65.encode_lvgl_v9_i8(q_open, compress=True),
        }

        # Synthetic grasslte 116x116 ice-white + blue swept-wing jet + 30x36 bar icon
        g_open = Image.new("RGBA", (116, 116), (0, 0, 0, 0))
        ImageDraw.Draw(g_open).ellipse((2, 2, 113, 113), fill=(241, 241, 241, 255))
        ImageDraw.Draw(g_open).polygon([(58, 30), (80, 74), (58, 66), (36, 74)], fill=(71, 136, 255, 255))
        g_bar = Image.new("RGBA", (30, 36), (0, 0, 0, 0))
        ImageDraw.Draw(g_bar).polygon([(15, 2), (26, 28), (15, 22), (4, 28)], fill=(71, 136, 255, 255))
        grasslte_air = {
            "control_center/icon/air_mode_open.bin": q65.encode_lvgl_v9_i8(g_open, compress=True),
            "control_center/bar/air.bin": q65.encode_lvgl_v9_i8(g_bar, compress=True),
        }

        entries = {
            q65.bkdr1313("air_mode_close.bin"): self._asset((128, 128)),
            q65.bkdr1313("air_mode_open.bin"): self._asset((128, 128)),
            q65.bkdr1313("air_mode_forbid.bin"): self._asset((128, 128)),
            q65.bkdr1313("air_mode_conn.bin"): self._asset((48, 48)),
        }
        staged = q65.port_control_center_os4_tiles(q_files, entries, grasslte_air=grasslte_air)
        self.assertEqual(set(staged.keys()), set(entries.keys()))
        for name, expected_size in (
            ("air_mode_close.bin", (128, 128)),
            ("air_mode_open.bin", (128, 128)),
            ("air_mode_forbid.bin", (128, 128)),
            ("air_mode_conn.bin", (48, 48)),
        ):
            w, h, _, flags = q65.decode_lvgl_v9_i8_any(staged[q65.bkdr1313(name)])
            self.assertEqual((w, h, flags), (*expected_size, q65.LV_IMAGE_FLAGS_COMPRESSED))
        open_img = q65.decode_lvgl_v9_i8_to_pil(staged[q65.bkdr1313("air_mode_open.bin")])
        # Center of swept-wing jet must be HyperOS 4 blue, while upper-circle background stays ice-white
        cr, cg, cb, ca = open_img.getpixel((64, 60))
        self.assertGreater(cb - cr, 100)
        self.assertEqual(ca, 255)
        br, bg, bb, ba = open_img.getpixel((64, 15))
        self.assertGreater(br, 210)
        self.assertEqual(ba, 255)
