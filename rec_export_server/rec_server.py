#!/usr/bin/env python3
"""
REDMI Watch 5 eSIM (o65m) High-Speed Voice Recording Receiver
Zero external dependencies (Python 3 standard library only — no Docker needed).

Handles stock o65m recorder filenames (`%lld` or `%lld-%02d` with no extension,
as well as `*.opus`) and automatically saves every received recording with a
`.opus` extension so mobile/desktop players and browsers play it directly.

Works directly on:
  - Android Termux: saves to ~/storage/downloads/WatchRecordings/
    and listens on 0.0.0.0:8768 (watch reaches it at http://127.0.0.1:8768
    directly over Xiaomi bt-net, even outdoors without Wi-Fi!)
  - Windows / macOS / Linux PC: saves to ./WatchRecordings/
    and listens on 0.0.0.0:8768 (watch reaches it at http://<PC_LAN_IP>:8768)

Usage:
  python3 rec_server.py
  python3 rec_server.py --port 8768 --dir ./my_recordings
"""

from __future__ import annotations

import argparse
import datetime as dt
import html
import os
import re
import socket
import sys
import time
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import quote, unquote


# Stock o65m recorder files are named "%lld" or "%lld-%02d" (no extension),
# e.g. "1734512345" or "1734512345-01". We also accept "*.opus".
SAFE_UPLOAD_RE = re.compile(r"^[A-Za-z0-9._-]{1,95}$")
SAFE_OPUS_RE = re.compile(r"^[A-Za-z0-9._-]{1,100}\.opus$", re.IGNORECASE)
DISALLOWED_NAMES = {"flag.bin", "flagtmp.bin"}


def detect_default_output_dir() -> Path:
    """Use Android Downloads folder automatically when running inside Termux."""
    termux_downloads = Path.home() / "storage" / "downloads"
    if termux_downloads.is_dir():
        return termux_downloads / "WatchRecordings"
    return Path.cwd() / "WatchRecordings"


def detect_lan_ips() -> list[str]:
    ips: list[str] = []
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("8.8.8.8", 80))
            ip = s.getsockname()[0]
            if ip and not ip.startswith("127."):
                ips.append(ip)
    except OSError:
        pass
    return ips


def format_size(num_bytes: int) -> str:
    if num_bytes >= 1024 * 1024:
        return f"{num_bytes / (1024 * 1024):.2f} MB"
    if num_bytes >= 1024:
        return f"{num_bytes / 1024:.1f} KB"
    return f"{num_bytes} B"


def normalize_upload_name(raw_name: str) -> str | None:
    """Validate incoming filename and ensure saved file ends with .opus."""
    if not raw_name or raw_name.startswith(".") or "/" in raw_name or "\\" in raw_name:
        return None
    if raw_name.lower() in DISALLOWED_NAMES:
        return None
    if not SAFE_UPLOAD_RE.match(raw_name):
        return None
    # Reject arbitrary non-audio extensions (e.g. .txt, .sh, .exe), while allowing
    # extensionless stock names ("%lld" / "%lld-%02d") and ".opus".
    if "." in raw_name and not raw_name.lower().endswith(".opus"):
        return None
    return raw_name if raw_name.lower().endswith(".opus") else f"{raw_name}.opus"


def is_safe_opus_name(name: str) -> bool:
    if not name or name.startswith(".") or "/" in name or "\\" in name:
        return False
    return bool(SAFE_OPUS_RE.match(name))


def make_handler(out_dir: Path):
    class RecHandler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt: str, *args) -> None:
            ts = dt.datetime.now().strftime("%H:%M:%S")
            sys.stdout.write(f"[{ts}] {self.address_string()} - {fmt % args}\n")
            sys.stdout.flush()

        def _send_text(self, status: int, body: str, content_type: str = "text/plain; charset=utf-8") -> None:
            raw = body.encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(raw)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(raw)

        def _handle_upload(self) -> None:
            path = self.path.split("?", 1)[0]
            if not path.startswith("/upload/"):
                self._send_text(HTTPStatus.NOT_FOUND, "ERR NOT_FOUND\n")
                return

            raw_name = unquote(path[len("/upload/"):]).strip()
            save_name = normalize_upload_name(raw_name)
            if not save_name:
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_FILENAME\n")
                return

            length_hdr = self.headers.get("Content-Length")
            transfer_enc = (self.headers.get("Transfer-Encoding") or "").lower()
            expect_hdr = (self.headers.get("Expect") or "").lower()
            if "100-continue" in expect_hdr:
                self.send_response_only(HTTPStatus.CONTINUE)
                self.end_headers()

            out_dir.mkdir(parents=True, exist_ok=True)
            final_path = out_dir / save_name
            tmp_path = out_dir / f".{save_name}.tmp.{os.getpid()}.{int(time.time() * 1000)}"

            t0 = time.monotonic()
            received = 0
            try:
                with tmp_path.open("wb") as f:
                    if length_hdr is not None:
                        remaining = int(length_hdr)
                        while remaining > 0:
                            chunk = self.rfile.read(min(65536, remaining))
                            if not chunk:
                                raise IOError("unexpected EOF during upload")
                            f.write(chunk)
                            received += len(chunk)
                            remaining -= len(chunk)
                    elif "chunked" in transfer_enc:
                        while True:
                            line = self.rfile.readline(65536)
                            if not line:
                                raise IOError("unexpected EOF in chunked header")
                            size_str = line.split(b";", 1)[0].strip()
                            chunk_size = int(size_str, 16)
                            if chunk_size == 0:
                                self.rfile.readline(65536)
                                break
                            left = chunk_size
                            while left > 0:
                                data = self.rfile.read(min(65536, left))
                                if not data:
                                    raise IOError("unexpected EOF in chunked body")
                                f.write(data)
                                received += len(data)
                                left -= len(data)
                            self.rfile.readline(65536)
                    else:
                        while True:
                            chunk = self.rfile.read(65536)
                            if not chunk:
                                break
                            f.write(chunk)
                            received += len(chunk)

                os.replace(tmp_path, final_path)
            except Exception as exc:
                try:
                    if tmp_path.exists():
                        tmp_path.unlink()
                except OSError:
                    pass
                self._send_text(HTTPStatus.INTERNAL_SERVER_ERROR, f"ERR WRITE_FAILED: {exc}\n")
                return

            elapsed = max(time.monotonic() - t0, 0.001)
            kbps = (received / 1024.0) / elapsed
            ts = dt.datetime.now().strftime("%H:%M:%S")
            print(
                f"[{ts}] [OK] 已接收 {save_name} ({format_size(received)}, "
                f"耗时 {elapsed:.2f}s, 速度 {kbps:.1f} KB/s) -> {final_path}",
                flush=True,
            )
            self._send_text(HTTPStatus.OK, f"OK {save_name} {received}\n")

        def do_PUT(self) -> None:
            self._handle_upload()

        def do_POST(self) -> None:
            self._handle_upload()

        def do_GET(self) -> None:
            path = self.path.split("?", 1)[0]
            if path == "/health":
                self._send_text(HTTPStatus.OK, "OK rec_server\n")
                return

            if path.startswith("/files/"):
                raw_name = unquote(path[len("/files/"):]).strip()
                if not is_safe_opus_name(raw_name):
                    self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_FILENAME\n")
                    return
                target = out_dir / raw_name
                if not target.is_file():
                    self._send_text(HTTPStatus.NOT_FOUND, "ERR NOT_FOUND\n")
                    return
                size = target.stat().st_size
                self.send_response(HTTPStatus.OK)
                self.send_header("Content-Type", "audio/ogg")
                self.send_header("Content-Length", str(size))
                self.send_header("Content-Disposition", f'inline; filename="{raw_name}"')
                self.send_header("Connection", "close")
                self.end_headers()
                with target.open("rb") as f:
                    while True:
                        buf = f.read(65536)
                        if not buf:
                            break
                        self.wfile.write(buf)
                return

            if path == "/" or path == "/index.html":
                out_dir.mkdir(parents=True, exist_ok=True)
                files = sorted(
                    [p for p in out_dir.iterdir() if p.is_file() and is_safe_opus_name(p.name)],
                    key=lambda p: p.stat().st_mtime,
                    reverse=True,
                )
                rows = []
                for p in files:
                    st = p.stat()
                    mtime = dt.datetime.fromtimestamp(st.st_mtime).strftime("%Y-%m-%d %H:%M:%S")
                    safe_disp = html.escape(p.name)
                    safe_url = "/files/" + quote(p.name)
                    rows.append(
                        f'<div class="card">'
                        f'<div class="meta"><strong>{safe_disp}</strong>'
                        f'<span>{format_size(st.st_size)} · {mtime}</span></div>'
                        f'<audio controls preload="none" src="{safe_url}"></audio>'
                        f'<div class="actions"><a class="btn" href="{safe_url}" download="{safe_disp}">下载录音</a></div>'
                        f'</div>'
                    )
                empty_html = (
                    '<div class="empty">还没有收到录音文件。<br>'
                    '请在手表打开 <strong>Canopus Manager → 录音导出 → 一键高速导出全部录音</strong>。</div>'
                    if not rows
                    else "\n".join(rows)
                )
                page = f"""<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>REDMI Watch 5 录音高速接收端</title>
<style>
  body {{ font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
         background: #0f172a; color: #e2e8f0; margin: 0; padding: 16px; }}
  .wrap {{ max-width: 720px; margin: 0 auto; }}
  h1 {{ font-size: 20px; margin: 0 0 6px; }}
  .sub {{ color: #94a3b8; font-size: 13px; margin-bottom: 16px; word-break: break-all; }}
  .card {{ background: #1e293b; border-radius: 12px; padding: 14px; margin-bottom: 12px; }}
  .meta {{ display: flex; justify-content: space-between; gap: 8px; flex-wrap: wrap;
           margin-bottom: 10px; font-size: 14px; }}
  .meta span {{ color: #94a3b8; font-size: 12px; }}
  audio {{ width: 100%; height: 40px; }}
  .actions {{ margin-top: 8px; text-align: right; }}
  .btn {{ display: inline-block; background: #2563eb; color: #fff; text-decoration: none;
          padding: 6px 12px; border-radius: 8px; font-size: 13px; }}
  .empty {{ background: #1e293b; border-radius: 12px; padding: 24px; text-align: center;
            color: #94a3b8; line-height: 1.7; }}
</style>
</head>
<body>
<div class="wrap">
  <h1>REDMI Watch 5 eSIM 录音高速接收端</h1>
  <div class="sub">保存目录：{html.escape(str(out_dir))} · 共 {len(files)} 条录音（刷新页面查看最新）</div>
  {empty_html}
</div>
</body>
</html>
"""
                self._send_text(HTTPStatus.OK, page, "text/html; charset=utf-8")
                return

            self._send_text(HTTPStatus.NOT_FOUND, "ERR NOT_FOUND\n")

    return RecHandler


def main() -> int:
    parser = argparse.ArgumentParser(
        description="REDMI Watch 5 eSIM (o65m) High-Speed bt-net Voice Recording Receiver"
    )
    parser.add_argument("--host", default="0.0.0.0", help="Bind address (default: 0.0.0.0)")
    parser.add_argument("--port", type=int, default=8768, help="Listen port (default: 8768)")
    parser.add_argument(
        "--dir",
        default="",
        help="Output directory for .opus files (auto-detects Termux Downloads or ./WatchRecordings)",
    )
    args = parser.parse_args()

    out_dir = Path(args.dir).expanduser().resolve() if args.dir else detect_default_output_dir()
    out_dir.mkdir(parents=True, exist_ok=True)

    server = ThreadingHTTPServer((args.host, args.port), make_handler(out_dir))
    lan_ips = detect_lan_ips()

    print("=" * 60)
    print("  REDMI Watch 5 eSIM 录音高速接收端已启动 (零依赖 Python 版)")
    print("=" * 60)
    print(f"  保存目录 : {out_dir}")
    print(f"  监听端口 : {args.host}:{args.port}")
    print(f"  手机 Termux 本机地址 : http://127.0.0.1:{args.port}  (手表默认即为此地址！)")
    for ip in lan_ips:
        print(f"  局域网 / 电脑地址    : http://{ip}:{args.port}")
    print("  浏览器试听/下载      : 打开上面的地址即可直接播放已收到的录音")
    print("  按 Ctrl+C 停止服务")
    print("=" * 60, flush=True)

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n服务已停止。")
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
