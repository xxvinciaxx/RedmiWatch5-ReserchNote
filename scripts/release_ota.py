"""Build the three HyperOS 4 incremental packages and describe their resource bases."""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import tempfile
from pathlib import Path

from scripts.build_incremental_ota import build_incremental_ota
from scripts.stage_pages_ota import CF_PAGES_MAX_FILE_BYTES

VARIANTS = ("os4", "os4_private", "os4_lab")
RESOURCES = {"vela_app.bin", "vela_font.bin", "vela_misc.bin", "vela_system.bin"}


def previous_release(current: str) -> str | None:
    """Only use published stable releases reachable from this checkout."""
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
        return None
    published = {r["tagName"] for r in releases}
    for tag in tags:
        if tag != current and tag in published and re.fullmatch(r"v\d+\.\d+\.\d+", tag):
            return tag
    return None


def build_packages(stock: Path, out: Path, previous: Path, tag: str | None) -> dict:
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
        report[slim.name] = {
            "sha256": result["sha256"],
            "resource_mode": action,
            "resource_base_tag": tag if have_base else None,
        }
        print(f"{slim.name}: {result['output_zip_bytes']} bytes, resources={action}, base={tag if have_base else None}")
    return report


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tag", default="")
    parser.add_argument("--stock", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    args = parser.parse_args()
    tag = previous_release(args.tag)
    with tempfile.TemporaryDirectory() as tmp:
        previous = Path(tmp)
        if tag:
            for variant in VARIANTS:
                name = f"3.110.078_o65m_{variant}.zip"
                download = subprocess.run(["gh", "release", "download", tag, "-p", name, "-D", tmp])
                if download.returncode:
                    (previous / name).unlink(missing_ok=True)
                    print(f"::warning::No {name} from {tag}, resource compatibility unknown")
        report = build_packages(args.stock, args.out, previous, tag)
    args.report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
