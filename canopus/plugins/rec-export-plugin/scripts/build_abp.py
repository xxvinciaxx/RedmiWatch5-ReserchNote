#!/usr/bin/env python3
import argparse
import json
import os
import shutil
import subprocess
import sys
import zipfile
import struct
import zlib


def ensure_icon():
    icon_path = ROOT / "icon.png"
    if icon_path.exists():
        return
    try:
        from PIL import Image, ImageDraw
        img = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
        d = ImageDraw.Draw(img)
        d.rounded_rectangle([8, 8, 120, 120], radius=28, fill=(24, 34, 56, 255))
        d.rounded_rectangle([46, 26, 74, 70], radius=14, fill=(240, 245, 255, 255))
        d.arc([36, 40, 84, 84], start=0, end=180, fill=(240, 245, 255, 255), width=6)
        d.line([60, 84, 60, 100], fill=(240, 245, 255, 255), width=6)
        d.line([44, 100, 76, 100], fill=(240, 245, 255, 255), width=6)
        d.ellipse([76, 72, 114, 110], fill=(31, 138, 76, 255))
        d.line([95, 81, 95, 100], fill=(255, 255, 255, 255), width=5)
        d.polygon([(86, 94), (104, 94), (95, 104)], fill=(255, 255, 255, 255))
        img.save(icon_path)
        return
    except Exception:
        pass
    w, h = 64, 64
    raw = b"".join(b"\x00" + b"\x18\x22\x38\xff" * w for _ in range(h))
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")
    icon_path.write_bytes(png)

from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
WIT_DIR = ROOT / "wit"
DIST_DIR = ROOT / "dist"
WIT_REPO = "https://github.com/AstralSightStudios/AstroBox-Plugin-WIT.git"


def run(cmd, cwd=ROOT):
    print("+", " ".join(cmd))
    subprocess.run(cmd, cwd=cwd, check=True)


def ensure_wit(wit_ref: str | None = None):
    if WIT_DIR.exists() and any(WIT_DIR.iterdir()):
        return
    ref = (wit_ref or "").strip()
    print(f"Fetching AstroBox-Plugin-WIT ({ref or 'HEAD'}) into {WIT_DIR} ...")
    if ref:
        run(["git", "clone", "--no-checkout", WIT_REPO, str(WIT_DIR)])
        run(["git", "checkout", ref], cwd=WIT_DIR)
    else:
        run(["git", "clone", "--depth", "1", WIT_REPO, str(WIT_DIR)])


def build_wasm(release: bool) -> Path:
    cmd = ["cargo", "build", "--target", "wasm32-wasip2"]
    if release:
        cmd.append("--release")
    run(cmd)
    profile = "release" if release else "debug"
    wasm_path = ROOT / "target" / "wasm32-wasip2" / profile / "astrobox_rec_export.wasm"
    if not wasm_path.exists():
        raise FileNotFoundError(f"Expected compiled wasm at {wasm_path}")
    return wasm_path


def package_abp(wasm_path: Path, make_abp: bool):
    DIST_DIR.mkdir(parents=True, exist_ok=True)
    manifest = json.loads((ROOT / "manifest.json").read_text(encoding="utf-8"))
    version = manifest["version"]

    stage_dir = DIST_DIR / "plugin"
    if stage_dir.exists():
        shutil.rmtree(stage_dir)
    stage_dir.mkdir(parents=True)

    shutil.copy2(ROOT / "manifest.json", stage_dir / "manifest.json")
    shutil.copy2(ROOT / "icon.png", stage_dir / "icon.png")
    shutil.copy2(wasm_path, stage_dir / "plugin.wasm")

    if make_abp:
        abp_path = DIST_DIR / f"watch-rec-export-{version}.abp"
        with zipfile.ZipFile(abp_path, "w", zipfile.ZIP_DEFLATED) as zf:
            for fname in ("manifest.json", "icon.png", "plugin.wasm"):
                zf.write(stage_dir / fname, arcname=fname)
        print(f"Packaged {abp_path} ({abp_path.stat().st_size} bytes)")


def main():
    parser = argparse.ArgumentParser(description="Build & package Watch Recorder Export .abp plugin")
    parser.add_argument("--release", action="store_true", help="Build in release mode")
    parser.add_argument("--package", action="store_true", help="Package dist/watch-rec-export-<ver>.abp")
    parser.add_argument(
        "--wit-ref",
        default=os.environ.get("ASTROBOX_WIT_REF") or None,
        help="Optional git ref (commit SHA, tag, or branch) to pin AstroBox-Plugin-WIT (env: ASTROBOX_WIT_REF)",
    )
    args = parser.parse_args()

    ensure_icon()
    ensure_wit(args.wit_ref)
    wasm_path = build_wasm(args.release)
    package_abp(wasm_path, args.package)


if __name__ == "__main__":
    main()
