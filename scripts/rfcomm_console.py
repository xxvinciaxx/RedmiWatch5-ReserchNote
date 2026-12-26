#!/usr/bin/env python3
"""Host Bluetooth RFCOMM SPP console probe & interactive shell client.

Zero-dependency (stdlib Python 3) tool tailored to the Redmi Watch 5 eSIM
(o65m, FW 3.110.078) Bluetooth RFCOMM SPP / euv_pty bridge verified in
analysis/O65M-RFCOMM-SPP-CONSOLE.md:
  - SPP UUID16: 0x1101
  - RFCOMM Server Channel Number (SCN): 5
  - Watch-side PTY read chunk: 2048 B (0x800)
  - Watch-side rfcomm_send flow window: 4096 B
  - Backpressure watermarks: stop > 45 queued packets, resume <= 14 (1000 ms timer)

Usage:
  python3 scripts/rfcomm_console.py --serial /dev/cu.watch probe
  python3 scripts/rfcomm_console.py --bt-addr AA:BB:CC:DD:EE:FF --channel 5 probe
  python3 scripts/rfcomm_console.py --serial /dev/rfcomm0 shell --log session.log
"""

from __future__ import annotations

import argparse
import dataclasses
import errno
import os
import re
import select
import socket
import struct
import sys
import termios
import time
import tty
from typing import BinaryIO, Callable, List, Optional, Protocol, Sequence, Tuple

# Verified protocol & runtime constants from analysis/O65M-RFCOMM-SPP-CONSOLE.md
DEFAULT_RFCOMM_CHANNEL = 5
SPP_UUID16 = 0x1101
DEFAULT_CHUNK_SIZE = 2048  # euv_pty_read_start(..., 0x800, pty_read_cb)
FLOW_WINDOW_BYTES = 4096   # rfcomm_send 4096 B window
BACKPRESSURE_HIGH_WATERMARK = 45
BACKPRESSURE_LOW_WATERMARK = 14
DEFAULT_CHUNK_DELAY_MS = 20
DEFAULT_PROBE_TIMEOUT = 2.0
CTRL_CLOSE_BRACKET = b"\x1d"  # Ctrl-]

DEFAULT_PROBE_SEQUENCE: Tuple[bytes, ...] = (
    b"\r\n",
    b"help\r\n",
    b"uname -a\r\n",
)

_BT_ADDR_RE = re.compile(r"^[0-9A-Fa-f]{2}(?::[0-9A-Fa-f]{2}){5}$")
_NSH_PROMPT_RE = re.compile(rb"(?:^|[\r\n])\s*nsh>\s*", re.IGNORECASE)
_NSH_HINT_TOKENS: Tuple[bytes, ...] = (
    b"NuttShell",
    b"NuttX",
    b"Built-in Apps:",
    b"help usage:",
    b"nsh>",
)

# Common framing magic bytes seen in wearable companion / serial protocols
_KNOWN_MAGICS: Tuple[Tuple[bytes, str], ...] = (
    (b"\xa5\x5a", "MiWear / vendor 0xA55A frame header"),
    (b"\x5a\xa5", "Vendor 0x5AA5 frame header"),
    (b"\xaa\x55", "Vendor 0xAA55 frame header"),
    (b"\x55\xaa", "Vendor 0x55AA frame header"),
    (b"\x7e", "HDLC / SLIP 0x7E delimiter"),
    (b"\xc0", "SLIP 0xC0 delimiter"),
)

# Standard POSIX baud rate mapping for termios (used when supported)
_BAUD_MAP = {
    9600: getattr(termios, "B9600", 9600),
    19200: getattr(termios, "B19200", 19200),
    38400: getattr(termios, "B38400", 38400),
    57600: getattr(termios, "B57600", 57600),
    115200: getattr(termios, "B115200", 115200),
    230400: getattr(termios, "B230400", 230400),
}


class Transport(Protocol):
    """Minimal bidirectional byte stream interface."""

    def fileno(self) -> int: ...
    def read(self, max_bytes: int, timeout: float) -> bytes: ...
    def write_all(self, data: bytes) -> int: ...
    def close(self) -> None: ...


class FdTransport:
    """Transport backed by a POSIX file descriptor (e.g., serial/PTY)."""

    def __init__(
        self,
        fd: int,
        *,
        close_fd: bool = True,
        saved_termios: Optional[list] = None,
    ) -> None:
        self._fd = fd
        self._close_fd = close_fd
        self._saved_termios = saved_termios
        self._closed = False

    def fileno(self) -> int:
        return self._fd

    def read(self, max_bytes: int, timeout: float) -> bytes:
        if self._closed:
            return b""
        deadline = time.monotonic() + max(0.0, timeout)
        while True:
            remaining = deadline - time.monotonic()
            if timeout > 0 and remaining <= 0:
                return b""
            wait = remaining if timeout > 0 else 0.0
            try:
                rlist, _, _ = select.select([self._fd], [], [], wait)
            except InterruptedError:
                continue
            if not rlist:
                return b""
            try:
                return os.read(self._fd, max_bytes)
            except InterruptedError:
                continue
            except BlockingIOError:
                if timeout <= 0:
                    return b""
                continue
            except OSError as exc:
                if exc.errno in (errno.EAGAIN, errno.EWOULDBLOCK):
                    if timeout <= 0:
                        return b""
                    continue
                if exc.errno == errno.EIO:
                    # PTY slave closed
                    return b""
                raise

    def write_all(self, data: bytes) -> int:
        if self._closed:
            raise OSError(errno.EBADF, "Transport is closed")
        view = memoryview(data)
        total = 0
        while total < len(view):
            try:
                n = os.write(self._fd, view[total:])
            except InterruptedError:
                continue
            except BlockingIOError:
                select.select([], [self._fd], [], 0.1)
                continue
            if n <= 0:
                raise OSError(errno.EIO, "Short write returned 0 bytes")
            total += n
        return total

    def close(self) -> None:
        if self._closed:
            return
        self._closed = True
        if self._saved_termios is not None:
            try:
                termios.tcsetattr(self._fd, termios.TCSADRAIN, self._saved_termios)
            except (termios.error, OSError):
                pass
            self._saved_termios = None
        if self._close_fd:
            try:
                os.close(self._fd)
            except OSError:
                pass


class SocketTransport:
    """Transport backed by a Python socket (RFCOMM or Unix socketpair)."""

    def __init__(self, sock: socket.socket) -> None:
        self._sock = sock
        self._closed = False

    def fileno(self) -> int:
        return self._sock.fileno()

    def read(self, max_bytes: int, timeout: float) -> bytes:
        if self._closed:
            return b""
        try:
            rlist, _, _ = select.select([self._sock], [], [], max(0.0, timeout))
        except InterruptedError:
            return b""
        if not rlist:
            return b""
        try:
            return self._sock.recv(max_bytes)
        except (BlockingIOError, InterruptedError):
            return b""
        except OSError as exc:
            if exc.errno in (errno.ECONNRESET, errno.ENOTCONN, errno.EIO):
                return b""
            raise

    def write_all(self, data: bytes) -> int:
        if self._closed:
            raise OSError(errno.EBADF, "Transport is closed")
        self._sock.sendall(data)
        return len(data)

    def close(self) -> None:
        if self._closed:
            return
        self._closed = True
        try:
            self._sock.close()
        except OSError:
            pass


def configure_raw_serial(fd: int, baud: int = 115200) -> Optional[list]:
    """Configure a serial/PTY descriptor into raw 8N1 mode if supported."""
    try:
        saved = termios.tcgetattr(fd)
    except termios.error:
        return None
    attrs = termios.tcgetattr(fd)
    # Input flags: disable break, CR->NL, parity, strip, XON/XOFF
    attrs[0] &= ~(
        termios.IGNBRK
        | termios.BRKINT
        | termios.PARMRK
        | termios.ISTRIP
        | termios.INLCR
        | termios.IGNCR
        | termios.ICRNL
        | termios.IXON
    )
    # Output flags: raw
    attrs[1] &= ~termios.OPOST
    # Control flags: 8N1, enable receiver, ignore modem lines
    attrs[2] &= ~(termios.CSIZE | termios.PARENB | termios.CSTOPB)
    attrs[2] |= termios.CS8 | termios.CREAD | termios.CLOCAL
    # Local flags: raw, no echo, no canonical, no signals
    attrs[3] &= ~(
        termios.ECHO
        | termios.ECHONL
        | termios.ICANON
        | termios.ISIG
        | termios.IEXTEN
    )
    attrs[6][termios.VMIN] = 1
    attrs[6][termios.VTIME] = 0

    speed = _BAUD_MAP.get(baud)
    if speed is not None:
        attrs[4] = speed  # ispeed
        attrs[5] = speed  # ospeed

    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    return saved


def open_serial_transport(path: str, baud: int = 115200) -> FdTransport:
    """Open a macOS/Linux serial or RFCOMM PTY device in raw mode."""
    flags = os.O_RDWR | os.O_NOCTTY
    if hasattr(os, "O_NONBLOCK"):
        flags |= os.O_NONBLOCK
    fd = os.open(path, flags)
    saved = configure_raw_serial(fd, baud=baud)
    return FdTransport(fd, close_fd=True, saved_termios=saved)


def validate_bt_addr(addr: str) -> str:
    """Validate colon-separated Bluetooth MAC address."""
    if not _BT_ADDR_RE.match(addr):
        raise ValueError(
            f"Invalid Bluetooth address {addr!r}; expected AA:BB:CC:DD:EE:FF"
        )
    return addr.upper()


def open_rfcomm_transport(
    bt_addr: str, channel: int = DEFAULT_RFCOMM_CHANNEL, timeout: float = 10.0
) -> SocketTransport:
    """Open a direct Linux AF_BLUETOOTH/BTPROTO_RFCOMM socket."""
    addr = validate_bt_addr(bt_addr)
    if not hasattr(socket, "AF_BLUETOOTH") or not hasattr(socket, "BTPROTO_RFCOMM"):
        raise RuntimeError(
            "Direct RFCOMM sockets require Linux Python with AF_BLUETOOTH/BTPROTO_RFCOMM. "
            "On macOS or non-BlueZ hosts, pair the watch and pass --serial /dev/cu.<watch>."
        )
    sock = socket.socket(
        socket.AF_BLUETOOTH, socket.SOCK_STREAM, socket.BTPROTO_RFCOMM
    )
    sock.settimeout(timeout)
    try:
        sock.connect((addr, channel))
    except Exception:
        sock.close()
        raise
    sock.settimeout(None)
    return SocketTransport(sock)


def write_chunked(
    transport: Transport,
    data: bytes,
    *,
    chunk_size: int = DEFAULT_CHUNK_SIZE,
    chunk_delay_s: float = DEFAULT_CHUNK_DELAY_MS / 1000.0,
    sleep_fn: Callable[[float], None] = time.sleep,
) -> List[int]:
    """Write data respecting the o65m euv_pty chunk size & pacing limits.

    Returns the list of byte counts written per chunk.
    """
    if chunk_size <= 0:
        raise ValueError("chunk_size must be positive")
    if chunk_delay_s < 0:
        raise ValueError("chunk_delay_s must be non-negative")
    if not data:
        return []

    written: List[int] = []
    offset = 0
    total = len(data)
    while offset < total:
        chunk = data[offset : offset + chunk_size]
        n = transport.write_all(chunk)
        written.append(n)
        offset += len(chunk)
        if offset < total and chunk_delay_s > 0:
            sleep_fn(chunk_delay_s)
    return written


def hexdump(data: bytes, width: int = 16) -> str:
    """Format bytes as canonical hex + ASCII dump."""
    if not data:
        return ""
    lines: List[str] = []
    for offset in range(0, len(data), width):
        chunk = data[offset : offset + width]
        hex_part = " ".join(f"{b:02x}" for b in chunk)
        ascii_part = "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
        lines.append(f"{offset:08x}  {hex_part:<{width * 3 - 1}}  |{ascii_part}|")
    return "\n".join(lines)


def _printable_ratio(data: bytes) -> float:
    if not data:
        return 0.0
    printable = sum(1 for b in data if 32 <= b < 127 or b in (9, 10, 13))
    return printable / len(data)


def analyze_framing_heuristics(data: bytes) -> List[str]:
    """Return human-readable framing heuristics for a binary response."""
    hints: List[str] = []
    if not data:
        return hints

    for magic, label in _KNOWN_MAGICS:
        idx = data.find(magic)
        if idx != -1:
            hints.append(f"Found {label} at offset 0x{idx:x}")

    if b"\x00" in data:
        zero_count = data.count(b"\x00")
        hints.append(f"Contains {zero_count} NUL byte(s) (likely binary framing)")

    # Check 16-bit LE/BE length prefix match if buffer is at least 4 bytes
    if len(data) >= 4:
        for offset in (0, 2):
            if offset + 2 <= len(data):
                le_len = struct.unpack_from("<H", data, offset)[0]
                be_len = struct.unpack_from(">H", data, offset)[0]
                rem = len(data) - (offset + 2)
                if le_len in (rem, len(data)):
                    hints.append(
                        f"u16 LE at offset 0x{offset:x} matches length {le_len}"
                    )
                if be_len in (rem, len(data)) and be_len != le_len:
                    hints.append(
                        f"u16 BE at offset 0x{offset:x} matches length {be_len}"
                    )

    if data.count(b"\x7e") >= 2:
        hints.append("Repeated 0x7E delimiters suggest HDLC/flag-framed packets")
    if data.count(b"\xc0") >= 2:
        hints.append("Repeated 0xC0 delimiters suggest SLIP framing")

    ratio = _printable_ratio(data)
    if ratio < 0.7:
        hints.append(f"Low printable ASCII ratio ({ratio:.1%})")
    return hints


@dataclasses.dataclass
class ProbeResult:
    classification: str  # "nsh" | "binary_companion" | "unknown_text" | "silent"
    raw_bytes: bytes
    hexdump_text: str
    heuristics: List[str]
    commands_sent: List[str]


def classify_response(data: bytes) -> Tuple[str, List[str]]:
    """Classify probe response bytes."""
    if not data:
        return "silent", ["No bytes received before timeout"]

    heuristics: List[str] = []
    if _NSH_PROMPT_RE.search(data) or any(tok in data for tok in _NSH_HINT_TOKENS):
        matched = [tok.decode("ascii", "ignore") for tok in _NSH_HINT_TOKENS if tok in data]
        if matched:
            heuristics.append(f"Matched NSH indicator(s): {', '.join(matched)}")
        if _NSH_PROMPT_RE.search(data):
            heuristics.append("Detected NuttX 'nsh>' prompt")
        return "nsh", heuristics

    ratio = _printable_ratio(data)
    has_nul = b"\x00" in data
    if has_nul or ratio < 0.75:
        heuristics = analyze_framing_heuristics(data)
        if not heuristics:
            heuristics.append(f"Non-text binary payload (printable ratio {ratio:.1%})")
        return "binary_companion", heuristics

    # Check if text contains known binary framing markers despite high ratio
    heuristics.append(f"Printable text without 'nsh>' prompt (ratio {ratio:.1%})")
    return "unknown_text", heuristics


def run_probe(
    transport: Transport,
    *,
    commands: Sequence[bytes] = DEFAULT_PROBE_SEQUENCE,
    timeout: float = DEFAULT_PROBE_TIMEOUT,
    chunk_size: int = DEFAULT_CHUNK_SIZE,
    chunk_delay_s: float = DEFAULT_CHUNK_DELAY_MS / 1000.0,
    settle_read_timeout: float = 0.25,
) -> ProbeResult:
    """Send safe non-destructive probe commands and classify the response."""
    captured = bytearray()
    sent_labels: List[str] = []

    per_cmd_timeout = max(0.1, timeout / max(1, len(commands)))
    for cmd in commands:
        sent_labels.append(cmd.decode("ascii", errors="replace").strip() or "\\r\\n")
        write_chunked(
            transport,
            cmd,
            chunk_size=chunk_size,
            chunk_delay_s=chunk_delay_s,
        )
        deadline = time.monotonic() + per_cmd_timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                break
            chunk = transport.read(DEFAULT_CHUNK_SIZE, min(remaining, settle_read_timeout))
            if not chunk:
                # If we already got data for this command, move on quickly
                if captured:
                    break
                continue
            captured.extend(chunk)

    raw = bytes(captured)
    classification, heuristics = classify_response(raw)
    return ProbeResult(
        classification=classification,
        raw_bytes=raw,
        hexdump_text=hexdump(raw),
        heuristics=heuristics,
        commands_sent=sent_labels,
    )


def format_probe_report(result: ProbeResult) -> str:
    """Render a human-readable probe report."""
    lines = [
        f"Classification: {result.classification}",
        f"Commands sent: {', '.join(repr(c) for c in result.commands_sent)}",
        f"Bytes received: {len(result.raw_bytes)}",
    ]
    if result.heuristics:
        lines.append("Heuristics:")
        for hint in result.heuristics:
            lines.append(f"  - {hint}")
    if result.raw_bytes:
        lines.append("Hex + ASCII dump:")
        lines.append(result.hexdump_text)
    return "\n".join(lines)


def run_shell_bridge(
    transport: Transport,
    *,
    in_fd: int,
    out_fd: int,
    log_file: Optional[BinaryIO] = None,
    chunk_size: int = DEFAULT_CHUNK_SIZE,
    chunk_delay_s: float = DEFAULT_CHUNK_DELAY_MS / 1000.0,
    exit_byte: bytes = CTRL_CLOSE_BRACKET,
    write_banner: bool = True,
) -> int:
    """Bridge local terminal fds to transport until Ctrl-] or remote EOF.

    Returns 0 on clean exit.
    """
    saved_tty: Optional[list] = None
    if os.isatty(in_fd):
        saved_tty = termios.tcgetattr(in_fd)
        tty.setraw(in_fd)

    if write_banner:
        banner = (
            f"[rfcomm_console] connected (chunk={chunk_size} B, "
            f"delay={int(chunk_delay_s * 1000)} ms, exit=Ctrl-])\r\n"
        ).encode("ascii")
        os.write(out_fd, banner)

    remote_fd = transport.fileno()
    try:
        while True:
            try:
                rlist, _, _ = select.select([in_fd, remote_fd], [], [], 0.25)
            except InterruptedError:
                continue

            if in_fd in rlist:
                try:
                    user_bytes = os.read(in_fd, chunk_size)
                except OSError:
                    break
                if not user_bytes:
                    break
                exit_idx = user_bytes.find(exit_byte)
                if exit_idx != -1:
                    if exit_idx > 0:
                        write_chunked(
                            transport,
                            user_bytes[:exit_idx],
                            chunk_size=chunk_size,
                            chunk_delay_s=chunk_delay_s,
                        )
                    break
                write_chunked(
                    transport,
                    user_bytes,
                    chunk_size=chunk_size,
                    chunk_delay_s=chunk_delay_s,
                )

            if remote_fd in rlist:
                data = transport.read(chunk_size, 0.05)
                if not data:
                    break
                if log_file is not None:
                    log_file.write(data)
                    log_file.flush()
                view = memoryview(data)
                pos = 0
                while pos < len(view):
                    n = os.write(out_fd, view[pos:])
                    pos += n
    finally:
        if saved_tty is not None:
            try:
                termios.tcsetattr(in_fd, termios.TCSADRAIN, saved_tty)
            except (termios.error, OSError):
                pass
        if write_banner:
            os.write(out_fd, b"\r\n[rfcomm_console] disconnected\r\n")
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=(
            "Redmi Watch 5 eSIM (o65m) Bluetooth RFCOMM SPP console probe & shell client "
            f"(UUID16 0x{SPP_UUID16:04x}, default SCN {DEFAULT_RFCOMM_CHANNEL})."
        )
    )
    conn = parser.add_mutually_exclusive_group(required=True)
    conn.add_argument(
        "--serial",
        metavar="DEV",
        help="macOS/Linux serial or RFCOMM PTY device (e.g. /dev/cu.<watch> or /dev/rfcomm0)",
    )
    conn.add_argument(
        "--bt-addr",
        metavar="ADDR",
        help="Bluetooth MAC address AA:BB:CC:DD:EE:FF (Linux AF_BLUETOOTH/BTPROTO_RFCOMM)",
    )
    parser.add_argument(
        "--channel",
        type=int,
        default=DEFAULT_RFCOMM_CHANNEL,
        help=f"RFCOMM channel number (default: {DEFAULT_RFCOMM_CHANNEL})",
    )
    parser.add_argument(
        "--baud",
        type=int,
        default=115200,
        help="Serial baud rate when using --serial (default: 115200)",
    )
    parser.add_argument(
        "--chunk-size",
        type=int,
        default=DEFAULT_CHUNK_SIZE,
        help=f"Max write chunk size in bytes (default: {DEFAULT_CHUNK_SIZE}, matches o65m euv_pty)",
    )
    parser.add_argument(
        "--chunk-delay-ms",
        type=float,
        default=DEFAULT_CHUNK_DELAY_MS,
        help=f"Inter-chunk pacing delay in ms (default: {DEFAULT_CHUNK_DELAY_MS})",
    )

    sub = parser.add_subparsers(dest="mode", required=True)

    probe_p = sub.add_parser(
        "probe",
        help="Send safe non-destructive probe sequence and classify response",
    )
    probe_p.add_argument(
        "--timeout",
        type=float,
        default=DEFAULT_PROBE_TIMEOUT,
        help=f"Total probe receive timeout in seconds (default: {DEFAULT_PROBE_TIMEOUT})",
    )

    shell_p = sub.add_parser(
        "shell",
        help="Interactive terminal bridge (exit with Ctrl-])",
    )
    shell_p.add_argument(
        "--log",
        metavar="FILE",
        help="Optional file path to capture received session bytes",
    )

    return parser


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)

    if args.bt_addr is not None:
        try:
            validate_bt_addr(args.bt_addr)
        except ValueError as exc:
            parser.error(str(exc))

    if args.channel < 1 or args.channel > 30:
        parser.error("--channel must be between 1 and 30")
    if args.chunk_size <= 0 or args.chunk_size > DEFAULT_CHUNK_SIZE:
        parser.error(f"--chunk-size must be between 1 and {DEFAULT_CHUNK_SIZE}")
    if args.chunk_delay_ms < 0:
        parser.error("--chunk-delay-ms must be non-negative")

    if args.serial:
        transport: Transport = open_serial_transport(args.serial, baud=args.baud)
    else:
        transport = open_rfcomm_transport(args.bt_addr, channel=args.channel)

    try:
        if args.mode == "probe":
            result = run_probe(
                transport,
                timeout=args.timeout,
                chunk_size=args.chunk_size,
                chunk_delay_s=args.chunk_delay_ms / 1000.0,
            )
            print(format_probe_report(result))
            return 0 if result.classification != "silent" else 2

        if args.mode == "shell":
            log_fh: Optional[BinaryIO] = None
            try:
                if args.log:
                    log_fh = open(args.log, "ab")
                return run_shell_bridge(
                    transport,
                    in_fd=sys.stdin.fileno(),
                    out_fd=sys.stdout.fileno(),
                    log_file=log_fh,
                    chunk_size=args.chunk_size,
                    chunk_delay_s=args.chunk_delay_ms / 1000.0,
                )
            finally:
                if log_fh is not None:
                    log_fh.close()
    finally:
        transport.close()
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
