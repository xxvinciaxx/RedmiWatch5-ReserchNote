#!/usr/bin/env python3
"""
debug_server.py — Zero-dependency HTTP staging + Reverse-TCP console for o65m `debug_agent.wasm`.

Starts:
  1. HTTP staging server (`--stage-port 9998`): serves `/debug/bundle` so the
     standalone Debug Bridge QuickApp (`com.dbg.o65m`) can download `boot.sh`,
     `debug_target.txt`, and `debug_agent.wasm` to `/data/quickapp/files/com.dbg.o65m/` in one tap.
  2. Reverse-TCP listener (`--port 9999`): accepts outbound connections from the
     watch running `iwasm --interp .../debug_agent.wasm` over `bt-net`/`tun0` or Wi-Fi.

Usage:
    python3 debug_bridge/debug_server.py --host 0.0.0.0 --port 9999 --stage-port 9998
"""

import argparse
import base64
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
import socket
import sys
import threading
import time

END_MARKER = b"---END---\n"
DEFAULT_WASM_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "debug_agent.wasm")


def detect_lan_ip() -> str:
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("8.8.8.8", 80))
            return s.getsockname()[0]
    except OSError:
        return "127.0.0.1"


def build_boot_sh(one_shot: bool = False) -> str:
    if one_shot:
        return (
            "# One-shot anti-bootloop guard: consume boot.sh before running experimental agent\n"
            "mv /data/quickapp/files/com.dbg.o65m/boot.sh /data/quickapp/files/com.dbg.o65m/boot.sh.ran\n"
            'echo "boot.sh start (one-shot)" > /data/quickapp/files/com.dbg.o65m/boot.log\n'
            "sleep 15\n"
            "iwasm --interp --heap-size=16384 /data/quickapp/files/com.dbg.o65m/debug_agent.wasm "
            ">> /data/quickapp/files/com.dbg.o65m/boot.log &\n"
        )
    # Persistent standby-first debug_agent (kill-switch: /data/no_debug).
    # Keeps <= 2 nested `if` levels for NuttX NSH (CONFIG_NSH_NESTDEPTH=3).
    return (
        "# Persistent Debug Bridge autostart (kill-switch: /data/no_debug)\n"
        'echo "boot.sh start" > /data/quickapp/files/com.dbg.o65m/boot.log\n'
        "sleep 15\n"
        "if [ ! -f /data/no_debug ]; then\n"
        "  if [ -f /data/quickapp/files/com.dbg.o65m/debug_agent.wasm ]; then\n"
        "    iwasm --interp --heap-size=16384 /data/quickapp/files/com.dbg.o65m/debug_agent.wasm "
        ">> /data/quickapp/files/com.dbg.o65m/boot.log &\n"
        "  fi\n"
        "fi\n"
    )


def make_stage_handler(wasm_path: str, tcp_port: int, override_host: str | None, one_shot: bool = False):
    class StageHandler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt: str, *args) -> None:
            pass

        def _send_json(self, code: int, obj: dict) -> None:
            body = json.dumps(obj, ensure_ascii=False).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self) -> None:
            if self.path == "/health":
                self._send_json(200, {"status": "ok", "wasmExists": os.path.isfile(wasm_path)})
                return
            if self.path == "/debug/bundle":
                if not os.path.isfile(wasm_path):
                    self._send_json(404, {"error": f"wasm not found: {wasm_path}"})
                    return
                with open(wasm_path, "rb") as f:
                    wasm_bytes = f.read()
                req_host = (self.headers.get("Host") or "").split(":")[0].strip()
                target_ip = override_host or req_host or detect_lan_ip()
                target = f"{target_ip}:{tcp_port}"
                print(
                    f"[stage] Watch {self.client_address[0]} fetched debug bundle "
                    f"(wasm={len(wasm_bytes)}B, target={target}, one_shot={one_shot})",
                    flush=True,
                )
                self._send_json(200, {
                    "bootSh": build_boot_sh(one_shot=one_shot),
                    "target": target,
                    "wasmB64": base64.b64encode(wasm_bytes).decode("ascii"),
                })
                return
            self._send_json(404, {"error": "not found"})

    return StageHandler


def recv_until_marker(conn: socket.socket) -> str:
    buf = bytearray()
    while True:
        chunk = conn.recv(4096)
        if not chunk:
            raise ConnectionResetError("EOF from watch")
        buf.extend(chunk)
        if END_MARKER in buf:
            idx = buf.index(END_MARKER)
            return buf[:idx].decode("utf-8", errors="replace")


def run_cmd(conn: socket.socket, cmd: str, log_fn) -> str:
    conn.sendall((cmd + "\n").encode("utf-8"))
    out = recv_until_marker(conn)
    log_fn(f"o65m> {cmd}")
    if out:
        log_fn(out.rstrip("\n"))
    return out


def main() -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(line_buffering=True)

    p = argparse.ArgumentParser(description="HTTP staging + Reverse-TCP debug console for o65m")
    p.add_argument("--host", default="0.0.0.0", help="Bind address (default: 0.0.0.0)")
    p.add_argument("--port", type=int, default=9999, help="Reverse-TCP listen port (default: 9999)")
    p.add_argument("--stage-port", type=int, default=9998, help="HTTP staging port (default: 9998, 0 disables)")
    p.add_argument("--wasm", default=DEFAULT_WASM_PATH, help="Path to compiled debug_agent.wasm")
    p.add_argument("--target-host", default=None, help="Override target IP written into debug_target.txt")
    p.add_argument("--one-shot", action="store_true", help="Serve one-shot boot.sh (renames to boot.sh.ran on boot)")
    p.add_argument("--auto-probe", action="store_true", help="Run diagnostic NSH commands automatically on connect")
    p.add_argument("--daemon", action="store_true", help="Poll /tmp/o65m_cmd.queue instead of reading stdin")
    p.add_argument("--keepalive", type=float, default=5.0, help="Silent ping interval in seconds during daemon idle (0 disables)")
    p.add_argument("--log-file", default=None, help="Optional transcript log file")
    args = p.parse_args()

    def log(msg: str) -> None:
        print(msg, flush=True)
        if args.log_file:
            with open(args.log_file, "a", encoding="utf-8") as lf:
                lf.write(msg + "\n")

    lan_ip = args.target_host or detect_lan_ip()
    stage_srv = None
    if args.stage_port > 0:
        stage_srv = ThreadingHTTPServer(
            (args.host, args.stage_port),
            make_stage_handler(args.wasm, args.port, args.target_host, one_shot=args.one_shot),
        )
        threading.Thread(target=stage_srv.serve_forever, name="debug-stage", daemon=True).start()
        log(f"[debug_stage] HTTP bundle ready at http://{lan_ip}:{args.stage_port}/debug/bundle")

    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((args.host, args.port))
    srv.listen(2)
    log(f"[debug_server] Reverse-TCP listening on {args.host}:{args.port} (watch connects to {lan_ip}:{args.port})")

    interactive = (not args.daemon) and sys.stdin is not None and sys.stdin.isatty()
    cmd_fifo = "/tmp/o65m_cmd.queue"

    try:
        while True:
            conn, addr = srv.accept()
            conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            conn.settimeout(15.0)
            log(f"[debug_server] Watch connected from {addr[0]}:{addr[1]} at {time.strftime('%Y-%m-%d %H:%M:%S')}")
            current_cmd = "<handshake>"
            try:
                banner = recv_until_marker(conn)
                if banner.strip():
                    log(banner.strip())
                last_io = time.monotonic()

                if args.auto_probe:
                    for probe in [
                        "ping",
                        "read /data/quickapp/files/com.dbg.o65m/boot.log",
                        "uname -a",
                        "free",
                        "df",
                        "ifconfig",
                        "ls -l /",
                        "ps",
                    ]:
                        current_cmd = probe
                        run_cmd(conn, probe, log)
                        last_io = time.monotonic()

                if interactive:
                    while True:
                        try:
                            cmd = input("o65m> ").strip()
                        except (EOFError, KeyboardInterrupt):
                            log("\n[debug_server] Closing session.")
                            return 0
                        if not cmd:
                            continue
                        if cmd == "quit":
                            conn.sendall(b"quit\n")
                            log("[debug_server] Sent quit to watch agent.")
                            break
                        current_cmd = cmd
                        run_cmd(conn, cmd, log)
                        last_io = time.monotonic()
                else:
                    # Non-interactive daemon mode: drain queue immediately and keep bt-net NAT warm
                    while True:
                        if os.path.isfile(cmd_fifo):
                            with open(cmd_fifo, "r+", encoding="utf-8") as qf:
                                cmds = [line.strip() for line in qf.readlines() if line.strip()]
                                qf.seek(0)
                                qf.truncate()
                            for c in cmds:
                                current_cmd = c
                                if c == "quit":
                                    conn.sendall(b"quit\n")
                                    break
                                run_cmd(conn, c, log)
                                last_io = time.monotonic()
                        if args.keepalive > 0 and (time.monotonic() - last_io) >= args.keepalive:
                            current_cmd = "<keepalive ping>"
                            conn.sendall(b"ping\n")
                            recv_until_marker(conn)
                            last_io = time.monotonic()
                        time.sleep(0.2)
            except (ConnectionResetError, BrokenPipeError, TimeoutError, OSError) as e:
                log(f"[debug_server] Watch disconnected during {current_cmd} ({e}); waiting for reconnect...")
            finally:
                conn.close()
    finally:
        srv.close()
        if stage_srv:
            stage_srv.shutdown()
            stage_srv.server_close()


if __name__ == "__main__":
    raise SystemExit(main())
