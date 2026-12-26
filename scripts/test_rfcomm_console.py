#!/usr/bin/env python3
"""Unit tests for scripts/rfcomm_console.py (zero external dependencies)."""

from __future__ import annotations

import os
import socket
import sys
import tempfile
import termios
import threading
import unittest

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)

import rfcomm_console as rc  # noqa: E402


class TestClassifyAndHeuristics(unittest.TestCase):
    def test_classify_nsh_prompt(self) -> None:
        raw = b"\r\nNuttShell (NSH)\r\nnsh> help\r\nBuilt-in Apps:\r\nnsh> "
        kind, hints = rc.classify_response(raw)
        self.assertEqual(kind, "nsh")
        self.assertTrue(any("nsh>" in h for h in hints))

    def test_classify_binary_companion_frame(self) -> None:
        # Simulated MiWear-like binary frame: magic A5 5A + u16 LE payload len + NULs
        payload = b"\x01\x00\x43\x00\x02\x00\x00\x00"
        frame = b"\xa5\x5a" + len(payload).to_bytes(2, "little") + payload
        kind, hints = rc.classify_response(frame)
        self.assertEqual(kind, "binary_companion")
        joined = "\n".join(hints)
        self.assertIn("0xA55A", joined)
        self.assertIn("NUL", joined)
        self.assertIn("u16 LE", joined)
        dump = rc.hexdump(frame)
        self.assertIn("a5 5a", dump)
        self.assertIn("00000000", dump)

    def test_classify_hdlc_binary(self) -> None:
        frame = b"\x7e\x01\x00\x02\xfe\x7e"
        kind, hints = rc.classify_response(frame)
        self.assertEqual(kind, "binary_companion")
        self.assertTrue(any("0x7E" in h for h in hints))

    def test_classify_silent(self) -> None:
        kind, hints = rc.classify_response(b"")
        self.assertEqual(kind, "silent")
        self.assertTrue(hints)

    def test_classify_unknown_text(self) -> None:
        kind, hints = rc.classify_response(b"OK\r\nREADY\r\n")
        self.assertEqual(kind, "unknown_text")
        self.assertTrue(hints)


class TestChunkedWritePacing(unittest.TestCase):
    def test_write_chunked_respects_2048_and_sleeps(self) -> None:
        s1, s2 = socket.socketpair()
        try:
            t1 = rc.SocketTransport(s1)
            sleeps: list[float] = []
            payload = b"A" * 5000

            def reader() -> bytes:
                buf = bytearray()
                while len(buf) < len(payload):
                    chunk = s2.recv(4096)
                    if not chunk:
                        break
                    buf.extend(chunk)
                return bytes(buf)

            received: list[bytes] = []
            th = threading.Thread(target=lambda: received.append(reader()))
            th.start()

            chunks = rc.write_chunked(
                t1,
                payload,
                chunk_size=rc.DEFAULT_CHUNK_SIZE,
                chunk_delay_s=0.025,
                sleep_fn=sleeps.append,
            )
            th.join(timeout=2.0)

            self.assertEqual(chunks, [2048, 2048, 904])
            self.assertEqual(sleeps, [0.025, 0.025])
            self.assertEqual(received[0], payload)
            t1.close()
        finally:
            s2.close()

    def test_write_chunked_empty(self) -> None:
        s1, s2 = socket.socketpair()
        try:
            t1 = rc.SocketTransport(s1)
            self.assertEqual(rc.write_chunked(t1, b""), [])
            t1.close()
        finally:
            s2.close()


class TestProbeOverPtyAndSocketpair(unittest.TestCase):
    def test_probe_nsh_over_pty(self) -> None:
        master_fd, slave_fd = os.openpty()
        saved = rc.configure_raw_serial(master_fd)
        transport = rc.FdTransport(master_fd, close_fd=True, saved_termios=saved)
        stop = threading.Event()

        def responder() -> None:
            while not stop.is_set():
                try:
                    data = os.read(slave_fd, 512)
                except OSError:
                    break
                if not data:
                    break
                if b"uname" in data:
                    os.write(slave_fd, b"NuttX vela 3.110.078 arm\r\nnsh> ")
                elif b"help" in data:
                    os.write(slave_fd, b"help usage:  help [-v] [<cmd>]\r\nnsh> ")
                else:
                    os.write(slave_fd, b"\r\nnsh> ")

        th = threading.Thread(target=responder, daemon=True)
        th.start()
        try:
            result = rc.run_probe(
                transport,
                timeout=1.5,
                chunk_delay_s=0.0,
                settle_read_timeout=0.15,
            )
            self.assertEqual(result.classification, "nsh")
            self.assertIn(b"nsh>", result.raw_bytes)
            report = rc.format_probe_report(result)
            self.assertIn("Classification: nsh", report)
            self.assertIn("Hex + ASCII dump:", report)
        finally:
            stop.set()
            transport.close()
            try:
                os.close(slave_fd)
            except OSError:
                pass
            th.join(timeout=1.0)

    def test_probe_binary_over_socketpair(self) -> None:
        s1, s2 = socket.socketpair()
        transport = rc.SocketTransport(s1)
        frame = b"\xa5\x5a\x06\x00\x43\x00\x00\x00\x01\x02"

        def responder() -> None:
            try:
                data = s2.recv(512)
                if data:
                    s2.sendall(frame)
            except OSError:
                pass

        th = threading.Thread(target=responder, daemon=True)
        th.start()
        try:
            result = rc.run_probe(
                transport,
                timeout=1.0,
                chunk_delay_s=0.0,
                settle_read_timeout=0.1,
            )
            self.assertEqual(result.classification, "binary_companion")
            self.assertEqual(result.raw_bytes, frame)
            report = rc.format_probe_report(result)
            self.assertIn("Classification: binary_companion", report)
            self.assertIn("0xA55A", report)
        finally:
            transport.close()
            s2.close()
            th.join(timeout=1.0)

    def test_probe_timeout_silent_over_pty(self) -> None:
        master_fd, slave_fd = os.openpty()
        rc.configure_raw_serial(slave_fd)
        transport = rc.FdTransport(master_fd, close_fd=True)
        try:
            result = rc.run_probe(
                transport,
                timeout=0.35,
                chunk_delay_s=0.0,
                settle_read_timeout=0.1,
            )
            self.assertEqual(result.classification, "silent")
            self.assertEqual(result.raw_bytes, b"")
        finally:
            transport.close()
            os.close(slave_fd)


class TestShellBridge(unittest.TestCase):
    def test_shell_exit_ctrl_bracket_and_log(self) -> None:
        master_fd, slave_fd = os.openpty()
        transport = rc.FdTransport(master_fd, close_fd=True)
        in_r, in_w = os.pipe()
        out_r, out_w = os.pipe()

        def echo_watch() -> None:
            try:
                data = os.read(slave_fd, 512)
                if data:
                    os.write(slave_fd, b"WATCH:" + data)
            except OSError:
                pass

        th = threading.Thread(target=echo_watch, daemon=True)
        th.start()

        with tempfile.NamedTemporaryFile(delete=False) as tf:
            log_path = tf.name

        try:
            def feed_user() -> None:
                os.write(in_w, b"ping\r")
                # Give watch echo time to arrive and be logged before Ctrl-]
                threading.Event().wait(0.15)
                os.write(in_w, b"\x1d")
                os.close(in_w)

            feeder = threading.Thread(target=feed_user, daemon=True)
            feeder.start()

            with open(log_path, "wb") as log_fh:
                code = rc.run_shell_bridge(
                    transport,
                    in_fd=in_r,
                    out_fd=out_w,
                    log_file=log_fh,
                    chunk_delay_s=0.0,
                    write_banner=False,
                )

            feeder.join(timeout=1.0)
            os.close(out_w)
            out_data = os.read(out_r, 4096)
            with open(log_path, "rb") as log_fh:
                logged = log_fh.read()

            self.assertEqual(code, 0)
            self.assertIn(b"WATCH:ping\r", out_data)
            self.assertIn(b"WATCH:ping\r", logged)
        finally:
            for fd in (in_r, out_r, slave_fd):
                try:
                    os.close(fd)
                except OSError:
                    pass
            transport.close()
            if os.path.exists(log_path):
                os.unlink(log_path)
            th.join(timeout=1.0)


class TestRawSerialAndCliParsing(unittest.TestCase):
    def test_configure_raw_serial_disables_echo_and_restores(self) -> None:
        master_fd, slave_fd = os.openpty()
        try:
            orig = termios.tcgetattr(slave_fd)
            saved = rc.configure_raw_serial(slave_fd, baud=115200)
            self.assertIsNotNone(saved)
            raw = termios.tcgetattr(slave_fd)
            self.assertEqual(raw[3] & termios.ECHO, 0)
            self.assertEqual(raw[3] & termios.ICANON, 0)
            t = rc.FdTransport(slave_fd, close_fd=False, saved_termios=saved)
            t.close()
            restored = termios.tcgetattr(slave_fd)
            self.assertEqual(restored[3] & termios.ECHO, orig[3] & termios.ECHO)
            os.close(slave_fd)
        finally:
            os.close(master_fd)

    def test_cli_parse_serial_probe(self) -> None:
        parser = rc.build_parser()
        args = parser.parse_args(["--serial", "/dev/rfcomm0", "probe", "--timeout", "3.5"])
        self.assertEqual(args.serial, "/dev/rfcomm0")
        self.assertIsNone(args.bt_addr)
        self.assertEqual(args.channel, rc.DEFAULT_RFCOMM_CHANNEL)
        self.assertEqual(args.mode, "probe")
        self.assertEqual(args.timeout, 3.5)

    def test_cli_parse_bt_addr_shell(self) -> None:
        parser = rc.build_parser()
        args = parser.parse_args(
            [
                "--bt-addr",
                "aa:bb:cc:dd:ee:ff",
                "--channel",
                "5",
                "shell",
                "--log",
                "/tmp/out.log",
            ]
        )
        self.assertEqual(args.bt_addr, "aa:bb:cc:dd:ee:ff")
        self.assertEqual(args.channel, 5)
        self.assertEqual(args.mode, "shell")
        self.assertEqual(args.log, "/tmp/out.log")
        self.assertEqual(rc.validate_bt_addr(args.bt_addr), "AA:BB:CC:DD:EE:FF")

    def test_cli_rejects_invalid_bt_addr_and_oversized_chunk(self) -> None:
        with self.assertRaises(ValueError):
            rc.validate_bt_addr("not-a-mac")
        with self.assertRaises(SystemExit):
            rc.main(["--serial", "/dev/null", "--chunk-size", "4096", "probe"])

    def test_cli_mutually_exclusive_connection(self) -> None:
        parser = rc.build_parser()
        with self.assertRaises(SystemExit):
            parser.parse_args(
                ["--serial", "/dev/rfcomm0", "--bt-addr", "AA:BB:CC:DD:EE:FF", "probe"]
            )


if __name__ == "__main__":
    unittest.main()
