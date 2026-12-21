"""Build the HyperOS 4 incremental packages and verify their v2.x+ compatible resource bases."""

from __future__ import annotations

import argparse
import json
import re
import struct
import subprocess
import tempfile
import urllib.request
import zipfile
from pathlib import Path
from typing import Callable

from scripts.build_incremental_ota import build_incremental_ota
from scripts.stage_pages_ota import CF_PAGES_MAX_FILE_BYTES

VARIANTS = ("os4", "os4_private")
RESOURCES = {"vela_app.bin", "vela_font.bin", "vela_misc.bin", "vela_system.bin"}
MIN_COMPAT_MAJOR = 2
HTTP_UA = (
    "Mozilla/5.0 (compatible; Google-Agent; "
    "+https://developers.google.com/crawling/docs/crawlers-fetchers/google-agent)"
)
STABLE_TAG_RE = re.compile(r"^v(\d+)\.(\d+)\.(\d+)$")

ResourceFingerprint = dict[str, tuple[int, int]]


def _tag_major(tag: str) -> int | None:
    m = STABLE_TAG_RE.match(tag)
    return int(m.group(1)) if m else None


def published_stable_releases(current: str) -> list[str]:
    """Return published stable vX.Y.Z tags reachable from HEAD (newest -> oldest), excluding `current`."""
    tags = subprocess.check_output(
        ["git", "tag", "--merged", "HEAD", "--sort=-version:refname", "--list", "v*"], text=True
    ).splitlines()
    try:
        releases = json.loads(subprocess.check_output(
            ["gh", "release", "list", "--limit", "100", "--exclude-drafts", "--exclude-pre-releases",
             "--json", "tagName"], text=True
        ))
    except subprocess.CalledProcessError:
        print("::warning::Release list unavailable, building code-only packages")
        return []
    published = {r["tagName"] for r in releases}
    return [
        tag for tag in tags
        if tag != current and tag in published and STABLE_TAG_RE.fullmatch(tag)
    ]


def previous_release(current: str) -> str | None:
    """Only use published stable releases reachable from this checkout."""
    tags = published_stable_releases(current)
    return tags[0] if tags else None


def zip_resource_fingerprint(zip_path: Path) -> ResourceFingerprint | None:
    """Return {partition: (uncompressed_size, crc32)} for all 4 resource partitions in a local OTA ZIP."""
    if not zip_path.is_file():
        return None
    try:
        with zipfile.ZipFile(zip_path, "r") as zf:
            fp: ResourceFingerprint = {}
            for info in zf.infolist():
                base = Path(info.filename).name
                if base in RESOURCES and info.filename == base:
                    fp[base] = (info.file_size, info.CRC)
            return fp if set(fp) == RESOURCES else None
    except zipfile.BadZipFile:
        return None


def parse_zip_cd_resource_fingerprint(cd: bytes) -> ResourceFingerprint | None:
    """Parse ZIP Central Directory bytes and extract {partition: (uncompressed_size, crc32)} for RESOURCES."""
    fp: ResourceFingerprint = {}
    pos = 0
    n = len(cd)
    while pos + 46 <= n:
        if cd[pos : pos + 4] != b"PK\x01\x02":
            break
        crc32, _comp_sz, uncomp_sz, nlen, elen, clen = struct.unpack_from("<IIIHHH", cd, pos + 16)
        name = cd[pos + 46 : pos + 46 + nlen].decode("utf-8", "replace")
        if name in RESOURCES:
            fp[name] = (uncomp_sz, crc32)
        pos += 46 + nlen + elen + clen
    return fp if set(fp) == RESOURCES else None


def _http_range_get(url: str, range_header: str, timeout: int = 30) -> tuple[bytes, int | None]:
    req = urllib.request.Request(
        url,
        headers={"User-Agent": HTTP_UA, "Range": range_header},
    )
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        body = resp.read()
        cr = resp.headers.get("Content-Range", "")
        m = re.match(r"^bytes\s+(\d+)-(\d+)/(\d+)$", cr)
        start = int(m.group(1)) if m else 0
        return body, start


def remote_zip_resource_fingerprint(tag: str, asset_name: str) -> ResourceFingerprint | None:
    """Inspect a published GitHub Release ZIP's Central Directory (~64 KB Range GET) for resource CRCs."""
    try:
        raw = subprocess.check_output(
            ["gh", "release", "view", tag, "--json", "assets"], text=True
        )
        assets = json.loads(raw).get("assets") or []
        url = next((a.get("url") for a in assets if a.get("name") == asset_name), None)
        if not url:
            return None
        tail, tail_start = _http_range_get(url, "bytes=-65536")
        eocd = tail.rfind(b"PK\x05\x06")
        if eocd < 0 or eocd + 22 > len(tail):
            return None
        cd_size, cd_off = struct.unpack_from("<II", tail, eocd + 12)
        if tail_start is not None and cd_off >= tail_start and (cd_off - tail_start + cd_size) <= len(tail):
            rel = cd_off - tail_start
            cd = tail[rel : rel + cd_size]
        else:
            cd, _ = _http_range_get(url, f"bytes={cd_off}-{cd_off + cd_size - 1}")
        return parse_zip_cd_resource_fingerprint(cd)
    except Exception:
        return None


def resolve_compatible_from_tags(
    base_tag: str,
    base_zip: Path,
    prior_tags: list[str],
    asset_name: str,
    fingerprint_fn: Callable[[str, str], ResourceFingerprint | None] | None = None,
    min_major: int = MIN_COMPAT_MAJOR,
) -> list[str]:
    """Walk backward from `base_tag` across v2.x+ releases whose 4 resource partitions match `base_zip`.

    Returns tags ordered oldest -> newest (e.g. ["v2.0.0", "v2.0.1", "v2.0.2", "v2.0.3", "v2.0.4"]).
    Stops at the first mismatch or unavailable fingerprint so the reported range is always contiguous
    and strictly verified.
    """
    compat_desc: list[str] = [base_tag]
    base_major = _tag_major(base_tag)
    if base_major is None or base_major < min_major or not prior_tags:
        return list(reversed(compat_desc))

    base_fp = zip_resource_fingerprint(base_zip)
    if base_fp is None:
        return list(reversed(compat_desc))

    probe = fingerprint_fn or remote_zip_resource_fingerprint
    for older in prior_tags:
        if older == base_tag:
            continue
        m = _tag_major(older)
        if m is None or m < min_major:
            break
        fp = probe(older, asset_name)
        if fp is None or fp != base_fp:
            break
        compat_desc.append(older)
    return list(reversed(compat_desc))


def build_packages(
    stock: Path,
    out: Path,
    previous: Path,
    tag: str | None,
    prior_tags: list[str] | None = None,
    fingerprint_fn: Callable[[str, str], ResourceFingerprint | None] | None = None,
) -> dict:
    report = {}
    for variant in VARIANTS:
        full = out / f"3.110.078_o65m_{variant}.zip"
        slim = full.with_name(full.stem + "_code_slim.zip")
        base = previous / full.name
        have_base = bool(tag and base.is_file())
        result = build_incremental_ota(
            stock, full, slim, "slim", exclude_partitions=RESOURCES,
            res_delta_base=base if have_base else None, max_bytes=CF_PAGES_MAX_FILE_BYTES,
        )
        if result["output_zip_bytes"] >= CF_PAGES_MAX_FILE_BYTES:
            raise RuntimeError(f"{slim.name} exceeds the Pages size limit even without resource deltas")
        if not have_base:
            action = "unverified"
        elif result["res_delta_dropped_oversize"]:
            action = "omitted"
        elif result["res_delta_included"]:
            action = "delta"
        else:
            action = "unchanged"
        compat_tags: list[str] = []
        if have_base and tag and action in ("delta", "unchanged"):
            compat_tags = resolve_compatible_from_tags(
                tag,
                base,
                prior_tags or [],
                full.name,
                fingerprint_fn=fingerprint_fn,
            )
        report[slim.name] = {
            "sha256": result["sha256"],
            "resource_mode": action,
            "resource_base_tag": tag if have_base else None,
            "compatible_from_tags": compat_tags,
        }
        print(
            f"{slim.name}: {result['output_zip_bytes']} bytes, resources={action}, "
            f"base={tag if have_base else None}, compat={compat_tags}"
        )
    return report


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tag", default="")
    parser.add_argument("--stock", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    args = parser.parse_args()
    history = published_stable_releases(args.tag)
    tag = history[0] if history else None
    prior_tags = history[1:] if len(history) > 1 else []
    with tempfile.TemporaryDirectory() as tmp:
        previous = Path(tmp)
        if tag:
            for variant in VARIANTS:
                name = f"3.110.078_o65m_{variant}.zip"
                download = subprocess.run(["gh", "release", "download", tag, "-p", name, "-D", tmp])
                if download.returncode:
                    (previous / name).unlink(missing_ok=True)
                    print(f"::warning::No {name} from {tag}, resource compatibility unknown")
        report = build_packages(args.stock, args.out, previous, tag, prior_tags=prior_tags)
    args.report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
