"""Native motion math, generated assets, and resource-only SpO2 migration."""
import os
from pathlib import Path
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
