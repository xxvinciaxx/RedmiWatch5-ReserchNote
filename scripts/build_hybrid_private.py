#!/usr/bin/env python3
"""Build `3.110.078_o65m_hrv_debloat_canopus_gnss_mod-hybrid-private.zip`.

Takes the already-built `private` OTA zip (preserving 100% of its `vela_ap.bin`,
`vela_sensor.bin`, `vela_quickapp.bin` HRV/debloat/Canopus/GNSS/private patches)
and upgrades its 4 asset partitions with Xiaomi Watch 5 eSIM HyperOS 4 (`grasslte`)
MCU assets + optional Redmi Watch 7 (`q65`, HyperOS 4.100.125) native 432x514
assets + all verified optimizations:
  - `vela_misc.bin`   : 16 remastered HyperOS 4 system sounds (`grasslte`)
                        + optional `q65` ca-certificates.crt, 93 zoneinfo, 10 run_course
  - `vela_font.bin`   : MiSans v4.009 + SportVF + MiClockCondensed (~8.5 MB saved;
                        always kept from `grasslte`, never downgraded to `q65` v2.000)
  - `vela_system.bin` : 57-frame 464x464 RLE-I8 HyperOS 4 charging animation (`grasslte`)
                        + optional 100 `q65` native WhatsApp icons + 249 HyperOS 4 drain animation frames
  - `vela_app.bin`    : optional 1,130 `q65` native HyperOS 4 assets across 46 `.res` packs (exact + scaled + animations + renamed)
                        + 4 `q65` scaled launcher icons (activities + vitality)
                        + 49 `grasslte` HyperOS 4 launcher icons (50 without `--q65`)
                        + `--uncompress-hot-ui` / `--uncompress-widgets`

If `--grasslte` (`mcu_res_ota.zip`) is missing, automatically fetches ONLY the
`mcu_res_ota.zip` entry (~286 MB) from the official Xiaomi CDN OTA zip via HTTP
Range requests (avoiding downloading the full ~2 GB Wear OS image).
If `--q65` is supplied and missing, automatically downloads the Redmi Watch 7
firmware (`q65_fw.bin`) from `--q65-url`.
"""

from __future__ import annotations

import argparse
import hashlib
import struct
import subprocess
import sys
import tempfile
import urllib.request
import zipfile
import zlib
from pathlib import Path

DEFAULT_GRASSLTE_OTA_URL = (
    "https://miwear.cdn.orig.bigota.d.miui.com/OS4.0.196.0.VOFAECNXM/"
    "grasslte-ota_full-OS4.0.196.0.VOFAECNXM-user-15.0-ea4b8667d5.zip"
)
DEFAULT_Q65_FW_URL = (
    "https://iot-ota-cdn.io.mi.com/miio_fw/"
    "46539e469851a7cd1a1c099f5e15679a_upd_miwear.watch.q65.bin"
    "?GalaxyAccessKeyId=5721718224520&Expires=1813203758350"
    "&Signature=6D9mTDnTdvw6YCkkVlCE2+kJRQo="
)
HTTP_UA = "Mozilla/5.0 (compatible; Google-Agent; +https://developers.google.com/crawling/docs/crawlers-fetchers/google-agent)"
REPLACE_PARTITIONS = ("vela_misc.bin", "vela_font.bin", "vela_system.bin", "vela_app.bin")


def _http_range_get(url: str, start: int, end: int, timeout: int = 60) -> bytes:
    req = urllib.request.Request(
        url,
        headers={"User-Agent": HTTP_UA, "Range": f"bytes={start}-{end}"},
    )
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return resp.read()


def fetch_mcu_res_ota_via_range(ota_url: str, dest: Path) -> None:
    """Extract only `mcu_res_ota.zip` from a remote ZIP URL using HTTP Range requests."""
    print(f"[HYBRID] Fetching mcu_res_ota.zip via HTTP Range from {ota_url}")
    head_req = urllib.request.Request(ota_url, method="HEAD", headers={"User-Agent": HTTP_UA})
    with urllib.request.urlopen(head_req, timeout=30) as resp:
        total = int(resp.headers["Content-Length"])

    tail_len = min(65536, total)
    tail = _http_range_get(ota_url, total - tail_len, total - 1)
    eocd = tail.rfind(b"PK\x05\x06")
    if eocd < 0:
        raise RuntimeError("ZIP EOCD signature not found in remote OTA archive")
    cd_size, cd_off = struct.unpack_from("<II", tail, eocd + 12)
    cd = _http_range_get(ota_url, cd_off, cd_off + cd_size - 1)

    target = None
    pos = 0
    while pos + 46 <= len(cd):
        if cd[pos : pos + 4] != b"PK\x01\x02":
            break
        comp_method = struct.unpack_from("<H", cd, pos + 10)[0]
        comp_sz, uncomp_sz, nlen, elen, clen = struct.unpack_from("<IIHHH", cd, pos + 20)
        lh_off = struct.unpack_from("<I", cd, pos + 42)[0]
        name = cd[pos + 46 : pos + 46 + nlen].decode("utf-8", "replace")
        if name.endswith("mcu_res_ota.zip"):
            target = (name, comp_method, comp_sz, uncomp_sz, lh_off)
            break
        pos += 46 + nlen + elen + clen

    if target is None:
        raise RuntimeError("mcu_res_ota.zip entry not found in remote OTA archive")

    name, comp_method, comp_sz, uncomp_sz, lh_off = target
    print(
        f"[HYBRID] Located {name!r}: method={comp_method}, "
        f"compressed={comp_sz:,} B, uncompressed={uncomp_sz:,} B"
    )
    if comp_method not in (0, 8):
        raise RuntimeError(f"Unsupported ZIP compression method {comp_method} for {name}")

    lh = _http_range_get(ota_url, lh_off, lh_off + 29)
    if lh[:4] != b"PK\x03\x04":
        raise RuntimeError("Invalid ZIP local file header for mcu_res_ota.zip")
    lh_nlen, lh_elen = struct.unpack_from("<HH", lh, 26)
    data_start = lh_off + 30 + lh_nlen + lh_elen
    data_end = data_start + comp_sz - 1

    dest.parent.mkdir(parents=True, exist_ok=True)
    tmp = dest.with_suffix(".zip.part")
    decomp = zlib.decompressobj(-15) if comp_method == 8 else None

    req = urllib.request.Request(
        ota_url,
        headers={"User-Agent": HTTP_UA, "Range": f"bytes={data_start}-{data_end}"},
    )
    written = 0
    with urllib.request.urlopen(req, timeout=180) as resp, tmp.open("wb") as out:
        while True:
            chunk = resp.read(1024 * 1024)
            if not chunk:
                break
            if decomp is not None:
                raw = decomp.decompress(chunk)
                if raw:
                    out.write(raw)
                    written += len(raw)
            else:
                out.write(chunk)
                written += len(chunk)
        if decomp is not None:
            rem = decomp.flush()
            if rem:
                out.write(rem)
                written += len(rem)

    with zipfile.ZipFile(tmp, "r") as zf:
        names = set(zf.namelist())
        for req_bin in ("vela_app.bin", "vela_font.bin", "vela_misc.bin", "vela_system.bin"):
            if req_bin not in names:
                raise RuntimeError(f"Downloaded mcu_res_ota.zip missing {req_bin}")

    tmp.replace(dest)
    print(f"[HYBRID] Saved verified {dest} ({written:,} B)")


def repack_hybrid_ota(private_zip: Path, patched_dir: Path, out_zip: Path) -> None:
    replacements = {}
    for name in REPLACE_PARTITIONS:
        p = patched_dir / name
        if not p.is_file():
            raise FileNotFoundError(f"Missing patched partition: {p}")
        replacements[name] = p

    out_zip.parent.mkdir(parents=True, exist_ok=True)
    tmp_out = out_zip.with_suffix(".zip.tmp")
    replaced = []

    with zipfile.ZipFile(private_zip, "r") as zin, zipfile.ZipFile(
        tmp_out, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6
    ) as zout:
        for info in zin.infolist():
            base = Path(info.filename).name
            if base in replacements and info.filename == base:
                src_path = replacements[base]
                zout.write(src_path, arcname=info.filename)
                replaced.append((info.filename, src_path.stat().st_size))
            else:
                zout.writestr(info, zin.read(info.filename))

    if len(replaced) != len(REPLACE_PARTITIONS):
        found = {n for n, _ in replaced}
        missing = sorted(set(REPLACE_PARTITIONS) - found)
        raise RuntimeError(f"Base private zip missing expected partitions: {missing}")

    tmp_out.replace(out_zip)
    sha256 = hashlib.sha256(out_zip.read_bytes()).hexdigest()
    print(f"[HYBRID] Built {out_zip} ({out_zip.stat().st_size:,} B, sha256={sha256[:16]}...)")
    for n, sz in replaced:
        print(f"  - replaced {n}: {sz:,} B")


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Build hybrid-private o65m OTA zip combining private build + HyperOS 4 (grasslte + optional q65) assets & optimizations."
    )
    parser.add_argument("--private-zip", type=Path, required=True, help="Input private OTA zip")
    parser.add_argument(
        "--grasslte",
        type=Path,
        required=True,
        help="Path to grasslte mcu_res_ota.zip (or extracted bins/ dir); auto-fetched if missing",
    )
    parser.add_argument(
        "--grasslte-url",
        default=DEFAULT_GRASSLTE_OTA_URL,
        help="Remote official grasslte full OTA URL for HTTP Range extraction when --grasslte is absent",
    )
    parser.add_argument(
        "--q65",
        type=Path,
        default=None,
        help="Optional path to Redmi Watch 7 (q65) firmware ZIP or vela_resource.bin; auto-downloaded if missing",
    )
    parser.add_argument(
        "--q65-url",
        default=DEFAULT_Q65_FW_URL,
        help="Remote official Redmi Watch 7 (q65) firmware URL when --q65 is provided but absent locally",
    )
    parser.add_argument("--output", type=Path, required=True, help="Output hybrid-private OTA zip")
    parser.add_argument(
        "--uncompress-widgets",
        action="store_true",
        help="Enable full 829-icon zero-CPU-decompression widget/hot-UI optimization (fits natively with consolidated OS 4 breath.res)",
    )
    parser.add_argument(
        "--no-externalize-breath",
        action="store_true",
        help="Deprecated compatibility no-op: breath.res is now always consolidated to ~3 MiB OS 4 animation and kept inside vela_app.bin",
    )
    parser.add_argument(
        "--export-external-dir",
        type=Path,
        help="Optional Pages compatibility copy for older Lab builds, keeps breath.res in ROM",
    )
    parser.add_argument(
        "--port-os4-widgets",
        action="store_true",
        help="Opt-in: invoke port_os4_widgets.py on the staged vela_app.bin using --grasslte",
    )
    parser.add_argument(
        "--os4-widgets-groups",
        default="all",
        help="Comma-separated widget groups passed to port_os4_widgets.py --widgets (default: all)",
    )
    args = parser.parse_args()

    if not args.private_zip.is_file():
        raise FileNotFoundError(f"Private base zip not found: {args.private_zip}")

    if not args.grasslte.exists():
        fetch_mcu_res_ota_via_range(args.grasslte_url, args.grasslte)

    scripts_dir = Path(__file__).resolve().parent
    port_script = scripts_dir / "port_hyperos4_assets.py"
    q65_script = scripts_dir / "port_q65_assets.py"
    egmi_script = scripts_dir / "egmi_res_tool.py"
    widgets_script = scripts_dir / "port_os4_widgets.py"

    with tempfile.TemporaryDirectory(prefix="o65m_hybrid_private_") as td:
        work = Path(td)
        patched_dir = work / "patched_bins"
        patched_dir.mkdir(parents=True, exist_ok=True)

        # 1) Layer grasslte HyperOS 4 assets (16 sounds, MiSans v4.009, 57-frame charging)
        subprocess.run(
            [
                sys.executable,
                str(port_script),
                "--grasslte",
                str(args.grasslte),
                "--o65m",
                str(args.private_zip),
                "--out-dir",
                str(work),
                "--patch-misc",
                "--patch-font",
                "--patch-charging",
            ],
            check=True,
        )

        # 2) Optional: Layer Redmi Watch 7 (q65) native 432x514 HyperOS 4 assets
        #    (506 EGMI icons -> vela_app.bin, 100 WhatsApp icons -> vela_system.bin,
        #     ca-certificates/zoneinfo/run_course -> vela_misc.bin; keeps grasslte MiSans v4.009)
        app_input: Path = args.private_zip
        if args.q65 is not None:
            subprocess.run(
                [
                    sys.executable,
                    str(q65_script),
                    "--q65",
                    str(args.q65),
                    "--q65-url",
                    args.q65_url,
                    "--o65m",
                    str(args.private_zip),
                    "--grasslte",
                    str(args.grasslte),
                    "--in-place-bins-dir",
                    str(patched_dir),
                    "--patch-egmi",
                    "--patch-whatsapp",
                    "--patch-drain",
                    "--patch-misc",
                ],
                check=True,
            )
            app_input = patched_dir / "vela_app.bin"

        # 3) Layer grasslte launcher icons + zero-CPU-decompression hot-UI / widget optimization
        egmi_cmd = [
            sys.executable,
            str(egmi_script),
            "patch-icons",
            "--o65m",
            str(app_input),
            "--grasslte",
            str(args.grasslte),
            "--out",
            str(patched_dir / "vela_app.bin"),
        ]
        if args.q65 is not None:
            # Preserve q65's Redmi Watch 7 HyperOS 4 activities.res launcher.bin icon
            # and consolidate breath.res into a compact deduplicated ~3 MiB OS 4 animation.
            egmi_cmd.extend(["--skip-app-res", "activities.res", "--consolidate-breath-os4"])
            if args.export_external_dir:
                egmi_cmd.extend(["--export-external-dir", str(args.export_external_dir)])
        if args.uncompress_widgets:
            egmi_cmd.append("--uncompress-widgets")
        else:
            egmi_cmd.append("--uncompress-hot-ui")
        subprocess.run(egmi_cmd, check=True)

        # 4) Optional: Layer Phase 1 HyperOS 4 widget `.res` assets (opt-in)
        if args.port_os4_widgets and args.grasslte is not None:
            staged_app = patched_dir / "vela_app.bin"
            subprocess.run(
                [
                    sys.executable,
                    str(widgets_script),
                    "--o65m-app",
                    str(staged_app),
                    "--grasslte-app",
                    str(args.grasslte),
                    "--output",
                    str(staged_app),
                    "--widgets",
                    args.os4_widgets_groups,
                ],
                check=True,
            )

        repack_hybrid_ota(args.private_zip, patched_dir, args.output)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
