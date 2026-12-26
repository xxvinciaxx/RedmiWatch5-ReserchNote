"""Unit tests for pure-Python LVGL v9 / EGMI LZ4->RLE transcoder, watchface porting, and q65 RPK ceiling."""
from __future__ import annotations

import io
import json
import struct
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import egmi_res_tool as ert
import patch_quickapp_romfs as pqr
import port_q65_assets as pq


def _lz4_encode_literals_only(raw: bytes) -> bytes:
    """Minimal pure-Python LZ4 literal-only block encoder for unit tests."""
    out = bytearray()
    n = len(raw)
    if n < 15:
        out.append(n << 4)
    else:
        out.append(15 << 4)
        rem = n - 15
        while rem >= 255:
            out.append(255)
            rem -= 255
        out.append(rem)
    out.extend(raw)
    return bytes(out)


def _lz4_encode_with_match(literals: bytes, offset: int, match_len: int, tail: bytes = b"") -> bytes:
    """Encode a single LZ4 sequence (literals + back-reference match) plus optional literal tail."""
    assert match_len >= 4
    out = bytearray()
    lit_len = len(literals)
    m_enc = match_len - 4
    tok_lit = min(lit_len, 15)
    tok_m = min(m_enc, 15)
    out.append((tok_lit << 4) | tok_m)
    if lit_len >= 15:
        rem = lit_len - 15
        while rem >= 255:
            out.append(255)
            rem -= 255
        out.append(rem)
    out.extend(literals)
    out.extend(struct.pack("<H", offset))
    if m_enc >= 15:
        rem = m_enc - 15
        while rem >= 255:
            out.append(255)
            rem -= 255
        out.append(rem)
    if tail:
        out.extend(_lz4_encode_literals_only(tail))
    return bytes(out)


def _pack_lvgl_v9_lz4(
    cf: int,
    w: int,
    h: int,
    stride: int,
    raw_body: bytes,
    *,
    lz4_payload: bytes | None = None,
    reserved: int = 0,
    method_upper: int = 0,
) -> bytes:
    comp = lz4_payload if lz4_payload is not None else _lz4_encode_literals_only(raw_body)
    hdr = struct.pack(
        "<BBHHHHH",
        ert.LVGL_V9_MAGIC,
        cf,
        ert.LV_IMAGE_FLAGS_COMPRESSED,
        w,
        h,
        stride,
        reserved,
    )
    method_word = (method_upper & ~0xF) | pq.LV_IMAGE_COMPRESS_LZ4
    comp_hdr = struct.pack("<III", method_word, len(comp), len(raw_body))
    return hdr + comp_hdr + comp


def _make_rpk(pkg: str, version_name: str, version_code: int, payload: bytes = b"x") -> bytes:
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", compression=zipfile.ZIP_STORED) as zf:
        zf.writestr(
            "manifest.json",
            json.dumps(
                {
                    "package": pkg,
                    "name": pkg.split(".")[-1],
                    "versionName": version_name,
                    "versionCode": version_code,
                }
            ),
        )
        zf.writestr("app.bin", payload)
    return buf.getvalue()


def _make_quickapp_romfs(entries: list[tuple[str, str, bytes, str, int]]) -> bytes:
    root = pqr.RomfsDir(name="", entries=[])
    app_list = []
    for pkg, fname, rpk_bytes, ver_name, ver_code in entries:
        root.set_file(fname, rpk_bytes, executable=False)
        app_list.append(
            {
                "package": pkg,
                "fileName": fname,
                "size": len(rpk_bytes),
                "versionName": ver_name,
                "versionCode": ver_code,
                "md5": "0" * 32,
            }
        )
    info = {"appList": app_list}
    root.set_file("rpk_info.json", (json.dumps(info, indent=2) + "\n").encode("utf-8"), executable=True)
    return pqr.build_romfs("quickapp", root, data_align=pqr.DATA_ALIGN, pad_align=pqr.IMAGE_PAD_ALIGN)


class TestLz4BlockDecompress(unittest.TestCase):
    def test_empty_and_literal_only(self):
        self.assertEqual(pq.lz4_block_decompress(b"", 0), b"")

        short = b"hello world"
        self.assertEqual(pq.lz4_block_decompress(_lz4_encode_literals_only(short), len(short)), short)

        long_lit = bytes(range(256)) + b"ABCDEFGH" * 20
        self.assertEqual(pq.lz4_block_decompress(_lz4_encode_literals_only(long_lit), len(long_lit)), long_lit)

    def test_overlapping_back_references_and_long_match(self):
        # offset=1 repeating fill
        comp_rle1 = _lz4_encode_with_match(b"A", offset=1, match_len=300, tail=b"Z")
        self.assertEqual(pq.lz4_block_decompress(comp_rle1, 302), b"A" * 301 + b"Z")

        # offset=2 alternating pattern fill
        comp_rle2 = _lz4_encode_with_match(b"XY", offset=2, match_len=10)
        self.assertEqual(pq.lz4_block_decompress(comp_rle2, 12), b"XY" * 6)

        # offset=3 triad fill
        comp_rle3 = _lz4_encode_with_match(b"123", offset=3, match_len=9)
        self.assertEqual(pq.lz4_block_decompress(comp_rle3, 12), b"123" * 4)

    def test_corrupt_lz4_rejected(self):
        with self.assertRaises(ValueError):
            pq.lz4_block_decompress(b"", -1)
        # Truncated extended literal length (stops at 255)
        with self.assertRaises(ValueError):
            pq.lz4_block_decompress(bytes([0xF0, 255]), 300)
        # Truncated literal bytes
        with self.assertRaises(ValueError):
            pq.lz4_block_decompress(bytes([0x50, 1, 2]), 5)
        # Truncated match offset (only 1 byte left)
        with self.assertRaises(ValueError):
            pq.lz4_block_decompress(bytes([0x10, 0x41, 0x01]), 5)
        # Zero offset
        with self.assertRaises(ValueError):
            pq.lz4_block_decompress(bytes([0x10, 0x41, 0x00, 0x00]), 5)
        # Offset beyond output buffer
        with self.assertRaises(ValueError):
            pq.lz4_block_decompress(bytes([0x10, 0x41, 0x02, 0x00]), 5)
        # Truncated extended match length
        with self.assertRaises(ValueError):
            pq.lz4_block_decompress(bytes([0x1F, 0x41, 0x01, 0x00, 255]), 300)
        # Exceeds expected_len (bomb protection)
        with self.assertRaises(ValueError):
            pq.lz4_block_decompress(_lz4_encode_with_match(b"A", offset=1, match_len=50), 10)
        # Short final output
        with self.assertRaises(ValueError):
            pq.lz4_block_decompress(_lz4_encode_literals_only(b"abc"), 10)


class TestLvglV9RleAndTranscoder(unittest.TestCase):
    def test_rle_block_codec_round_trip(self):
        for blk_size in (1, 2, 3, 4):
            pat_a = bytes((i + blk_size) % 256 for i in range(blk_size))
            pat_b = bytes((i * 17 + 3) % 256 for i in range(blk_size))
            raw = pat_a * 200 + pat_b + pat_a + bytes(range(blk_size * 15))
            comp = pq.lv_rle_compress_blocks(raw, blk_size=blk_size)
            decomp = pq.lv_rle_decompress_blocks(comp, blk_size=blk_size)
            self.assertEqual(decomp, raw)

    def test_rle_block_corrupt_rejected(self):
        with self.assertRaises(ValueError):
            pq.lv_rle_compress_blocks(b"abc", blk_size=2)
        with self.assertRaises(ValueError):
            pq.lv_rle_decompress_blocks(bytes([0x00, 0xAA]), blk_size=1)
        with self.assertRaises(ValueError):
            pq.lv_rle_decompress_blocks(bytes([0x83, 0x01, 0x02]), blk_size=1)
        with self.assertRaises(ValueError):
            pq.lv_rle_decompress_blocks(bytes([0x02, 0xAA]), blk_size=2)

    def test_transcode_argb8888_rgb565_rgb565a8_i8_pixel_exact(self):
        cases = [
            # (cf, w, h, stride, body)
            (
                pq.LV_COLOR_FORMAT_ARGB8888,
                4,
                3,
                16,
                (b"\x10\x20\x30\xFF" * 6) + (b"\xAA\xBB\xCC\x80" * 6),
            ),
            (
                pq.LV_COLOR_FORMAT_RGB565,
                5,
                4,
                12,  # padded stride > w * 2
                bytes((i * 7) % 256 for i in range(12 * 4)),
            ),
            (
                pq.LV_COLOR_FORMAT_RGB565A8,
                4,
                4,
                8,
                (b"\x1F\x00" * 16) + bytes(range(16)),
            ),
            (
                ert.LV_COLOR_FORMAT_I8,
                4,
                4,
                4,
                b"\x00\x00\xFF\xFF" * 256 + bytes([0, 1, 2, 3]) * 4 + b"\x00",  # Xiaomi trailing zero
            ),
        ]
        for cf, w, h, stride, raw_body in cases:
            lz4_img = _pack_lvgl_v9_lz4(cf, w, h, stride, raw_body, reserved=0x1234, method_upper=0xABC0)
            rle_img = pq.transcode_lvgl_v9_lz4_to_rle(lz4_img, verify_roundtrip=True)

            magic, rcf, rflags, rw, rh, rstride, rres = struct.unpack_from("<BBHHHHH", rle_img, 0)
            self.assertEqual((magic, rcf, rflags, rw, rh, rstride, rres), (ert.LVGL_V9_MAGIC, cf, ert.LV_IMAGE_FLAGS_COMPRESSED, w, h, stride, 0x1234))

            method_word, comp_sz, decomp_sz = struct.unpack_from("<III", rle_img, 12)
            self.assertEqual(method_word & 0xF, ert.LV_IMAGE_COMPRESS_RLE)
            self.assertEqual(method_word & ~0xF, 0xABC0)
            self.assertEqual(decomp_sz, len(raw_body))
            self.assertEqual(24 + comp_sz, len(rle_img))

            blk = pq.lvgl_v9_rle_blk_size(cf)
            if len(raw_body) % blk != 0:
                blk = 1
            decoded = pq.lv_rle_decompress_blocks(rle_img[24 : 24 + comp_sz], blk_size=blk)
            self.assertEqual(decoded, raw_body)

    def test_transcode_passthrough_and_errors(self):
        # Uncompressed passthrough
        raw_hdr = struct.pack("<BBHHHHH", ert.LVGL_V9_MAGIC, pq.LV_COLOR_FORMAT_RGB565, 0, 2, 2, 4, 0)
        raw_img = raw_hdr + b"\x00" * 8
        self.assertEqual(pq.transcode_lvgl_v9_lz4_to_rle(raw_img), raw_img)

        # Already RLE passthrough
        rle_comp = pq.lv_rle_compress_blocks(b"\x00" * 8, blk_size=2)
        rle_hdr = struct.pack("<BBHHHHHIII", ert.LVGL_V9_MAGIC, pq.LV_COLOR_FORMAT_RGB565, ert.LV_IMAGE_FLAGS_COMPRESSED, 2, 2, 4, 0, ert.LV_IMAGE_COMPRESS_RLE, len(rle_comp), 8)
        self.assertEqual(pq.transcode_lvgl_v9_lz4_to_rle(rle_hdr + rle_comp), rle_hdr + rle_comp)

        # Invalid magic
        with self.assertRaises(ValueError):
            pq.transcode_lvgl_v9_lz4_to_rle(b"\x99" * 24)
        # Unsupported compression method
        bad_method = struct.pack("<BBHHHHHIII", ert.LVGL_V9_MAGIC, pq.LV_COLOR_FORMAT_RGB565, ert.LV_IMAGE_FLAGS_COMPRESSED, 2, 2, 4, 0, 9, 4, 8) + b"\x00" * 4
        with self.assertRaises(ValueError):
            pq.transcode_lvgl_v9_lz4_to_rle(bad_method)
        # Decompressed body too short for header dims
        too_short = _pack_lvgl_v9_lz4(pq.LV_COLOR_FORMAT_ARGB8888, 4, 4, 16, b"\x00" * 8)
        with self.assertRaises(ValueError):
            pq.transcode_lvgl_v9_lz4_to_rle(too_short)

    def test_egmi_container_lz4_to_rle(self):
        raw_body = (b"\xAA\xBB\xCC\xFF" * 16)
        lz4_entry = _pack_lvgl_v9_lz4(pq.LV_COLOR_FORMAT_ARGB8888, 4, 4, 16, raw_body)
        uncomp_entry = struct.pack("<BBHHHHH", ert.LVGL_V9_MAGIC, pq.LV_COLOR_FORMAT_RGB565, 0, 2, 2, 4, 0) + b"\x11" * 8
        other_entry = b"NOT_LVGL"
        src_res = ert.build_egmi_res(0x12345678, {1: lz4_entry, 2: uncomp_entry, 3: other_entry})

        out_res, stats = pq.transcode_egmi_lz4_to_rle(src_res)
        self.assertEqual(stats["transcoded"], 1)
        self.assertEqual(stats["uncompressed"], 1)
        self.assertEqual(stats["other"], 1)

        app_hash, out_entries = ert.parse_egmi_res(out_res)
        self.assertEqual(app_hash, 0x12345678)
        method_word = struct.unpack_from("<I", out_entries[1], 12)[0]
        self.assertEqual(method_word & 0xF, ert.LV_IMAGE_COMPRESS_RLE)
        self.assertEqual(out_entries[2], uncomp_entry)
        self.assertEqual(out_entries[3], other_entry)


class TestWatchfaceAndRpkPorting(unittest.TestCase):
    def test_port_watchfaces_directory_and_budgets(self):
        # Create a compressible ARGB8888 LZ4 image that fits in-place after RLE encoding
        solid_body = b"\x11\x22\x33\xFF" * 64  # 256 bytes -> very short RLE (4*64=12 bytes or so)
        lz4_solid = _pack_lvgl_v9_lz4(
            pq.LV_COLOR_FORMAT_ARGB8888,
            8,
            8,
            32,
            solid_body,
            lz4_payload=_lz4_encode_literals_only(solid_body),  # deliberately uncompressed LZ4 slot
        )
        egmi_wf = ert.build_egmi_res(0xCAFEBABE, {ert.bkdr1313("bg.bin"): lz4_solid})
        blob_wf = pq.Q65_WATCHFACE_MAGIC + b"\x00" * 16 + lz4_solid + b"\xDE\xAD\xBE\xEF"

        q_files = {
            "watchface/wf_main/resource.bin": blob_wf,
            "watchface/aod/wf_aod/resource.bin": egmi_wf,
        }
        with tempfile.TemporaryDirectory() as tmp:
            out_dir = Path(tmp) / "wf_out"
            report = pq.port_watchfaces(
                q_files,
                out_dir,
                max_watchface_size=128,  # force blob_wf over budget
                max_total_size=1024,
            )
            self.assertEqual(len(report["watchfaces"]), 2)
            self.assertEqual(report["total_transcoded"], 2)
            self.assertTrue(report["total_within_budget"])
            self.assertIn("wf_main.bin", report["over_budget"])
            self.assertTrue((out_dir / "watchface_port_manifest.json").is_file())

            # Verify embedded image inside blob_wf was transcoded in-place to method=1
            ported_blob = (out_dir / "wf_main.bin").read_bytes()
            self.assertEqual(len(ported_blob), len(blob_wf))
            self.assertEqual(ported_blob[-4:], b"\xDE\xAD\xBE\xEF")
            self.assertEqual(struct.unpack_from("<I", ported_blob, 20 + 12)[0] & 0xF, ert.LV_IMAGE_COMPRESS_RLE)

    def test_port_q65_rpks_updates_and_enforces_ceiling(self):
        old_wechat = _make_rpk("com.tencent.wechat.watch", "1.0.0", 10, b"old_wx")
        old_smarthome = _make_rpk("com.xiaomi.smarthome", "1.0.0", 10, b"old_sh")
        new_wechat = _make_rpk("com.tencent.wechat.watch", "2.0.0", 20, b"new_wx_payload")
        new_bcz = _make_rpk("com.bcz.watch", "3.1.0", 31, b"new_bcz")
        unrelated = _make_rpk("com.random.unrelated", "1.0.0", 1, b"skip_me")

        o_romfs = _make_quickapp_romfs(
            [
                ("com.tencent.wechat.watch", "wechat.rpk", old_wechat, "1.0.0", 10),
                ("com.xiaomi.smarthome", "smarthome.rpk", old_smarthome, "1.0.0", 10),
            ]
        )
        q_files = {
            "quickapp/wechat.rpk": new_wechat,
            "quickapp/baicizhan.rpk": new_bcz,
            "quickapp/unrelated.rpk": unrelated,
        }
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            o_path = tdir / "vela_quickapp.bin"
            out_path = tdir / "out_quickapp.bin"
            o_path.write_bytes(o_romfs)

            res = pq.port_q65_rpks(q_files, o_path, out_path, max_size=pqr.STOCK_QUICKAPP_MAX_SIZE)
            self.assertEqual(len(res["updated"]), 2)
            self.assertIn("unrelated.rpk", res["skipped_unmatched"])
            self.assertLessEqual(res["size"], pqr.STOCK_QUICKAPP_MAX_SIZE)

            _, root, _ = pqr.parse_romfs(out_path.read_bytes(), verify_checksums=True)
            info = pqr.load_rpk_info(root)
            by_pkg = {e["package"]: e for e in info["appList"]}
            self.assertEqual(by_pkg["com.tencent.wechat.watch"]["versionName"], "2.0.0")
            self.assertEqual(by_pkg["com.bcz.watch"]["versionCode"], 31)
            self.assertNotIn("com.random.unrelated", by_pkg)

            # Enforce strict ceiling rejection
            with self.assertRaises(ValueError):
                pq.port_q65_rpks(q_files, o_path, tdir / "fail.bin", max_size=1024)


if __name__ == "__main__":
    unittest.main()
