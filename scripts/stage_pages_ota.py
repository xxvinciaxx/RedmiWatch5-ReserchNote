#!/usr/bin/env python3
"""
stage_pages_ota.py — Stage incremental OTA packages (*_code_slim.zip / *_slim.zip / *_ddelta.zip)
into Cloudflare Pages `pages_dist/ota/` with a strict < 25 MiB per-file gate.

Cloudflare Pages enforces a hard 25 MiB (26,214,400 bytes) per-file limit.
This script:
  1. Scans `--ota-dir` for `*_slim.zip` and `*_ddelta.zip`.
  2. Copies every package strictly smaller than `--max-bytes` (default 25 MiB)
     into `<pages_dir>/ota/`.
  3. Records oversized packages (e.g. `*-hybrid-*_slim.zip` containing a ~70 MiB
     `vela_res.bin`) in `<pages_dir>/ota/manifest.json` with a GitHub Releases
     fallback URL instead of letting `wrangler pages deploy` fail.
  4. Audits the ENTIRE `<pages_dir>` tree to guarantee zero files exceed 25 MiB.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import shutil
from pathlib import Path
from typing import Any

CF_PAGES_MAX_FILE_BYTES = 25 * 1024 * 1024  # 26,214,400 bytes


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            chunk = f.read(1024 * 1024)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def audit_pages_dir_size_limit(pages_dir: Path, max_bytes: int = CF_PAGES_MAX_FILE_BYTES) -> list[tuple[Path, int]]:
    """Return list of (path, size) for any file in pages_dir >= max_bytes."""
    violations: list[tuple[Path, int]] = []
    if not pages_dir.is_dir():
        return violations
    for p in sorted(pages_dir.rglob("*")):
        if p.is_file():
            sz = p.stat().st_size
            if sz >= max_bytes:
                violations.append((p, sz))
    return violations


def stage_ota_for_pages(
    ota_dir: Path,
    pages_dir: Path,
    release_tag: str,
    github_repo: str,
    pages_base_url: str,
    max_bytes: int = CF_PAGES_MAX_FILE_BYTES,
    fail_on_non_hybrid_oversize: bool = True,
    resource_report: dict | None = None,
) -> dict[str, Any]:
    ota_out = pages_dir / "ota"
    ota_out.mkdir(parents=True, exist_ok=True)

    clean_pages_base = pages_base_url.rstrip("/")
    gh_release_base = f"https://github.com/{github_repo}/releases/download/{release_tag}"

    hosted: list[dict[str, Any]] = []
    fallback_only: list[dict[str, Any]] = []
    non_hybrid_oversized: list[str] = []

    candidates = sorted(
        p for p in ota_dir.iterdir()
        if p.is_file() and (p.name.endswith("_slim.zip") or p.name.endswith("_ddelta.zip"))
    )

    skipped = []
    if resource_report is not None:
        if any(e.get("status", "ready") not in {"no_base", "oversize", "unchanged", "ready"}
               for e in resource_report.values()):
            raise ValueError("Unknown OTA report status")
        skipped = [entry for entry in resource_report.values()
                   if entry.get("status") in ("no_base", "oversize", "unchanged")]
        resource_report = {name: entry for name, entry in resource_report.items()
                           if entry.get("status", "ready") == "ready"}
    if resource_report is not None and set(resource_report) != {p.name for p in candidates}:
        raise ValueError("OTA report does not match the release package list")
    for src in candidates:
        size = src.stat().st_size
        mode = "slim" if src.name.endswith("_slim.zip") else "ddelta"
        digest = sha256_file(src)
        gh_url = f"{gh_release_base}/{src.name}"

        info = {}
        if resource_report is not None:
            entry = resource_report[src.name]
            if entry["sha256"] != digest:
                raise ValueError(f"Stale OTA report for {src.name}")
            if entry.get("status") == "ready":
                code = entry["code_compatible_from_tags"]
                resources = entry["resource_compatible_from_tags"]
                allowed = [v for v in code if v in resources]
                if (not allowed or allowed != entry["compatible_from_tags"]
                        or allowed[-1] != entry["code_base_tag"]
                        or allowed[-1] != entry["resource_base_tag"]
                        or src.name != f"3.110.078_o65m_{entry['variant']}_code_slim.zip"):
                    raise ValueError(f"Inconsistent code/resource baselines for {src.name}")
            info = dict(entry)

        if size < max_bytes:
            dst = ota_out / src.name
            shutil.copy2(src, dst)
            hosted.append({
                **info,
                "name": src.name,
                "mode": mode,
                "size": size,
                "sha256": digest,
                "pages_url": f"{clean_pages_base}/ota/{src.name}",
                "github_url": gh_url,
            })
        else:
            fallback_only.append({
                **info,
                "name": src.name,
                "mode": mode,
                "size": size,
                "sha256": digest,
                "reason": f"exceeds_pages_limit_{max_bytes}_bytes",
                "github_url": gh_url,
            })
            if "-hybrid-" not in src.name:
                non_hybrid_oversized.append(f"{src.name} ({size / (1024 * 1024):.2f} MiB)")

    manifest = {
        "schema": 1,
        "release_tag": release_tag,
        "max_file_bytes": max_bytes,
        "hosted_count": len(hosted),
        "fallback_only_count": len(fallback_only),
        "packages": hosted,
        "skipped": skipped,
        "github_only": fallback_only,
    }
    (ota_out / "manifest.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
    )

    if fail_on_non_hybrid_oversize and non_hybrid_oversized:
        raise RuntimeError(
            "Non-hybrid incremental OTA package(s) exceed Cloudflare Pages 25 MiB limit "
            "(consider splitting by partition into part1/part2): " + ", ".join(non_hybrid_oversized)
        )

    violations = audit_pages_dir_size_limit(pages_dir, max_bytes=max_bytes)
    if violations:
        details = ", ".join(f"{p.relative_to(pages_dir)} ({sz / (1024 * 1024):.2f} MiB)" for p, sz in violations)
        raise RuntimeError(f"pages_dist contains file(s) >= {max_bytes} bytes: {details}")

    return manifest


def main() -> int:
    parser = argparse.ArgumentParser(description="Stage <25 MiB incremental OTA zips into Cloudflare Pages bundle")
    parser.add_argument("--ota-dir", type=Path, required=True, help="Directory containing *_slim.zip / *_ddelta.zip")
    parser.add_argument("--pages-dir", type=Path, required=True, help="Cloudflare Pages output directory (pages_dist)")
    parser.add_argument("--resource-report", type=Path)
    parser.add_argument("--release-tag", required=True, help="Release tag, e.g. v1.3.12")
    parser.add_argument("--github-repo", default="xxvinciaxx/RedmiWatch5-ReserchNote")
    parser.add_argument("--pages-base-url", default="https://canopus-store-o65m.pages.dev")
    parser.add_argument("--max-bytes", type=int, default=CF_PAGES_MAX_FILE_BYTES)
    parser.add_argument("--allow-non-hybrid-oversize", action="store_true")
    args = parser.parse_args()

    manifest = stage_ota_for_pages(
        ota_dir=args.ota_dir,
        pages_dir=args.pages_dir,
        release_tag=args.release_tag,
        github_repo=args.github_repo,
        pages_base_url=args.pages_base_url,
        max_bytes=args.max_bytes,
        fail_on_non_hybrid_oversize=not args.allow_non_hybrid_oversize,
        resource_report=json.loads(args.resource_report.read_text(encoding="utf-8")) if args.resource_report else None,
    )
    print(
        f"Staged {manifest['hosted_count']} OTA package(s) into {args.pages_dir / 'ota'} "
        f"({manifest['fallback_only_count']} oversized package(s) kept on GitHub Releases only); "
        f"all pages_dist files verified < {args.max_bytes} bytes."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
