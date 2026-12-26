#!/usr/bin/env python3
"""End-to-end host CLI for packing, staging, and installing MASS modules.

Matches the verified watch-side bridge contract in `debug_bridge/canopus_store_bridge.c`:
  - MASS staging directory: `/data/mass/<bundle_name>`
  - Store command file:     `/data/quickapp/files/com.canopus.store/install_cmd.txt`
  - Store status JSON:      `/data/quickapp/files/com.canopus.store/store_status.json`
  - Install command:        `mass_install <bundle_name>\n`
  - Crash quarantine rc:    `-28` (ERR_LOAD_CRASH)
  - Reboot-required rc:     `8` (`RESULT_REBOOT_REQUIRED`, `reboot_required: true`)

Pure Python 3 stdlib (reuses `pack_mass_module.py` and `rfcomm_console.py`).
"""

from __future__ import annotations

import argparse
import base64
import dataclasses
import hashlib
import json
import os
from pathlib import Path
import re
import sys
import tempfile
import time
from typing import Any, Callable, Optional, Protocol

SCRIPTS_DIR = Path(__file__).resolve().parent
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import pack_mass_module as pmm  # noqa: E402
import rfcomm_console as rfc  # noqa: E402

# Verified paths & constants from debug_bridge/canopus_store_bridge.c
STORE_ROOT = "/data/quickapp/files/com.canopus.store"
DEFAULT_CMD_PATH = f"{STORE_ROOT}/install_cmd.txt"
DEFAULT_STATUS_PATH = f"{STORE_ROOT}/store_status.json"
MASS_DIR = pmm.MASS_STAGING_DIR  # "/data/mass"
CANOPUS_DIR = pmm.CANOPUS_DIR    # "/data/canopus"

RESULT_COMPLETED = 5
RESULT_REBOOT_REQUIRED = 8
ERR_LOAD_CRASH = -28

DEFAULT_TIMEOUT_S = 30.0
DEFAULT_POLL_INTERVAL_S = 0.5
DEFAULT_B64_CHUNK_BYTES = 512  # raw bytes per chunk before base64 (~684 chars, well under 2048 B PTY chunk)

TERMINAL_SUCCESS_MSGS = frozenset({
    "installed",
    "installed_reboot",
    "mass_installed",
})

TERMINAL_ERROR_MSGS = frozenset({
    "invalid_cmd",
    "mass_unpack_failed",
    "mass_stage_failed",
    "unpack_failed",
    "cpc_install_err",
    "cpc_enable_err",
    "cpc_activate_err",
    "cpc_disable_err",
    "cpc_remove_err",
    "conflict_remove_err",
})

_SHA256_RE = re.compile(r"\b([0-9a-fA-F]{64})\b")
_BT_ADDR_RE = re.compile(r"^[0-9A-Fa-f]{2}(?::[0-9A-Fa-f]{2}){5}$")


class PushError(RuntimeError):
    """Raised on validation, staging, transport, or timeout failures."""


def is_safe_mass_filename(name: str) -> bool:
    """Validate bundle filename per canopus_store_bridge.c is_safe_mass_filename()."""
    return pmm.is_safe_res_filename(name)


def build_mass_install_command(bundle_name: str) -> str:
    """Format the exact command line expected by process_mass_install_cmd()."""
    clean = bundle_name.strip()
    if not is_safe_mass_filename(clean):
        raise PushError(
            f"invalid MASS bundle filename {bundle_name!r}: "
            "must match [A-Za-z0-9_][A-Za-z0-9._-]{0,94}, no '/', '\\', '..', "
            "and must not end with '.part' or '.tmp'"
        )
    return f"mass_install {clean}\n"


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def format_crash_quarantine_guidance(
    module_id: str,
    *,
    last_msg: str = "",
    status_path: str = DEFAULT_STATUS_PATH,
) -> str:
    """Return actionable recovery steps for ERR_LOAD_CRASH (-28) quarantine."""
    target_id = module_id or "<module_id>"
    breadcrumb = f"{CANOPUS_DIR}/m.{target_id}/.dirty"
    lines = [
        f"ERROR -28 (ERR_LOAD_CRASH): module '{target_id}' is quarantined after a previous load crash.",
    ]
    if last_msg:
        lines.append(f"  Bridge message: {last_msg}")
    lines.extend([
        f"  Status source:  {status_path}",
        f"  Crash marker:   {breadcrumb} (check also {CANOPUS_DIR}/{target_id}.dirty if present)",
        "  Recovery steps:",
        f"    1. Inspect crash logs / breadcrumb on the watch for module '{target_id}'.",
        "    2. Fix the crashing module and rebuild a fresh verified .mass bundle.",
        f"    3. Remove or disable the quarantined module, or clear {breadcrumb} ONLY after verifying the fix.",
        "    4. Re-run push_mass_module.py with the fixed bundle (reboot the watch if resident).",
    ])
    return "\n".join(lines)


class WatchTransport(Protocol):
    """Transport abstraction for staging bundles and talking to the store bridge."""

    def stage_file(self, local_path: Path, remote_path: str) -> str:
        """Copy local_path to remote_path, verify SHA-256, and return hex digest."""
        ...

    def write_text(self, remote_path: str, content: str) -> None:
        """Write UTF-8 text content to remote_path."""
        ...

    def read_text(self, remote_path: str) -> Optional[str]:
        """Read UTF-8 text content from remote_path, or None if missing."""
        ...

    def close(self) -> None:
        ...


class LocalStageTransport:
    """Local filesystem / mock watch root transport for host testing."""

    def __init__(self, root_dir: Path) -> None:
        self.root_dir = root_dir.resolve()

    def _map_path(self, remote_path: str) -> Path:
        if not remote_path.startswith("/") or ".." in Path(remote_path).parts:
            raise PushError(f"unsafe remote watch path: {remote_path!r}")
        return self.root_dir / remote_path.lstrip("/")

    def stage_file(self, local_path: Path, remote_path: str) -> str:
        dst = self._map_path(remote_path)
        dst.parent.mkdir(parents=True, exist_ok=True)
        expected = sha256_file(local_path)
        data = local_path.read_bytes()
        tmp_path = dst.with_name(f".{dst.name}.uploading")
        try:
            tmp_path.write_bytes(data)
            os.replace(tmp_path, dst)
        finally:
            if tmp_path.exists():
                tmp_path.unlink()
        actual = sha256_file(dst)
        if actual != expected:
            raise PushError(
                f"SHA-256 mismatch after staging {remote_path}: expected {expected}, got {actual}"
            )
        return actual

    def write_text(self, remote_path: str, content: str) -> None:
        dst = self._map_path(remote_path)
        dst.parent.mkdir(parents=True, exist_ok=True)
        tmp_path = dst.with_name(f".{dst.name}.writing")
        try:
            tmp_path.write_text(content, encoding="utf-8")
            os.replace(tmp_path, dst)
        finally:
            if tmp_path.exists():
                tmp_path.unlink()

    def read_text(self, remote_path: str) -> Optional[str]:
        src = self._map_path(remote_path)
        if not src.is_file():
            return None
        return src.read_text(encoding="utf-8")

    def close(self) -> None:
        return None


class DryRunTransport:
    """No-op transport that records planned operations without side effects."""

    def __init__(self) -> None:
        self.staged: list[tuple[str, str, str]] = []
        self.writes: list[tuple[str, str]] = []
        self.reads: list[str] = []

    def stage_file(self, local_path: Path, remote_path: str) -> str:
        digest = sha256_file(local_path)
        self.staged.append((str(local_path), remote_path, digest))
        return digest

    def write_text(self, remote_path: str, content: str) -> None:
        self.writes.append((remote_path, content))

    def read_text(self, remote_path: str) -> Optional[str]:
        self.reads.append(remote_path)
        return None

    def close(self) -> None:
        return None


class RfcommTransport:
    """Serial / RFCOMM SPP console transport with chunked base64 write + SHA-256 check."""

    def __init__(
        self,
        transport: rfc.Transport,
        *,
        chunk_bytes: int = DEFAULT_B64_CHUNK_BYTES,
        cmd_timeout: float = 5.0,
        chunk_delay_s: float = rfc.DEFAULT_CHUNK_DELAY_MS / 1000.0,
    ) -> None:
        self._transport = transport
        self._chunk_bytes = chunk_bytes
        self._cmd_timeout = cmd_timeout
        self._chunk_delay_s = chunk_delay_s

    @classmethod
    def open(
        cls,
        target: str,
        *,
        channel: int = rfc.DEFAULT_RFCOMM_CHANNEL,
        baud: int = 115200,
        timeout: float = 10.0,
        chunk_bytes: int = DEFAULT_B64_CHUNK_BYTES,
    ) -> "RfcommTransport":
        if _BT_ADDR_RE.match(target):
            raw = rfc.open_rfcomm_transport(target, channel=channel, timeout=timeout)
        else:
            raw = rfc.open_serial_transport(target, baud=baud)
        return cls(raw, chunk_bytes=chunk_bytes, cmd_timeout=min(timeout, 10.0))

    def _run_cmd(self, cmd: str, *, timeout: Optional[float] = None) -> str:
        wait = self._cmd_timeout if timeout is None else timeout
        payload = (cmd.rstrip("\r\n") + "\n").encode("utf-8")
        rfc.write_chunked(
            self._transport,
            payload,
            chunk_size=rfc.DEFAULT_CHUNK_SIZE,
            chunk_delay_s=self._chunk_delay_s,
        )
        buf = bytearray()
        deadline = time.monotonic() + max(0.05, wait)
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                break
            chunk = self._transport.read(rfc.DEFAULT_CHUNK_SIZE, min(remaining, 0.25))
            if not chunk:
                if buf:
                    break
                continue
            buf.extend(chunk)
            if b"nsh>" in buf:
                break
        return buf.decode("utf-8", errors="replace")

    def stage_file(self, local_path: Path, remote_path: str) -> str:
        data = local_path.read_bytes()
        expected = hashlib.sha256(data).hexdigest()
        remote_dir = os.path.dirname(remote_path) or "/"
        remote_tmp = f"{remote_path}.uploading"

        self._run_cmd(f"mkdir -p {remote_dir}")
        self._run_cmd(f"rm -f {remote_tmp}")

        for offset in range(0, len(data), self._chunk_bytes):
            chunk_b64 = base64.b64encode(data[offset : offset + self._chunk_bytes]).decode("ascii")
            self._run_cmd(f"printf '%s' '{chunk_b64}' | base64 -d >> {remote_tmp}")

        hash_out = self._run_cmd(f"sha256sum {remote_tmp}")
        m = _SHA256_RE.search(hash_out)
        if not m:
            raise PushError(
                f"could not verify remote SHA-256 for {remote_tmp}; output={hash_out!r}"
            )
        actual = m.group(1).lower()
        if actual != expected:
            self._run_cmd(f"rm -f {remote_tmp}")
            raise PushError(
                f"SHA-256 mismatch over RFCOMM for {remote_path}: "
                f"expected {expected}, got {actual}"
            )

        self._run_cmd(f"mv {remote_tmp} {remote_path}")
        return actual

    def write_text(self, remote_path: str, content: str) -> None:
        remote_dir = os.path.dirname(remote_path) or "/"
        encoded = base64.b64encode(content.encode("utf-8")).decode("ascii")
        self._run_cmd(f"mkdir -p {remote_dir}")
        self._run_cmd(f"printf '%s' '{encoded}' | base64 -d > {remote_path}")

    def read_text(self, remote_path: str) -> Optional[str]:
        out = self._run_cmd(f"cat {remote_path}")
        if not out or "No such file" in out or "does not exist" in out:
            return None
        lines = [
            ln for ln in out.splitlines()
            if not ln.startswith("cat ") and ln.strip() != "nsh>"
        ]
        text = "\n".join(lines).strip()
        return text or None

    def close(self) -> None:
        self._transport.close()


@dataclasses.dataclass
class PushResult:
    ok: bool
    exit_code: int
    module_id: str
    version: str
    bundle_name: str
    bundle_sha256: str
    remote_bundle_path: str
    cmd_path: str
    status_path: str
    command: str
    reboot_required: bool = False
    last_rc: Optional[int] = None
    last_msg: str = ""
    recovery_guidance: str = ""
    dry_run: bool = False
    status: Optional[dict[str, Any]] = None

    def to_dict(self) -> dict[str, Any]:
        return dataclasses.asdict(self)


def _is_terminal_status(
    status: dict[str, Any],
    *,
    module_id: str,
    baseline_raw: Optional[str],
    current_raw: str,
) -> bool:
    """Determine whether store_status.json reflects a terminal outcome."""
    last_msg = str(status.get("last_msg") or "").strip()
    last_rc = status.get("last_rc")
    last_id = str(status.get("last_id") or "").strip()
    explicit_status = str(status.get("status") or "").strip().lower()

    # Ignore startup "ready" state and identical pre-existing snapshots.
    if last_msg == "ready":
        return False
    if baseline_raw is not None and current_raw.strip() == baseline_raw.strip():
        return False

    # Always surface -28 crash quarantine immediately.
    if last_rc == ERR_LOAD_CRASH:
        return True

    # Support explicit simplified status field ("ok" / "error") if provided.
    if explicit_status in ("ok", "error"):
        return True

    # If last_id is populated, match our module (unless it's a filename/command error).
    if last_msg == "invalid_cmd":
        return True
    if last_id and module_id and last_id != module_id:
        return False

    if last_msg in TERMINAL_SUCCESS_MSGS or last_msg in TERMINAL_ERROR_MSGS:
        return True
    if isinstance(status.get("last_ok"), bool) and last_rc is not None:
        return True
    return False


def poll_store_status(
    transport: WatchTransport,
    *,
    status_path: str,
    module_id: str,
    baseline_raw: Optional[str],
    timeout_s: float,
    poll_interval_s: float,
    sleep_fn: Callable[[float], None] = time.sleep,
    monotonic_fn: Callable[[], float] = time.monotonic,
) -> dict[str, Any]:
    """Poll store_status.json until a terminal bridge status is observed."""
    deadline = monotonic_fn() + max(0.0, timeout_s)
    last_parse_err: Optional[str] = None
    while True:
        raw = transport.read_text(status_path)
        if raw:
            try:
                parsed = json.loads(raw)
                if isinstance(parsed, dict) and _is_terminal_status(
                    parsed,
                    module_id=module_id,
                    baseline_raw=baseline_raw,
                    current_raw=raw,
                ):
                    return parsed
            except json.JSONDecodeError as exc:
                last_parse_err = str(exc)
        remaining = deadline - monotonic_fn()
        if remaining <= 0:
            break
        sleep_fn(min(poll_interval_s, remaining))

    detail = f" (last JSON error: {last_parse_err})" if last_parse_err else ""
    raise PushError(
        f"timed out after {timeout_s:.1f}s waiting for terminal status in {status_path}{detail}"
    )


def _prepare_bundle(
    *,
    bundle_path: Optional[Path],
    module_dir: Optional[Path],
    canopus_pkg: Optional[Path],
    out_path: Optional[Path],
    module_id: Optional[str],
    version: str,
    extra_resources: list[Path],
    target_id: str,
    temp_dir: Path,
) -> tuple[Path, str, str]:
    """Return (bundle_path, module_id, version) after packing or verifying."""
    sources = sum(1 for x in (bundle_path, module_dir, canopus_pkg) if x is not None)
    if sources != 1:
        raise PushError("specify exactly one of --bundle, --module-dir, or --canopus")

    if bundle_path is not None:
        if not bundle_path.is_file():
            raise PushError(f"bundle file not found: {bundle_path}")
        if not is_safe_mass_filename(bundle_path.name):
            raise PushError(f"invalid MASS bundle filename: {bundle_path.name!r}")
        try:
            verified = pmm.verify_and_unpack_mass(bundle_path, dry_run=True)
        except pmm.MassPackError as exc:
            raise PushError(f"bundle verification failed: {exc}") from exc
        return (
            bundle_path,
            module_id or str(verified.get("module_id") or ""),
            str(verified.get("version") or version),
        )

    if out_path is not None:
        target_bundle = out_path
    else:
        inferred_name = module_id or (module_dir.name if module_dir else canopus_pkg.stem)
        target_bundle = temp_dir / f"{inferred_name}-{version}.mass.tar"

    try:
        manifest = pmm.pack_mass_module(
            target_bundle,
            canopus_pkg=canopus_pkg,
            module_dir=module_dir,
            extra_resources=extra_resources,
            module_id=module_id,
            version=version,
            target_id=target_id,
        )
    except pmm.MassPackError as exc:
        raise PushError(f"packing failed: {exc}") from exc

    if not is_safe_mass_filename(target_bundle.name):
        raise PushError(f"packed bundle filename is unsafe for MASS delivery: {target_bundle.name!r}")

    return target_bundle, str(manifest["module_id"]), str(manifest["version"])


def push_mass_module(
    *,
    transport: WatchTransport,
    bundle_path: Optional[Path] = None,
    module_dir: Optional[Path] = None,
    canopus_pkg: Optional[Path] = None,
    out_path: Optional[Path] = None,
    module_id: Optional[str] = None,
    version: str = "0.1.0",
    extra_resources: Optional[list[Path]] = None,
    target_id: str = pmm.DEFAULT_TARGET_ID,
    cmd_path: str = DEFAULT_CMD_PATH,
    status_path: str = DEFAULT_STATUS_PATH,
    timeout_s: float = DEFAULT_TIMEOUT_S,
    poll_interval_s: float = DEFAULT_POLL_INTERVAL_S,
    dry_run: bool = False,
    sleep_fn: Callable[[float], None] = time.sleep,
) -> PushResult:
    """Run the full pack -> stage -> trigger -> poll workflow."""
    with tempfile.TemporaryDirectory(prefix="mass_push_") as td:
        resolved_bundle, resolved_id, resolved_ver = _prepare_bundle(
            bundle_path=bundle_path,
            module_dir=module_dir,
            canopus_pkg=canopus_pkg,
            out_path=out_path,
            module_id=module_id,
            version=version,
            extra_resources=extra_resources or [],
            target_id=target_id,
            temp_dir=Path(td),
        )

        bundle_name = resolved_bundle.name
        remote_bundle_path = f"{MASS_DIR}/{bundle_name}"
        command = build_mass_install_command(bundle_name)

        baseline_raw = None if dry_run else transport.read_text(status_path)
        digest = transport.stage_file(resolved_bundle, remote_bundle_path)
        transport.write_text(cmd_path, command)

        if dry_run:
            return PushResult(
                ok=True,
                exit_code=0,
                module_id=resolved_id,
                version=resolved_ver,
                bundle_name=bundle_name,
                bundle_sha256=digest,
                remote_bundle_path=remote_bundle_path,
                cmd_path=cmd_path,
                status_path=status_path,
                command=command,
                dry_run=True,
            )

        status = poll_store_status(
            transport,
            status_path=status_path,
            module_id=resolved_id,
            baseline_raw=baseline_raw,
            timeout_s=timeout_s,
            poll_interval_s=poll_interval_s,
            sleep_fn=sleep_fn,
        )

        last_rc_raw = status.get("last_rc")
        try:
            last_rc = int(last_rc_raw) if last_rc_raw is not None else None
        except (TypeError, ValueError):
            last_rc = None

        last_msg = str(status.get("last_msg") or "").strip()
        reboot_required = bool(status.get("reboot_required")) or last_rc == RESULT_REBOOT_REQUIRED

        explicit_status = str(status.get("status") or "").strip().lower()
        if last_rc == ERR_LOAD_CRASH:
            ok = False
        elif explicit_status in ("ok", "error"):
            ok = explicit_status == "ok"
        else:
            ok = bool(status.get("last_ok"))

        guidance = ""
        exit_code = 0 if ok else 1
        if last_rc == ERR_LOAD_CRASH:
            exit_code = 28
            guidance = format_crash_quarantine_guidance(
                str(status.get("last_id") or resolved_id),
                last_msg=last_msg,
                status_path=status_path,
            )

        return PushResult(
            ok=ok,
            exit_code=exit_code,
            module_id=str(status.get("last_id") or resolved_id),
            version=str(status.get("last_ver") or resolved_ver),
            bundle_name=bundle_name,
            bundle_sha256=digest,
            remote_bundle_path=remote_bundle_path,
            cmd_path=cmd_path,
            status_path=status_path,
            command=command,
            reboot_required=reboot_required,
            last_rc=last_rc,
            last_msg=last_msg,
            recovery_guidance=guidance,
            dry_run=False,
            status=status,
        )


def _format_human_result(res: PushResult) -> str:
    if res.dry_run:
        return "\n".join([
            f"[DRY-RUN] module={res.module_id} version={res.version}",
            f"  bundle:  {res.bundle_name} (sha256={res.bundle_sha256})",
            f"  stage:   {res.remote_bundle_path}",
            f"  trigger: {res.cmd_path} <- {res.command.strip()!r}",
            f"  poll:    {res.status_path}",
        ])
    if res.ok:
        reboot_note = " (reboot_required=true; reboot watch to activate)" if res.reboot_required else ""
        return (
            f"OK: {res.module_id} v{res.version} installed via {res.bundle_name} "
            f"(rc={res.last_rc}, msg={res.last_msg!r}){reboot_note}"
        )
    if res.recovery_guidance:
        return res.recovery_guidance
    return (
        f"FAILED: {res.module_id} v{res.version} "
        f"(rc={res.last_rc}, msg={res.last_msg!r})"
    )


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Pack, stage, and install a MASS module onto Redmi Watch 5 eSIM (o65m)."
    )
    src = parser.add_mutually_exclusive_group(required=True)
    src.add_argument("--module-dir", type=Path, help="Module directory to pack with pack_mass_module.py")
    src.add_argument("--canopus", type=Path, help=".canopus archive to pack with pack_mass_module.py")
    src.add_argument("--bundle", type=Path, help="Pre-packed .mass / .mass.tar bundle")

    parser.add_argument("--id", dest="module_id", help="Override module_id")
    parser.add_argument("--version", default="0.1.0", help="Module version when packing (default: 0.1.0)")
    parser.add_argument("--resource", type=Path, action="append", default=[], help="Extra resource file/dir")
    parser.add_argument("--target", default=pmm.DEFAULT_TARGET_ID, help="Target firmware ID")
    parser.add_argument("--out", type=Path, help="Output path for packed .mass.tar bundle")

    dst = parser.add_mutually_exclusive_group(required=False)
    dst.add_argument("--stage-dir", type=Path, help="Local mock watch root directory for staging/testing")
    dst.add_argument("--rfcomm", help="Serial device path or Bluetooth MAC address (AA:BB:CC:DD:EE:FF)")

    parser.add_argument("--rfcomm-channel", type=int, default=rfc.DEFAULT_RFCOMM_CHANNEL)
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--cmd-path", default=DEFAULT_CMD_PATH, help="Watch store command file path")
    parser.add_argument("--status-path", default=DEFAULT_STATUS_PATH, help="Watch store status JSON path")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT_S, help="Status poll timeout in seconds")
    parser.add_argument("--poll-interval", type=float, default=DEFAULT_POLL_INTERVAL_S, help="Status poll interval")
    parser.add_argument("--dry-run", action="store_true", help="Pack/verify and print plan without watch writes")
    parser.add_argument("--json", action="store_true", help="Output machine-readable JSON result")
    return parser


def main(argv: Optional[list[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)

    if not args.dry_run and not args.stage_dir and not args.rfcomm:
        parser.error("one of --stage-dir, --rfcomm, or --dry-run is required")

    transport: WatchTransport
    if args.dry_run:
        transport = DryRunTransport()
    elif args.stage_dir is not None:
        transport = LocalStageTransport(args.stage_dir)
    else:
        try:
            transport = RfcommTransport.open(
                args.rfcomm,
                channel=args.rfcomm_channel,
                baud=args.baud,
                timeout=args.timeout,
            )
        except Exception as exc:
            print(f"ERROR: failed to open RFCOMM transport {args.rfcomm!r}: {exc}", file=sys.stderr)
            return 2

    try:
        res = push_mass_module(
            transport=transport,
            bundle_path=args.bundle,
            module_dir=args.module_dir,
            canopus_pkg=args.canopus,
            out_path=args.out,
            module_id=args.module_id,
            version=args.version,
            extra_resources=args.resource,
            target_id=args.target,
            cmd_path=args.cmd_path,
            status_path=args.status_path,
            timeout_s=args.timeout,
            poll_interval_s=args.poll_interval,
            dry_run=args.dry_run,
        )
    except PushError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1
    finally:
        transport.close()

    if args.json:
        print(json.dumps(res.to_dict(), indent=2, sort_keys=True))
    else:
        stream = sys.stdout if res.ok else sys.stderr
        print(_format_human_result(res), file=stream)
    return res.exit_code


if __name__ == "__main__":
    raise SystemExit(main())
