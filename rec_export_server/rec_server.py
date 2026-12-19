#!/usr/bin/env python3
"""
REDMI Watch 5 eSIM (o65m) Plain-HTTP bt-net Media & Recording Hub
Zero external dependencies (Python 3 standard library only — no Docker needed).

Capabilities:
  1. High-speed Voice Recording Receiver (`PUT/POST /upload/<name>`, `GET /files/<name>`):
     Handles stock o65m recorder filenames (`%lld` or `%lld-%02d` with no extension,
     as well as `*.opus`) and saves every received recording with a `.opus` extension.
  2. Plain-HTTP Video Host (`GET/HEAD /videos/<name>`, `GET /videos.json`):
     Serves local H.264/AAC `.mp4`/`.m4v`/`.mov`/`.ts`/`.m3u8` files with HTTP Range
     (206 Partial Content) support so the watch `video_player` can pull or stream
     videos over bt-net without TLS overhead.
  3. Plain-HTTP TLS-Offload Relay (`GET/HEAD /proxy?url=<https_url>`):
     Offloads HTTPS/TLS handshakes and decryption from the watch's Cortex-M55 onto
     the phone/PC so public HTTPS video streams (e.g. Bilibili MP4/HLS) can be fetched
     by the watch over plain HTTP (`http://127.0.0.1:8768/proxy?url=...`).
     Restricted to loopback (`127.0.0.1` / `::1`) by default; pass `--allow-lan-proxy`
     to allow LAN watch connections.

Works directly on:
  - Android Termux:
      Recordings -> ~/storage/downloads/WatchRecordings/
      Videos     -> ~/storage/downloads/WatchVideos/
      Watch reaches it at http://127.0.0.1:8768 directly over Xiaomi bt-net!
  - Windows / macOS / Linux PC:
      Recordings -> ./WatchRecordings/
      Videos     -> ./WatchVideos/
      Watch reaches it at http://<PC_LAN_IP>:8768

Usage:
  python3 rec_server.py
  python3 rec_server.py --port 8768 --dir ./my_recordings --video-dir ./my_videos
  python3 rec_server.py --allow-lan-proxy
"""

from __future__ import annotations

import argparse
import datetime as dt
import html
import json
import os
import re
import socket
import sys
import time
import urllib.error
import urllib.request
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, quote, unquote, urlparse


# Stock o65m recorder files are named "%lld" or "%lld-%02d" (no extension),
# e.g. "1734512345" or "1734512345-01". We also accept "*.opus".
SAFE_UPLOAD_RE = re.compile(r"^[A-Za-z0-9._-]{1,95}$")
SAFE_OPUS_RE = re.compile(r"^[A-Za-z0-9._-]{1,100}\.opus$", re.IGNORECASE)
DISALLOWED_NAMES = {"flag.bin", "flagtmp.bin"}

VIDEO_CONTENT_TYPES = {
    ".mp4": "video/mp4",
    ".m4v": "video/mp4",
    ".mov": "video/quicktime",
    ".ts": "video/mp2t",
    ".m3u8": "application/vnd.apple.mpegurl",
}
RANGE_RE = re.compile(r"^bytes=(\d*)-(\d*)$")
PROXY_FWD_REQ_HEADERS = ("Range", "Referer", "User-Agent", "Cookie", "Accept")
PROXY_FWD_RESP_HEADERS = (
    "Content-Type",
    "Content-Length",
    "Content-Range",
    "Accept-Ranges",
    "ETag",
    "Last-Modified",
)


def detect_default_output_dir() -> Path:
    """Use Android Downloads folder automatically when running inside Termux."""
    termux_downloads = Path.home() / "storage" / "downloads"
    if termux_downloads.is_dir():
        return termux_downloads / "WatchRecordings"
    return Path.cwd() / "WatchRecordings"


def detect_default_video_dir() -> Path:
    """Use Android Downloads/WatchVideos automatically when running inside Termux."""
    termux_downloads = Path.home() / "storage" / "downloads"
    if termux_downloads.is_dir():
        return termux_downloads / "WatchVideos"
    return Path.cwd() / "WatchVideos"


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


def is_safe_video_name(name: str) -> bool:
    if not name or name.startswith(".") or "/" in name or "\\" in name or ".." in name:
        return False
    return Path(name).suffix.lower() in VIDEO_CONTENT_TYPES


def parse_byte_range(range_header: str, file_size: int) -> tuple[int, int] | None:
    """Parse single HTTP Range header; returns inclusive (start, end) or None if invalid."""
    m = RANGE_RE.match(range_header.strip())
    if not m or file_size <= 0:
        return None
    start_s, end_s = m.group(1), m.group(2)
    if not start_s and not end_s:
        return None
    if not start_s:
        suffix = int(end_s)
        if suffix <= 0:
            return None
        start = max(0, file_size - suffix)
        end = file_size - 1
    else:
        start = int(start_s)
        end = int(end_s) if end_s else file_size - 1
        if start >= file_size:
            return None
        end = min(end, file_size - 1)
    if start > end:
        return None
    return start, end


def parse_content_range(header_val: str | None) -> tuple[int, int, int] | None:
    """Parse HTTP Content-Range: bytes <start>-<end>/<total>."""
    if not header_val:
        return None
    val = header_val.strip()
    if not val.lower().startswith("bytes "):
        return None
    spec = val[6:].strip()
    if "/" not in spec:
        return None
    rng_part, total_str = spec.split("/", 1)
    if "-" not in rng_part:
        return None
    start_s, end_s = rng_part.split("-", 1)
    try:
        start = int(start_s.strip())
        end = int(end_s.strip())
        total = int(total_str.strip())
    except ValueError:
        return None
    if start < 0 or end < start or total <= 0 or end >= total:
        return None
    return start, end, total


def is_loopback_client(ip: str) -> bool:
    return ip in ("127.0.0.1", "::1", "::ffff:127.0.0.1")


def make_handler(
    out_dir: Path,
    video_dir: Path | None = None,
    allow_lan_proxy: bool = False,
):
    resolved_video_dir = video_dir if video_dir is not None else out_dir.parent / "WatchVideos"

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

        def _serve_video(self, raw_name: str, head_only: bool = False) -> None:
            if not is_safe_video_name(raw_name):
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_VIDEO_NAME\n")
                return
            target = resolved_video_dir / raw_name
            if not target.is_file():
                self._send_text(HTTPStatus.NOT_FOUND, "ERR NOT_FOUND\n")
                return

            size = target.stat().st_size
            ctype = VIDEO_CONTENT_TYPES.get(target.suffix.lower(), "application/octet-stream")
            range_hdr = self.headers.get("Range")

            if range_hdr:
                parsed = parse_byte_range(range_hdr, size)
                if parsed is None:
                    self.send_response(HTTPStatus.REQUESTED_RANGE_NOT_SATISFIABLE)
                    self.send_header("Content-Range", f"bytes */{size}")
                    self.send_header("Content-Length", "0")
                    self.send_header("Connection", "close")
                    self.end_headers()
                    return
                start, end = parsed
                length = end - start + 1
                self.send_response(HTTPStatus.PARTIAL_CONTENT)
                self.send_header("Content-Range", f"bytes {start}-{end}/{size}")
            else:
                start, end = 0, max(0, size - 1)
                length = size
                self.send_response(HTTPStatus.OK)

            self.send_header("Content-Type", ctype)
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Length", str(length))
            self.send_header("Connection", "close")
            self.end_headers()
            if head_only or length == 0:
                return

            t0 = time.monotonic()
            sent = 0
            try:
                with target.open("rb") as f:
                    if start > 0:
                        f.seek(start)
                    remaining = length
                    while remaining > 0:
                        buf = f.read(min(65536, remaining))
                        if not buf:
                            break
                        self.wfile.write(buf)
                        sent += len(buf)
                        remaining -= len(buf)
            except (BrokenPipeError, ConnectionResetError):
                return
            elapsed = max(time.monotonic() - t0, 0.001)
            kbps = (sent / 1024.0) / elapsed
            ts = dt.datetime.now().strftime("%H:%M:%S")
            print(
                f"[{ts}] [VIDEO] 已发送 {raw_name} ({format_size(sent)}, "
                f"耗时 {elapsed:.2f}s, 速度 {kbps:.1f} KB/s)",
                flush=True,
            )

        def _handle_proxy(self, head_only: bool = False) -> None:
            client_ip = self.client_address[0]
            if not allow_lan_proxy and not is_loopback_client(client_ip):
                self._send_text(
                    HTTPStatus.FORBIDDEN,
                    "ERR PROXY_LOOPBACK_ONLY (restart with --allow-lan-proxy for LAN)\n",
                )
                return

            qs = parse_qs(urlparse(self.path).query)
            target_url = (qs.get("url") or [""])[0].strip()
            parsed = urlparse(target_url)
            if parsed.scheme not in ("http", "https") or not parsed.netloc:
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR INVALID_PROXY_URL\n")
                return

            req_headers = {}
            for hdr in PROXY_FWD_REQ_HEADERS:
                val = self.headers.get(hdr)
                if val:
                    req_headers[hdr] = val

            req = urllib.request.Request(
                target_url,
                headers=req_headers,
                method="HEAD" if head_only else "GET",
            )
            try:
                with urllib.request.urlopen(req, timeout=30) as resp:
                    self.send_response(resp.status)
                    for hdr in PROXY_FWD_RESP_HEADERS:
                        val = resp.headers.get(hdr)
                        if val is not None:
                            self.send_header(hdr, val)
                    self.send_header("Connection", "close")
                    self.end_headers()
                    if head_only:
                        return
                    while True:
                        chunk = resp.read(65536)
                        if not chunk:
                            break
                        self.wfile.write(chunk)
            except urllib.error.HTTPError as exc:
                self._send_text(exc.code, f"ERR UPSTREAM_HTTP_{exc.code}\n")
            except (BrokenPipeError, ConnectionResetError):
                return
            except Exception as exc:
                self._send_text(HTTPStatus.BAD_GATEWAY, f"ERR PROXY_FAILED: {exc}\n")

        def _handle_upload_status(self) -> None:
            parsed = urlparse(self.path)
            path = parsed.path
            raw_name = unquote(path[len("/upload_status/"):]).strip()
            save_name = normalize_upload_name(raw_name)
            if not save_name:
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_FILENAME\n")
                return

            qs = parse_qs(parsed.query)
            expected_size: int | None = None
            size_vals = qs.get("size")
            if size_vals and size_vals[0].strip():
                try:
                    expected_size = int(size_vals[0].strip())
                    if expected_size < 0:
                        expected_size = None
                except ValueError:
                    expected_size = None

            out_dir.mkdir(parents=True, exist_ok=True)
            final_path = out_dir / save_name
            part_path = out_dir / f".{save_name}.part"

            if final_path.is_file():
                fsz = final_path.stat().st_size
                if expected_size is None or fsz == expected_size:
                    self._send_text(HTTPStatus.OK, f"DONE {fsz}\n")
                    return

            if part_path.is_file():
                psz = part_path.stat().st_size
                if expected_size is not None and psz >= expected_size:
                    try:
                        part_path.unlink()
                    except OSError:
                        pass
                    self._send_text(HTTPStatus.OK, "NONE 0\n")
                    return
                if psz > 0:
                    self._send_text(HTTPStatus.OK, f"PARTIAL {psz}\n")
                    return

            self._send_text(HTTPStatus.OK, "NONE 0\n")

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
            content_range_hdr = self.headers.get("Content-Range")
            cr: tuple[int, int, int] | None = None
            if content_range_hdr is not None:
                cr = parse_content_range(content_range_hdr)
                if cr is None:
                    self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_CONTENT_RANGE\n")
                    return

            out_dir.mkdir(parents=True, exist_ok=True)
            final_path = out_dir / save_name
            part_path = out_dir / f".{save_name}.part"

            resume_start = 0
            if cr is not None:
                start, end, total = cr
                cur_part_size = part_path.stat().st_size if part_path.is_file() else 0
                if start > cur_part_size:
                    self._send_text(
                        HTTPStatus.REQUESTED_RANGE_NOT_SATISFIABLE,
                        f"ERR RANGE_GAP {cur_part_size}\n",
                    )
                    return
                resume_start = start

            if "100-continue" in expect_hdr:
                self.send_response_only(HTTPStatus.CONTINUE)
                self.end_headers()

            t0 = time.monotonic()
            received = 0
            try:
                open_mode = "r+b" if (resume_start > 0 and part_path.is_file()) else "wb"
                with part_path.open(open_mode) as f:
                    if resume_start > 0:
                        f.seek(resume_start)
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
                    f.flush()

                if cr is not None:
                    start, end, total = cr
                    if start + received != end + 1:
                        raise IOError("short body for Content-Range")
                    if end + 1 < total:
                        elapsed = max(time.monotonic() - t0, 0.001)
                        kbps = (received / 1024.0) / elapsed
                        ts = dt.datetime.now().strftime("%H:%M:%S")
                        print(
                            f"[{ts}] [PART] 续传分片 {save_name} ({format_size(end + 1)}/{format_size(total)}, "
                            f"本次 {format_size(received)}, 速度 {kbps:.1f} KB/s)",
                            flush=True,
                        )
                        self._send_text(HTTPStatus.OK, f"OK_PARTIAL {save_name} {end + 1}/{total}\n")
                        return
                    total_written = total
                else:
                    total_written = received

                os.replace(part_path, final_path)
            except Exception as exc:
                try:
                    if part_path.is_file() and part_path.stat().st_size == 0:
                        part_path.unlink()
                except OSError:
                    pass
                self._send_text(HTTPStatus.INTERNAL_SERVER_ERROR, f"ERR WRITE_FAILED: {exc}\n")
                return

            elapsed = max(time.monotonic() - t0, 0.001)
            kbps = (received / 1024.0) / elapsed
            ts = dt.datetime.now().strftime("%H:%M:%S")
            tag = "已续传完成" if resume_start > 0 else "已接收"
            print(
                f"[{ts}] [OK] {tag} {save_name} ({format_size(total_written)}, "
                f"本次 {format_size(received)}, 耗时 {elapsed:.2f}s, 速度 {kbps:.1f} KB/s) -> {final_path}",
                flush=True,
            )
            self._send_text(HTTPStatus.OK, f"OK {save_name} {total_written}\n")

        def do_PUT(self) -> None:
            self._handle_upload()

        def do_POST(self) -> None:
            self._handle_upload()

        def do_HEAD(self) -> None:
            path = self.path.split("?", 1)[0]
            if path.startswith("/videos/"):
                raw_name = unquote(path[len("/videos/"):]).strip()
                self._serve_video(raw_name, head_only=True)
                return
            if path == "/proxy":
                self._handle_proxy(head_only=True)
                return
            self._send_text(HTTPStatus.NOT_FOUND, "")

        def do_GET(self) -> None:
            path = self.path.split("?", 1)[0]
            if path == "/health":
                self._send_text(HTTPStatus.OK, "OK rec_server\n")
                return

            if path.startswith("/upload_status/"):
                self._handle_upload_status()
                return

            if path == "/proxy":
                self._handle_proxy(head_only=False)
                return

            if path == "/videos.json":
                resolved_video_dir.mkdir(parents=True, exist_ok=True)
                vids = sorted(
                    [p for p in resolved_video_dir.iterdir() if p.is_file() and is_safe_video_name(p.name)],
                    key=lambda p: p.stat().st_mtime,
                    reverse=True,
                )
                payload = {
                    "video_dir": str(resolved_video_dir),
                    "videos": [
                        {
                            "name": p.name,
                            "size": p.stat().st_size,
                            "url": "/videos/" + quote(p.name),
                        }
                        for p in vids
                    ],
                }
                self._send_text(
                    HTTPStatus.OK,
                    json.dumps(payload, ensure_ascii=False, indent=2) + "\n",
                    "application/json; charset=utf-8",
                )
                return

            if path.startswith("/videos/"):
                raw_name = unquote(path[len("/videos/"):]).strip()
                self._serve_video(raw_name, head_only=False)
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
                resolved_video_dir.mkdir(parents=True, exist_ok=True)
                files = sorted(
                    [p for p in out_dir.iterdir() if p.is_file() and is_safe_opus_name(p.name)],
                    key=lambda p: p.stat().st_mtime,
                    reverse=True,
                )
                vids = sorted(
                    [p for p in resolved_video_dir.iterdir() if p.is_file() and is_safe_video_name(p.name)],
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

                vid_rows = []
                host_hdr = html.escape(self.headers.get("Host") or "127.0.0.1:8768")
                for p in vids:
                    st = p.stat()
                    mtime = dt.datetime.fromtimestamp(st.st_mtime).strftime("%Y-%m-%d %H:%M:%S")
                    safe_disp = html.escape(p.name)
                    safe_url = "/videos/" + quote(p.name)
                    full_http = f"http://{host_hdr}{safe_url}"
                    vid_rows.append(
                        f'<div class="card">'
                        f'<div class="meta"><strong>{safe_disp}</strong>'
                        f'<span>{format_size(st.st_size)} · {mtime}</span></div>'
                        f'<div class="url-line">明文直链：<code>{html.escape(full_http)}</code></div>'
                        f'<div class="actions"><a class="btn" href="{safe_url}">打开/下载</a></div>'
                        f'</div>'
                    )
                empty_vid_html = (
                    f'<div class="empty">暂无待传视频。<br>'
                    f'把 H.264/AAC 的 <code>.mp4</code> 放进 <code>{html.escape(str(resolved_video_dir))}</code>，'
                    f'手表即可通过明文 HTTP 满速拉取或边下边播（零 TLS 开销）。</div>'
                    if not vid_rows
                    else "\n".join(vid_rows)
                )

                page = f"""<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>REDMI Watch 5 明文高速传输中转站</title>
<style>
  body {{ font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
         background: #0f172a; color: #e2e8f0; margin: 0; padding: 16px; }}
  .wrap {{ max-width: 720px; margin: 0 auto; }}
  h1 {{ font-size: 20px; margin: 0 0 6px; }}
  h2 {{ font-size: 16px; margin: 22px 0 10px; color: #38bdf8; }}
  .sub {{ color: #94a3b8; font-size: 13px; margin-bottom: 12px; word-break: break-all; }}
  .card {{ background: #1e293b; border-radius: 12px; padding: 14px; margin-bottom: 12px; }}
  .meta {{ display: flex; justify-content: space-between; gap: 8px; flex-wrap: wrap;
           margin-bottom: 10px; font-size: 14px; }}
  .meta span {{ color: #94a3b8; font-size: 12px; }}
  .url-line {{ font-size: 12px; color: #cbd5e1; word-break: break-all; margin-bottom: 8px; }}
  code {{ background: #0f172a; padding: 2px 6px; border-radius: 4px; }}
  audio {{ width: 100%; height: 40px; }}
  .actions {{ margin-top: 8px; text-align: right; }}
  .btn {{ display: inline-block; background: #2563eb; color: #fff; text-decoration: none;
          padding: 6px 12px; border-radius: 8px; font-size: 13px; }}
  .empty {{ background: #1e293b; border-radius: 12px; padding: 20px; text-align: center;
            color: #94a3b8; line-height: 1.7; }}
</style>
</head>
<body>
<div class="wrap">
  <h1>REDMI Watch 5 eSIM 明文高速传输中转站</h1>
  <h2>一、已接收录音（共 {len(files)} 条）</h2>
  <div class="sub">保存目录：{html.escape(str(out_dir))}</div>
  {empty_html}
  <h2>二、明文高速视频源（共 {len(vids)} 个）</h2>
  <div class="sub">视频目录：{html.escape(str(resolved_video_dir))} · 支持 Range 断点续传与零 TLS 边下边播</div>
  {empty_vid_html}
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
        description="REDMI Watch 5 eSIM (o65m) Plain-HTTP bt-net Recording & Video Hub"
    )
    parser.add_argument("--host", default="0.0.0.0", help="Bind address (default: 0.0.0.0)")
    parser.add_argument("--port", type=int, default=8768, help="Listen port (default: 8768)")
    parser.add_argument(
        "--dir",
        default="",
        help="Output directory for .opus files (auto-detects Termux Downloads or ./WatchRecordings)",
    )
    parser.add_argument(
        "--video-dir",
        default="",
        help="Directory of local .mp4/.m3u8 videos served over plain HTTP /videos/ (auto-detects Termux WatchVideos or ./WatchVideos)",
    )
    parser.add_argument(
        "--allow-lan-proxy",
        action="store_true",
        help="Allow LAN clients (not only 127.0.0.1) to use /proxy TLS-offload endpoint",
    )
    args = parser.parse_args()

    out_dir = Path(args.dir).expanduser().resolve() if args.dir else detect_default_output_dir()
    video_dir = Path(args.video_dir).expanduser().resolve() if args.video_dir else detect_default_video_dir()
    out_dir.mkdir(parents=True, exist_ok=True)
    video_dir.mkdir(parents=True, exist_ok=True)

    server = ThreadingHTTPServer(
        (args.host, args.port),
        make_handler(out_dir, video_dir=video_dir, allow_lan_proxy=args.allow_lan_proxy),
    )
    lan_ips = detect_lan_ips()

    print("=" * 64)
    print("  REDMI Watch 5 eSIM 明文高速传输中转站已启动 (零依赖 Python 版)")
    print("=" * 64)
    print(f"  录音保存目录 : {out_dir}")
    print(f"  视频托管目录 : {video_dir}")
    print(f"  监听端口     : {args.host}:{args.port}")
    print(f"  手机 Termux  : http://127.0.0.1:{args.port}  (手表默认地址，零 TLS 开销)")
    print(f"  视频直链前缀 : http://127.0.0.1:{args.port}/videos/<文件名>.mp4")
    proxy_scope = "局域网 + 本机" if args.allow_lan_proxy else "仅本机 127.0.0.1 (Termux bt-net)"
    print(f"  TLS 卸载反代 : http://127.0.0.1:{args.port}/proxy?url=<HTTPS地址> ({proxy_scope})")
    for ip in lan_ips:
        print(f"  局域网 / PC  : http://{ip}:{args.port}")
    print("  按 Ctrl+C 停止服务")
    print("=" * 64, flush=True)

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n服务已停止。")
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
