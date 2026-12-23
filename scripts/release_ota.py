"""Build the HyperOS 4 incremental packages and verify same-variant code and resource bases."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import struct
import subprocess
import tempfile
import urllib.request
import zipfile
from pathlib import Path
from typing import Callable

from scripts.build_incremental_ota import build_incremental_ota
from scripts.patch_quickapp_romfs import (
    ROMFS_MAGIC,
    build_romfs,
    format_fw_version,
    parse_fw_version,
    parse_romfs,
    verify_quickapp_romfs,
)
from scripts.stage_pages_ota import CF_PAGES_MAX_FILE_BYTES

VARIANTS = ("os4", "os4_private")
RESOURCES = {"vela_app.bin", "vela_font.bin", "vela_misc.bin", "vela_system.bin"}
MIN_COMPAT_MAJOR = 2
CODE = {"vela_ap.bin", "vela_sensor.bin", "vela_quickapp.bin"}
TRACKED = RESOURCES | CODE
HTTP_UA = "o65m-release-ota/2"
STABLE_TAG_RE = re.compile(r"^v(\d+)\.(\d+)\.(\d+)$")

Fingerprint = dict[str, tuple[int, int]]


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
        print("::warning::Release list unavailable, publishing full images only")
        return []
    published = {r["tagName"] for r in releases}
    limit = tuple(map(int, current[1:].split("."))) if STABLE_TAG_RE.fullmatch(current) else None
    return [
        tag for tag in tags
        if tag != current and tag in published and STABLE_TAG_RE.fullmatch(tag)
        and (limit is None or tuple(map(int, tag[1:].split("."))) < limit)
    ]


def previous_release(current: str) -> str | None:
    """Only use published stable releases reachable from this checkout."""
    tags = published_stable_releases(current)
    return tags[0] if tags else None


def github_assets(tag: str) -> list[dict]:
    return json.loads(subprocess.check_output(
        ["gh", "release", "view", tag, "--json", "assets"], text=True
    ))["assets"]


def download_verified(tag: str, asset: dict, dest: Path) -> None:
    digest = asset.get("digest") or ""
    if not re.fullmatch(r"sha256:[a-f0-9]{64}", digest):
        raise ValueError(f"Missing published digest for {dest.name}")
    subprocess.run(["gh", "release", "download", tag, "-p", dest.name,
                    "-D", str(dest.parent)], check=True)
    with dest.open("rb") as f:
        h = hashlib.sha256()
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    if dest.stat().st_size != asset["size"] or "sha256:" + h.hexdigest() != digest:
        raise ValueError(f"Release asset mismatch: {dest.name}")


def _http_range_get(url: str, start: int, end: int, size: int) -> bytes:
    # GitHub asset redirects may reject suffix ranges with HTTP 501.
    if not 0 <= start <= end < size or end - start >= 1024 * 1024:
        raise ValueError("Invalid ZIP metadata extent")
    req = urllib.request.Request(url, headers={
        "User-Agent": HTTP_UA, "Range": f"bytes={start}-{end}", "Accept-Encoding": "identity",
    })
    with urllib.request.urlopen(req, timeout=30) as resp:
        if resp.status != 206 or resp.headers.get("Content-Range") != f"bytes {start}-{end}/{size}":
            raise ValueError("Server did not honor the requested byte range")
        data = resp.read(end - start + 2)
        if len(data) != end - start + 1:
            raise ValueError("Truncated or oversized ZIP range")
        return data


def parse_directory(cd: bytes, count: int) -> Fingerprint:
    pos = 0
    fp = {}
    for _ in range(count):
        if len(cd) - pos < 46 or cd[pos:pos + 4] != b"PK\x01\x02":
            raise ValueError("Malformed ZIP directory")
        crc, _, size, n, extra, comment = struct.unpack_from("<IIIHHH", cd, pos + 16)
        name = cd[pos + 46:pos + 46 + n].decode("utf-8")
        pos += 46 + n + extra + comment
        if name in fp or size == 0xffffffff:
            raise ValueError("Ambiguous or unsupported ZIP entry")
        fp[name] = (size, crc)
    if pos != len(cd) or not TRACKED <= fp.keys():
        raise ValueError("Incomplete historical ZIP")
    return fp


def remote_fingerprint(tag: str, name: str) -> Fingerprint | None:
    try:
        asset = next(a for a in github_assets(tag) if a["name"] == name)
        url, size = asset["url"], asset["size"]
        start = max(size - 65557, 0)
        tail = _http_range_get(url, start, size - 1, size)
        pos = tail.rfind(b"PK\x05\x06")
        if pos < 0 or pos + 22 > len(tail):
            raise ValueError("Missing ZIP end record")
        disk, first, entries, count, length, offset, comment = struct.unpack_from("<4H2IH", tail, pos + 4)
        if (disk or first or entries != count or pos + 22 + comment != len(tail)
                or offset + length != start + pos):
            raise ValueError("Invalid ZIP end record")
        cd = (tail[offset-start:pos] if offset >= start else
              _http_range_get(url, offset, offset + length - 1, size))
        return parse_directory(cd, count)
    except (OSError, ValueError, KeyError, StopIteration, subprocess.CalledProcessError) as exc:
        print(f"::warning::Compatibility scan stopped at {tag}/{name} ({type(exc).__name__})")
        return None


def compatible_versions(tag: str, prior: list[str], name: str, base: Fingerprint,
                        probe: Callable[[str, str], Fingerprint | None]) -> dict:
    # Scan each class back to its first discontinuity. Never extrapolate
    # through a gap and never let a resource match authorize a code patch.
    groups = {"code": CODE, "resource": RESOURCES}
    tags = {key: [tag] for key in groups}
    active = set(groups)
    for older in prior:
        if not active or (_tag_major(older) or 0) < MIN_COMPAT_MAJOR:
            break
        fp = probe(older, name)
        if not fp or fp.keys() != base.keys():
            break
        if any(fp[n] != base[n] for n in base.keys() - TRACKED):
            break
        for key in list(active):
            if all(fp[n] == base[n] for n in groups[key]):
                tags[key].insert(0, older)
            else:
                active.remove(key)
    return {
        "code_compatible_from_tags": tags["code"],
        "resource_compatible_from_tags": tags["resource"],
        "compatible_from_tags": [v for v in tags["code"] if v in tags["resource"]],
    }


def inspect_base(stock: Path, base: Path, target: Path) -> Fingerprint:
    with zipfile.ZipFile(stock) as original, zipfile.ZipFile(base) as old, zipfile.ZipFile(target) as new:
        required = TRACKED | {"vela_ota.bin", "version.txt"}
        for archive in (old, new):
            names = archive.namelist()
            if len(names) != len(set(names)) or not required <= set(names):
                raise ValueError("Duplicate or missing partition in base or target")
        if set(old.namelist()) != set(new.namelist()):
            raise ValueError("Partition inventory changed")
        for n in ("vela_ota.bin", "version.txt"):
            if old.read(n) != original.read(n):
                raise ValueError(f"Unexpected stock runtime: {n}")
        for n in set(old.namelist()) - TRACKED:
            if old.read(n) != new.read(n):
                raise ValueError(f"Unmanaged partition changed: {n}")
        return {i.filename: (i.file_size, i.CRC) for i in old.infolist()}


def read_fw_version_tag(zip_path: Path) -> str | None:
    """Return the embedded `/quickapp/.fw_version` tag from a firmware ZIP, or None."""
    try:
        with zipfile.ZipFile(zip_path, "r") as zf:
            if "vela_quickapp.bin" not in zf.namelist():
                return None
            qa = zf.read("vela_quickapp.bin")
        if len(qa) < 32 or qa[:8] != ROMFS_MAGIC:
            return None
        _, root, _ = parse_romfs(qa, verify_checksums=False)
        fw_file = root.get_file(".fw_version")
        if fw_file is None:
            return None
        return parse_fw_version(fw_file.data).get("tag") or None
    except (OSError, ValueError, zipfile.BadZipFile):
        return None


def stamp_zip_fw_version(zip_path: Path, tag: str, variant: str,
                         o65m_pack: Path | None = None) -> None:
    """Atomically write `/quickapp/.fw_version` inside `zip_path`'s `vela_quickapp.bin`."""
    fd, tmp_name = tempfile.mkstemp(prefix=".fw_stamp_", suffix=".zip", dir=str(zip_path.parent))
    os.close(fd)
    tmp_zip = Path(tmp_name)
    try:
        if o65m_pack is not None and o65m_pack.is_file() and os.access(o65m_pack, os.X_OK):
            subprocess.run(
                [
                    str(o65m_pack),
                    "patch-romfs",
                    "--no-prune-orphans",
                    "--fw-tag",
                    tag,
                    "--fw-variant",
                    variant,
                    str(zip_path),
                    "-o",
                    str(tmp_zip),
                ],
                check=True,
                stdout=subprocess.DEVNULL,
            )
        else:
            with zipfile.ZipFile(zip_path, "r") as zin:
                qa_bytes = zin.read("vela_quickapp.bin")
                vol_name, root, _ = parse_romfs(qa_bytes, verify_checksums=True)
                root.set_file(".fw_version", format_fw_version(tag, variant), executable=False)
                new_qa = build_romfs(vol_name, root)
                verify_quickapp_romfs(new_qa)
                with zipfile.ZipFile(tmp_zip, "w") as zout:
                    for info_item in zin.infolist():
                        if info_item.filename == "vela_quickapp.bin":
                            zout.writestr(info_item, new_qa)
                        else:
                            zout.writestr(info_item, zin.read(info_item.filename))
        os.replace(tmp_zip, zip_path)
    finally:
        tmp_zip.unlink(missing_ok=True)


def _tracked_partitions_identical(base: Path, target: Path) -> bool:
    """Return True iff every tracked partition matches in size, CRC32, and bytes."""
    with zipfile.ZipFile(base, "r") as old, zipfile.ZipFile(target, "r") as new:
        old_infos = {i.filename: i for i in old.infolist()}
        new_infos = {i.filename: i for i in new.infolist()}
        for name in TRACKED:
            oi = old_infos.get(name)
            ni = new_infos.get(name)
            if oi is None or ni is None:
                return False
            if oi.file_size != ni.file_size or oi.CRC != ni.CRC:
                return False
            if old.read(name) != new.read(name):
                return False
    return True


def build_packages(stock: Path, out: Path, previous: Path, tag: str | None,
                   prior_tags: list[str] | None = None, fingerprint_fn=remote_fingerprint,
                   current_fw_tag: str | None = None,
                   stamp_fn: Callable[[Path, str, str], None] | None = None) -> dict:
    report = {}
    effective_stamp = stamp_fn if stamp_fn is not None else stamp_zip_fw_version
    for variant in VARIANTS:
        full = out / f"3.110.078_o65m_{variant}.zip"
        slim = full.with_name(full.stem + "_code_slim.zip")
        slim.unlink(missing_ok=True)
        base = previous / full.name
        info = {"variant": variant, "status": "no_base"}
        report[slim.name] = info
        has_valid_base = bool(tag and (_tag_major(tag) or 0) >= MIN_COMPAT_MAJOR and base.is_file())
        if current_fw_tag:
            if has_valid_base:
                prev_fw_tag = read_fw_version_tag(base)
                if prev_fw_tag:
                    effective_stamp(full, prev_fw_tag, variant)
                    if _tracked_partitions_identical(base, full):
                        info["fw_tag"] = prev_fw_tag
                    else:
                        effective_stamp(full, current_fw_tag, variant)
                        info["fw_tag"] = current_fw_tag
                else:
                    effective_stamp(full, current_fw_tag, variant)
                    info["fw_tag"] = current_fw_tag
            else:
                effective_stamp(full, current_fw_tag, variant)
                info["fw_tag"] = current_fw_tag
        if not has_valid_base:
            print(f"{variant}: no verified baseline, full image only")
            continue
        fp = inspect_base(stock, base, full)
        result = build_incremental_ota(base, full, slim, "adaptive",
                                       exclude_partitions=RESOURCES, res_delta_base=base)
        info.update(code_base_tag=tag, resource_base_tag=tag)
        if result["mode"] == "unchanged":
            info["status"] = "unchanged"
            print(f"{variant}: identical to {tag}, no OTA needed")
            continue
        if result["output_zip_bytes"] >= CF_PAGES_MAX_FILE_BYTES:
            slim.unlink()
            info["status"] = "oversize"
            print(f"::warning::{variant}: complete delta exceeds Pages limit, full image only")
            continue
        with zipfile.ZipFile(base) as source:
            partitions = {}
            for k in sorted(TRACKED):
                with source.open(k) as f:
                    h = hashlib.sha256()
                    for chunk in iter(lambda: f.read(1024 * 1024), b""):
                        h.update(chunk)
                partitions[k] = {"size": fp[k][0], "crc32": f"{fp[k][1]:08x}", "sha256": h.hexdigest()}
        parts = {st["partition"]: st["part_mode"] for st in result["partitions"]}
        info.update(
            status="ready", sha256=result["sha256"], partitions=parts,
            resource_mode="delta" if result["res_delta_included"] else "unchanged",
            code_mode="delta" if any(parts.get(k) == "ddelta" for k in CODE)
                      else "full" if CODE.intersection(parts) else "unchanged",
            base_partitions=partitions,
            **compatible_versions(tag, prior_tags or [], full.name, fp, fingerprint_fn),
        )
        print(f"{slim.name}: {slim.stat().st_size} bytes, {parts}, compat={info['compatible_from_tags']}")
    return report


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tag", default="")
    parser.add_argument("--stock", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--fw-tag", default="", help="Firmware release tag stamped into /quickapp/.fw_version")
    parser.add_argument("--o65m-pack", type=Path, default=None, help="Optional o65m-pack binary for fast ROMFS stamping")
    args = parser.parse_args()
    fw_tag = args.fw_tag.strip() or args.tag.strip() or None
    history = published_stable_releases(args.tag)
    tag = history[0] if history else None
    prior_tags = history[1:] if len(history) > 1 else []
    with tempfile.TemporaryDirectory() as tmp:
        previous = Path(tmp)
        if tag:
            assets = {a["name"]: a for a in github_assets(tag)}
            for variant in VARIANTS:
                name = f"3.110.078_o65m_{variant}.zip"
                if name in assets:
                    download_verified(tag, assets[name], previous / name)
        stamp = (
            (lambda p, t, v: stamp_zip_fw_version(p, t, v, o65m_pack=args.o65m_pack))
            if fw_tag
            else None
        )
        report = build_packages(
            args.stock,
            args.out,
            previous,
            tag,
            prior_tags=prior_tags,
            current_fw_tag=fw_tag,
            stamp_fn=stamp,
        )
    # An upload with --clobber does not remove artifacts omitted on a rerun.
    # Refuse to leave stale Slim files on an already published tag.
    if args.tag:
        published = subprocess.check_output(
            ["gh", "release", "list", "--limit", "100", "--json", "tagName"], text=True
        )
        if any(item["tagName"] == args.tag for item in json.loads(published)):
            for asset in github_assets(args.tag):
                name = asset["name"]
                if name.endswith("_code_slim.zip") and report.get(name, {}).get("status") != "ready":
                    raise RuntimeError(f"Existing {args.tag} contains stale {name}, publish a fresh tag")
    args.report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
