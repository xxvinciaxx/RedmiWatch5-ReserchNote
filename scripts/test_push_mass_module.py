#!/usr/bin/env python3
"""Unit and end-to-end tests for scripts/push_mass_module.py."""

from __future__ import annotations

import base64
import hashlib
import io
import json
from pathlib import Path
import re
import sys
import tempfile
import threading
import time
import unittest
from contextlib import redirect_stderr, redirect_stdout

SCRIPTS_DIR = Path(__file__).resolve().parent
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import pack_mass_module as pmm  # noqa: E402
import push_mass_module as push  # noqa: E402


def _make_module_dir(root: Path, mod_id: str = "demo_mod") -> Path:
    mod_dir = root / mod_id
    mod_dir.mkdir(parents=True, exist_ok=True)
    (mod_dir / "module.elf").write_bytes(b"\x7fELF" + b"\x11" * 124)
    (mod_dir / f"{pmm.DEFAULT_TARGET_ID}.cmi").write_bytes(b"CMI2" + b"\x22" * 60)
    (mod_dir / "icon.bin").write_bytes(b"\x19" + b"\x33" * 31)
    return mod_dir


class _FakeRfcommStream:
    """In-memory fake serial/RFCOMM stream emulating NuttX nsh commands."""

    def __init__(self, *, status_json: str, corrupt_sha: bool = False) -> None:
        self._buf = bytearray()
        self._out = bytearray()
        self.files: dict[str, bytes] = {}
        self.commands: list[str] = []
        self._status_json = status_json
        self._corrupt_sha = corrupt_sha

    def fileno(self) -> int:
        return -1

    def write_all(self, data: bytes) -> int:
        self._buf.extend(data)
        while b"\n" in self._buf:
            raw_line, _, rest = self._buf.partition(b"\n")
            self._buf = bytearray(rest)
            line = raw_line.decode("utf-8").strip()
            if not line:
                continue
            self.commands.append(line)
            self._handle_line(line)
        return len(data)

    def _handle_line(self, line: str) -> None:
        m_b64 = re.match(r"^printf '%s' '([^']*)' \| base64 -d (>>|>) (\S+)$", line)
        if m_b64:
            chunk = base64.b64decode(m_b64.group(1))
            op, path = m_b64.group(2), m_b64.group(3)
            if op == ">>":
                self.files[path] = self.files.get(path, b"") + chunk
            else:
                self.files[path] = chunk
            self._out.extend(b"nsh> ")
            return
        if line.startswith("rm -f "):
            self.files.pop(line[len("rm -f ") :].strip(), None)
            self._out.extend(b"nsh> ")
            return
        if line.startswith("mkdir -p "):
            self._out.extend(b"nsh> ")
            return
        if line.startswith("sha256sum "):
            path = line[len("sha256sum ") :].strip()
            data = self.files.get(path, b"")
            digest = "0" * 64 if self._corrupt_sha else hashlib.sha256(data).hexdigest()
            self._out.extend(f"{digest}  {path}\nnsh> ".encode("utf-8"))
            return
        if line.startswith("mv "):
            src, dst = line[3:].split(None, 1)
            self.files[dst] = self.files.pop(src)
            self._out.extend(b"nsh> ")
            return
        if line.startswith("cat "):
            path = line[4:].strip()
            if path == push.DEFAULT_STATUS_PATH:
                if push.DEFAULT_CMD_PATH in self.files:
                    body = self._status_json
                else:
                    body = json.dumps({
                        "bridge": "online",
                        "last_id": "",
                        "last_ver": "",
                        "last_ok": True,
                        "last_rc": 0,
                        "reboot_required": False,
                        "last_msg": "ready",
                        "installed": {},
                    })
                self._out.extend(f"{line}\n{body}\nnsh> ".encode("utf-8"))
            elif path in self.files:
                self._out.extend(f"{line}\n".encode("utf-8") + self.files[path] + b"\nnsh> ")
            else:
                self._out.extend(f"{line}\ncat: {path}: No such file or directory\nnsh> ".encode("utf-8"))
            return
        self._out.extend(b"nsh> ")

    def read(self, max_bytes: int, timeout: float) -> bytes:
        if not self._out:
            return b""
        chunk = bytes(self._out[:max_bytes])
        del self._out[:max_bytes]
        return chunk

    def close(self) -> None:
        return None


class TestPushMassModule(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def _simulate_bridge(self, stage_root: Path, response_payload: dict) -> threading.Thread:
        cmd_file = stage_root / push.DEFAULT_CMD_PATH.lstrip("/")
        status_file = stage_root / push.DEFAULT_STATUS_PATH.lstrip("/")

        def worker() -> None:
            deadline = time.monotonic() + 5.0
            while time.monotonic() < deadline:
                if cmd_file.is_file():
                    cmd = cmd_file.read_text(encoding="utf-8")
                    if cmd.startswith("mass_install "):
                        status_file.parent.mkdir(parents=True, exist_ok=True)
                        status_file.write_text(json.dumps(response_payload) + "\n", encoding="utf-8")
                        return
                time.sleep(0.02)

        t = threading.Thread(target=worker, daemon=True)
        t.start()
        return t

    def test_pack_stage_trigger_and_poll_reboot_required(self) -> None:
        mod_dir = _make_module_dir(self.tmp, "demo_mod")
        stage_root = self.tmp / "watch_root"
        status_file = stage_root / push.DEFAULT_STATUS_PATH.lstrip("/")
        status_file.parent.mkdir(parents=True, exist_ok=True)
        status_file.write_text(
            json.dumps({
                "bridge": "online",
                "last_id": "",
                "last_ver": "",
                "last_ok": True,
                "last_rc": 0,
                "reboot_required": False,
                "last_msg": "ready",
                "installed": {},
            }) + "\n",
            encoding="utf-8",
        )

        bridge_thread = self._simulate_bridge(stage_root, {
            "bridge": "online",
            "last_id": "demo_mod",
            "last_ver": "1.2.3",
            "last_ok": True,
            "last_rc": 8,
            "reboot_required": True,
            "last_msg": "installed_reboot",
            "installed": {"demo_mod": "1.2.3"},
        })

        transport = push.LocalStageTransport(stage_root)
        res = push.push_mass_module(
            transport=transport,
            module_dir=mod_dir,
            module_id="demo_mod",
            version="1.2.3",
            timeout_s=5.0,
            poll_interval_s=0.05,
        )
        bridge_thread.join(timeout=2.0)

        self.assertTrue(res.ok)
        self.assertEqual(res.exit_code, 0)
        self.assertTrue(res.reboot_required)
        self.assertEqual(res.last_rc, 8)
        self.assertEqual(res.last_msg, "installed_reboot")
        self.assertEqual(res.remote_bundle_path, "/data/mass/demo_mod-1.2.3.mass.tar")
        self.assertEqual(res.cmd_path, "/data/quickapp/files/com.canopus.store/install_cmd.txt")
        self.assertEqual(res.status_path, "/data/quickapp/files/com.canopus.store/store_status.json")
        self.assertEqual(res.command, "mass_install demo_mod-1.2.3.mass.tar\n")

        staged_file = stage_root / "data/mass/demo_mod-1.2.3.mass.tar"
        self.assertTrue(staged_file.is_file())
        self.assertEqual(push.sha256_file(staged_file), res.bundle_sha256)

        cmd_file = stage_root / push.DEFAULT_CMD_PATH.lstrip("/")
        self.assertEqual(cmd_file.read_text(encoding="utf-8"), "mass_install demo_mod-1.2.3.mass.tar\n")

    def test_crash_quarantine_minus_28_recovery_guidance(self) -> None:
        mod_dir = _make_module_dir(self.tmp, "bad_mod")
        stage_root = self.tmp / "watch_root"
        bundle = self.tmp / "bad_mod-0.9.0.mass.tar"
        pmm.pack_mass_module(bundle, module_dir=mod_dir, module_id="bad_mod", version="0.9.0")

        bridge_thread = self._simulate_bridge(stage_root, {
            "bridge": "online",
            "last_id": "bad_mod",
            "last_ver": "0.9.0",
            "last_ok": False,
            "last_rc": -28,
            "reboot_required": False,
            "last_msg": "cpc_activate_err",
            "installed": {},
        })

        stderr_buf = io.StringIO()
        with redirect_stderr(stderr_buf):
            rc = push.main([
                "--bundle", str(bundle),
                "--stage-dir", str(stage_root),
                "--timeout", "5",
                "--poll-interval", "0.05",
            ])
        bridge_thread.join(timeout=2.0)

        self.assertEqual(rc, 28)
        err_out = stderr_buf.getvalue()
        self.assertIn("-28", err_out)
        self.assertIn("ERR_LOAD_CRASH", err_out)
        self.assertIn(".dirty", err_out)
        self.assertIn("Recovery steps", err_out)

    def test_timeout_when_status_never_updates(self) -> None:
        mod_dir = _make_module_dir(self.tmp, "slow_mod")
        stage_root = self.tmp / "watch_root"
        status_file = stage_root / push.DEFAULT_STATUS_PATH.lstrip("/")
        status_file.parent.mkdir(parents=True, exist_ok=True)
        status_file.write_text(
            json.dumps({
                "bridge": "online",
                "last_id": "",
                "last_ver": "",
                "last_ok": True,
                "last_rc": 0,
                "reboot_required": False,
                "last_msg": "ready",
                "installed": {},
            }) + "\n",
            encoding="utf-8",
        )

        transport = push.LocalStageTransport(stage_root)
        with self.assertRaises(push.PushError) as ctx:
            push.push_mass_module(
                transport=transport,
                module_dir=mod_dir,
                module_id="slow_mod",
                version="1.0.0",
                timeout_s=0.15,
                poll_interval_s=0.05,
            )
        self.assertIn("timed out", str(ctx.exception))

    def test_missing_bundle_and_unsafe_filename(self) -> None:
        stage_root = self.tmp / "watch_root"
        missing = self.tmp / "does_not_exist.mass.tar"
        stderr_buf = io.StringIO()
        with redirect_stderr(stderr_buf):
            rc = push.main(["--bundle", str(missing), "--stage-dir", str(stage_root)])
        self.assertEqual(rc, 1)
        self.assertIn("not found", stderr_buf.getvalue())

        mod_dir = _make_module_dir(self.tmp, "tmp_mod")
        bad_name = self.tmp / "tmp_mod.mass.tar.part"
        bad_name.write_bytes(b"placeholder")
        with self.assertRaises(push.PushError):
            push.push_mass_module(
                transport=push.LocalStageTransport(stage_root),
                bundle_path=bad_name,
            )

        with self.assertRaises(push.PushError):
            push.build_mass_install_command("../evil.mass.tar")
        with self.assertRaises(push.PushError):
            push.build_mass_install_command("demo.mass.tar.tmp")

    def test_dry_run_mode(self) -> None:
        mod_dir = _make_module_dir(self.tmp, "dry_mod")
        stage_root = self.tmp / "dry_root"

        stdout_buf = io.StringIO()
        with redirect_stdout(stdout_buf):
            rc = push.main([
                "--module-dir", str(mod_dir),
                "--id", "dry_mod",
                "--version", "0.2.0",
                "--stage-dir", str(stage_root),
                "--dry-run",
                "--json",
            ])
        self.assertEqual(rc, 0)
        payload = json.loads(stdout_buf.getvalue())
        self.assertTrue(payload["dry_run"])
        self.assertTrue(payload["ok"])
        self.assertEqual(payload["remote_bundle_path"], "/data/mass/dry_mod-0.2.0.mass.tar")
        self.assertEqual(payload["command"], "mass_install dry_mod-0.2.0.mass.tar\n")
        self.assertFalse(stage_root.exists())

    def test_rfcomm_transport_chunked_b64_and_sha_check(self) -> None:
        mod_dir = _make_module_dir(self.tmp, "rf_mod")
        bundle = self.tmp / "rf_mod-1.0.0.mass.tar"
        pmm.pack_mass_module(bundle, module_dir=mod_dir, module_id="rf_mod", version="1.0.0")
        expected_sha = push.sha256_file(bundle)

        status_json = json.dumps({
            "bridge": "online",
            "last_id": "rf_mod",
            "last_ver": "1.0.0",
            "last_ok": True,
            "last_rc": 5,
            "reboot_required": False,
            "last_msg": "installed",
            "installed": {"rf_mod": "1.0.0"},
        })
        stream = _FakeRfcommStream(status_json=status_json)
        transport = push.RfcommTransport(stream, chunk_bytes=256, cmd_timeout=1.0, chunk_delay_s=0.0)

        res = push.push_mass_module(
            transport=transport,
            bundle_path=bundle,
            timeout_s=2.0,
            poll_interval_s=0.05,
        )
        self.assertTrue(res.ok)
        self.assertEqual(res.bundle_sha256, expected_sha)
        self.assertEqual(
            hashlib.sha256(stream.files["/data/mass/rf_mod-1.0.0.mass.tar"]).hexdigest(),
            expected_sha,
        )
        self.assertEqual(
            stream.files[push.DEFAULT_CMD_PATH].decode("utf-8"),
            "mass_install rf_mod-1.0.0.mass.tar\n",
        )

        # Corrupt SHA-256 on device must fail cleanly before triggering install.
        bad_stream = _FakeRfcommStream(status_json=status_json, corrupt_sha=True)
        bad_transport = push.RfcommTransport(bad_stream, chunk_bytes=256, cmd_timeout=1.0, chunk_delay_s=0.0)
        with self.assertRaises(push.PushError) as ctx:
            push.push_mass_module(
                transport=bad_transport,
                bundle_path=bundle,
                timeout_s=2.0,
                poll_interval_s=0.05,
            )
        self.assertIn("SHA-256 mismatch", str(ctx.exception))
        self.assertNotIn(push.DEFAULT_CMD_PATH, bad_stream.files)


if __name__ == "__main__":
    unittest.main()
