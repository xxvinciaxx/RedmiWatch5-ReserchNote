#!/usr/bin/env python3
"""Host-side MASS channel module packager & validator for Redmi Watch 5 eSIM (o65m).

Packages a `.canopus` archive (USTAR tar) or a module directory + resources into a
validated, deterministic bundle ready for high-speed watchface MASS channel delivery
and on-device staging into `/data/canopus/m.<id>/`.

Validation rules mirror `debug_bridge/canopus_store_bridge.c` and
`canopus/modules/o65m-core-o65m/core_mass_gc.inc.c`:
  - Module ID: 1..31 chars, `[a-z0-9_-]`, cannot start with `.` or `-`.
  - Version:   1..23 chars, `[A-Za-z0-9._-]`.
  - Filenames: 1..95 chars, `[A-Za-z0-9._-]`, no leading `.` or `-`, no `/`, `\\`, `..`.
  - Rejects `.part` / `.tmp` suffixes (swept by `core_mass_gc.inc.c`).
  - Rejects symlinks, hardlinks, FIFOs, device nodes, and path-traversal entries.
  - Enforces configurable per-file and total byte size limits.
  - Generates SHA-256 `manifest.json` and `SHA256SUMS`, plus `.store_files` for
    resource tracking under `/data/canopus/m.<id>/`.
"""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import re
import sys
import tarfile
from typing import Any

DEFAULT_TARGET_ID = "redmi-watch-5-esim-3.110.078"
DEFAULT_MAX_FILE_BYTES = 2 * 1024 * 1024   # 2 MiB per file
DEFAULT_MAX_TOTAL_BYTES = 8 * 1024 * 1024  # 8 MiB per MASS bundle
MASS_MANIFEST_SCHEMA = 1
MASS_STAGING_DIR = "/data/mass"
MASS_TMP_DIR = "/data/mass/tmp"
CANOPUS_DIR = "/data/canopus"

SAFE_ID_RE = re.compile(r"^[a-z0-9][a-z0-9_-]{0,30}$")
SAFE_VER_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]{0,22}$")
SAFE_RES_NAME_RE = re.compile(r"^[A-Za-z0-9_][A-Za-z0-9._-]{0,94}$")
DISALLOWED_GC_SUFFIXES = (".part", ".tmp")


class MassPackError(ValueError):
    """Raised when a package or module fails MASS validation."""


def is_safe_id(value: str) -> bool:
    return bool(SAFE_ID_RE.match(value))


def is_safe_ver(value: str) -> bool:
    return bool(SAFE_VER_RE.match(value))


def is_safe_res_filename(name: str) -> bool:
    if not name or not SAFE_RES_NAME_RE.match(name):
        return False
    if "/" in name or "\\" in name or ".." in name:
        return False
    if name.endswith(DISALLOWED_GC_SUFFIXES):
        return False
    return True


def _check_safe_tar_path(name: str) -> str:
    """Validate a raw tar member name against traversal and normalize leading './'."""
    if "\x00" in name:
        raise MassPackError(f"NUL byte in tar entry name: {name!r}")
    if name.startswith("/") or name.startswith("\\"):
        raise MassPackError(f"absolute path not allowed in tar: {name!r}")
    if len(name) >= 2 and name[1] == ":":
        raise MassPackError(f"drive-prefixed path not allowed in tar: {name!r}")
    if "\\" in name:
        raise MassPackError(f"backslash not allowed in tar path: {name!r}")
    norm = name[2:] if name.startswith("./") else name
    parts = norm.split("/")
    if any(part == ".." for part in parts):
        raise MassPackError(f"path traversal ('..') not allowed in tar: {name!r}")
    return norm


def _sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _infer_id_and_version_from_filename(path: Path) -> tuple[str | None, str | None]:
    stem = path.name
    if stem.endswith(".canopus"):
        stem = stem[: -len(".canopus")]
    if "-" in stem:
        mod_id, ver = stem.rsplit("-", 1)
        return (
            mod_id if is_safe_id(mod_id) else None,
            ver if is_safe_ver(ver) else None,
        )
    return (stem if is_safe_id(stem) else None, None)


def _add_file_entry(
    entries: dict[str, tuple[bytes, str]],
    rel_name: str,
    data: bytes,
    kind: str,
    max_file_bytes: int,
) -> None:
    if not is_safe_res_filename(rel_name):
        raise MassPackError(f"unsafe filename for MASS delivery: {rel_name!r}")
    if len(data) == 0:
        raise MassPackError(f"empty file not allowed: {rel_name!r}")
    if len(data) > max_file_bytes:
        raise MassPackError(
            f"file {rel_name!r} exceeds per-file limit ({len(data)} > {max_file_bytes} bytes)"
        )
    entries[rel_name] = (data, kind)


def _collect_from_canopus(
    pkg_path: Path,
    target_id: str,
    max_file_bytes: int,
) -> tuple[dict[str, tuple[bytes, str]], str | None]:
    """Extract ELF, CMI, and resources from a `.canopus` USTAR tar archive."""
    elf_path = f"artifacts/{target_id}/module.elf"
    cmi_path = f"receipts/{target_id}.cmi"
    res_common = "resources/common/"
    res_target = f"resources/{target_id}/"

    entries: dict[str, tuple[bytes, str]] = {}
    parsed_id: str | None = None

    with tarfile.open(pkg_path, mode="r:*") as tf:
        for member in tf.getmembers():
            norm = _check_safe_tar_path(member.name)
            if member.isdir():
                continue
            if not member.isfile():
                raise MassPackError(
                    f"non-regular tar entry rejected ({member.type!r}): {member.name!r}"
                )
            if member.size > max_file_bytes:
                raise MassPackError(
                    f"tar member {norm!r} exceeds per-file limit "
                    f"({member.size} > {max_file_bytes} bytes)"
                )
            fobj = tf.extractfile(member)
            if fobj is None:
                continue
            data = fobj.read()

            if norm == elf_path:
                _add_file_entry(entries, "module.elf", data, "elf", max_file_bytes)
            elif norm == cmi_path:
                _add_file_entry(entries, f"{target_id}.cmi", data, "cmi", max_file_bytes)
            elif norm.startswith(res_common):
                base = norm[len(res_common) :]
                if base:
                    _add_file_entry(entries, base, data, "resource", max_file_bytes)
            elif norm.startswith(res_target):
                base = norm[len(res_target) :]
                if base:
                    _add_file_entry(entries, base, data, "resource", max_file_bytes)
            elif norm == "Canopus.toml" and parsed_id is None:
                m = re.search(
                    r'^\s*id\s*=\s*"([^"]+)"',
                    data.decode("utf-8", errors="ignore"),
                    flags=re.MULTILINE,
                )
                if m and is_safe_id(m.group(1)):
                    parsed_id = m.group(1)

    if not entries:
        raise MassPackError(
            f"no extractable module artifacts or resources found in {pkg_path} "
            f"for target {target_id!r}"
        )
    return entries, parsed_id


def _collect_from_dir(
    module_dir: Path,
    extra_resources: list[Path],
    target_id: str,
    max_file_bytes: int,
) -> dict[str, tuple[bytes, str]]:
    if not module_dir.is_dir():
        raise MassPackError(f"module directory not found: {module_dir}")

    entries: dict[str, tuple[bytes, str]] = {}
    for p in sorted(module_dir.iterdir()):
        if p.is_symlink():
            raise MassPackError(f"symlink rejected: {p}")
        if not p.is_file():
            continue
        if p.name.endswith(DISALLOWED_GC_SUFFIXES):
            raise MassPackError(f"temporary file rejected (MASS GC target): {p.name!r}")
        if p.name == "module.elf" or p.name.endswith(".elf") or p.name.endswith(".ko"):
            kind = "elf"
        elif p.name.endswith(".cmi"):
            kind = "cmi"
        else:
            kind = "resource"
        _add_file_entry(entries, p.name, p.read_bytes(), kind, max_file_bytes)

    for res_path in extra_resources:
        if res_path.is_symlink():
            raise MassPackError(f"symlink rejected: {res_path}")
        if res_path.is_dir():
            for child in sorted(res_path.iterdir()):
                if child.is_symlink():
                    raise MassPackError(f"symlink rejected: {child}")
                if child.is_file():
                    _add_file_entry(entries, child.name, child.read_bytes(), "resource", max_file_bytes)
        elif res_path.is_file():
            _add_file_entry(entries, res_path.name, res_path.read_bytes(), "resource", max_file_bytes)
        else:
            raise MassPackError(f"resource path not found: {res_path}")

    if not entries:
        raise MassPackError(f"no files collected from {module_dir}")
    return entries


def _write_tar_bytes(tf: tarfile.TarFile, arcname: str, data: bytes) -> None:
    info = tarfile.TarInfo(name=arcname)
    info.size = len(data)
    info.mode = 0o644
    info.uid = 0
    info.gid = 0
    info.uname = "root"
    info.gname = "root"
    info.mtime = 0
    tf.addfile(info, io.BytesIO(data))


def pack_mass_module(
    output_path: Path,
    *,
    canopus_pkg: Path | None = None,
    module_dir: Path | None = None,
    extra_resources: list[Path] | None = None,
    module_id: str | None = None,
    version: str = "0.1.0",
    target_id: str = DEFAULT_TARGET_ID,
    max_file_bytes: int = DEFAULT_MAX_FILE_BYTES,
    max_total_bytes: int = DEFAULT_MAX_TOTAL_BYTES,
) -> dict[str, Any]:
    """Create a validated deterministic MASS tar bundle and return its manifest."""
    if bool(canopus_pkg) == bool(module_dir):
        raise MassPackError("specify exactly one of canopus_pkg or module_dir")

    if canopus_pkg is not None:
        if not canopus_pkg.is_file():
            raise MassPackError(f"canopus package not found: {canopus_pkg}")
        inferred_id, inferred_ver = _infer_id_and_version_from_filename(canopus_pkg)
        entries, toml_id = _collect_from_canopus(canopus_pkg, target_id, max_file_bytes)
        resolved_id = module_id or toml_id or inferred_id
        resolved_ver = version if version != "0.1.0" else (inferred_ver or version)
    else:
        assert module_dir is not None
        entries = _collect_from_dir(module_dir, extra_resources or [], target_id, max_file_bytes)
        resolved_id = module_id or module_dir.name
        resolved_ver = version

    if not resolved_id or not is_safe_id(resolved_id):
        raise MassPackError(
            f"invalid module_id {resolved_id!r} (expected ^[a-z0-9][a-z0-9_-]{{0,30}}$)"
        )
    if not is_safe_ver(resolved_ver):
        raise MassPackError(
            f"invalid version {resolved_ver!r} (expected ^[A-Za-z0-9][A-Za-z0-9._-]{{0,22}}$)"
        )
    if output_path.name.endswith(DISALLOWED_GC_SUFFIXES):
        raise MassPackError(
            f"output filename {output_path.name!r} uses a suffix swept by core_mass_gc"
        )

    total_bytes = sum(len(data) for data, _ in entries.values())
    if total_bytes > max_total_bytes:
        raise MassPackError(
            f"total payload size {total_bytes} exceeds limit {max_total_bytes} bytes"
        )

    dest_subdir = f"m.{resolved_id}"
    dest_dir = f"{CANOPUS_DIR}/{dest_subdir}"
    file_records: list[dict[str, Any]] = []
    res_names: list[str] = []
    sha_lines: list[str] = []

    for fname in sorted(entries.keys()):
        data, kind = entries[fname]
        digest = _sha256_bytes(data)
        rel_path = f"{dest_subdir}/{fname}"
        file_records.append(
            {
                "name": fname,
                "rel_path": rel_path,
                "size": len(data),
                "sha256": digest,
                "kind": kind,
            }
        )
        sha_lines.append(f"{digest}  {rel_path}\n")
        if kind == "resource":
            res_names.append(fname)

    manifest: dict[str, Any] = {
        "schema": MASS_MANIFEST_SCHEMA,
        "module_id": resolved_id,
        "version": resolved_ver,
        "target_id": target_id,
        "staging_dir": MASS_STAGING_DIR,
        "dest_dir": dest_dir,
        "dest_subdir": dest_subdir,
        "total_bytes": total_bytes,
        "file_count": len(file_records),
        "files": file_records,
    }

    manifest_bytes = (json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode("utf-8")
    sha_bytes = "".join(sha_lines).encode("utf-8")
    store_files_bytes = ("\n".join(res_names) + "\n").encode("utf-8") if res_names else b""

    output_path.parent.mkdir(parents=True, exist_ok=True)
    with tarfile.open(output_path, mode="w", format=tarfile.USTAR_FORMAT) as tf:
        _write_tar_bytes(tf, "manifest.json", manifest_bytes)
        _write_tar_bytes(tf, "SHA256SUMS", sha_bytes)
        if store_files_bytes:
            _write_tar_bytes(tf, f"{dest_subdir}/.store_files", store_files_bytes)
        for fname in sorted(entries.keys()):
            data, _ = entries[fname]
            _write_tar_bytes(tf, f"{dest_subdir}/{fname}", data)

    return manifest


def verify_and_unpack_mass(
    bundle_path: Path,
    *,
    unpack_dir: Path | None = None,
    dry_run: bool = False,
    max_file_bytes: int = DEFAULT_MAX_FILE_BYTES,
    max_total_bytes: int = DEFAULT_MAX_TOTAL_BYTES,
) -> dict[str, Any]:
    """Verify a MASS tar bundle's safety, manifest, and SHA-256 checksums.

    When `unpack_dir` is provided and `dry_run` is False, extracts the validated
    `m.<id>/` payload into `<unpack_dir>/m.<id>/`.
    """
    if not bundle_path.is_file():
        raise MassPackError(f"bundle not found: {bundle_path}")

    raw_files: dict[str, bytes] = {}
    with tarfile.open(bundle_path, mode="r:*") as tf:
        for member in tf.getmembers():
            norm = _check_safe_tar_path(member.name)
            if member.isdir():
                continue
            if not member.isfile():
                raise MassPackError(f"non-regular entry rejected: {member.name!r}")
            if member.size > max_file_bytes:
                raise MassPackError(f"entry exceeds per-file limit: {norm!r} ({member.size})")
            if norm in raw_files:
                raise MassPackError(f"duplicate tar entry: {norm!r}")
            fobj = tf.extractfile(member)
            if fobj is None:
                continue
            raw_files[norm] = fobj.read()

    if "manifest.json" not in raw_files:
        raise MassPackError("missing manifest.json in MASS bundle")
    if "SHA256SUMS" not in raw_files:
        raise MassPackError("missing SHA256SUMS in MASS bundle")

    try:
        manifest = json.loads(raw_files["manifest.json"].decode("utf-8"))
    except Exception as exc:
        raise MassPackError(f"invalid manifest.json: {exc}") from exc

    if manifest.get("schema") != MASS_MANIFEST_SCHEMA:
        raise MassPackError(f"unsupported manifest schema: {manifest.get('schema')!r}")

    mod_id = manifest.get("module_id", "")
    if not isinstance(mod_id, str) or not is_safe_id(mod_id):
        raise MassPackError(f"invalid module_id in manifest: {mod_id!r}")
    dest_subdir = f"m.{mod_id}"
    if manifest.get("dest_subdir") != dest_subdir:
        raise MassPackError(
            f"manifest dest_subdir mismatch: {manifest.get('dest_subdir')!r} != {dest_subdir!r}"
        )

    files = manifest.get("files")
    if not isinstance(files, list) or not files:
        raise MassPackError("manifest files list is empty or invalid")

    expected_sha: dict[str, str] = {}
    for line in raw_files["SHA256SUMS"].decode("utf-8").splitlines():
        if not line.strip():
            continue
        parts = line.split("  ", 1)
        if len(parts) != 2:
            raise MassPackError(f"malformed SHA256SUMS line: {line!r}")
        expected_sha[parts[1]] = parts[0]

    total = 0
    verified_paths: list[str] = []
    for rec in files:
        name = rec.get("name", "")
        rel_path = rec.get("rel_path", "")
        size = rec.get("size")
        sha = rec.get("sha256")
        if not is_safe_res_filename(name):
            raise MassPackError(f"unsafe manifest filename: {name!r}")
        if rel_path != f"{dest_subdir}/{name}":
            raise MassPackError(f"rel_path mismatch: {rel_path!r}")
        if rel_path not in raw_files:
            raise MassPackError(f"missing payload file declared in manifest: {rel_path!r}")
        data = raw_files[rel_path]
        if len(data) != size:
            raise MassPackError(
                f"size mismatch for {rel_path!r}: got {len(data)}, expected {size}"
            )
        digest = _sha256_bytes(data)
        if digest != sha:
            raise MassPackError(
                f"sha256 mismatch for {rel_path!r}: got {digest}, expected {sha}"
            )
        if expected_sha.get(rel_path) != sha:
            raise MassPackError(f"SHA256SUMS mismatch for {rel_path!r}")
        total += len(data)
        verified_paths.append(rel_path)

    if total > max_total_bytes:
        raise MassPackError(f"total payload {total} exceeds limit {max_total_bytes}")
    if total != manifest.get("total_bytes"):
        raise MassPackError(
            f"manifest total_bytes mismatch: {total} != {manifest.get('total_bytes')}"
        )

    store_files_key = f"{dest_subdir}/.store_files"
    allowed = {"manifest.json", "SHA256SUMS", *verified_paths}
    if store_files_key in raw_files:
        allowed.add(store_files_key)
    extras = sorted(set(raw_files.keys()) - allowed)
    if extras:
        raise MassPackError(f"unexpected extra files in bundle: {extras}")

    extracted: list[str] = []
    if unpack_dir is not None and not dry_run:
        target_root = (unpack_dir / dest_subdir).resolve()
        unpack_resolved = unpack_dir.resolve()
        if unpack_resolved not in target_root.parents:
            raise MassPackError("refusing to extract outside unpack_dir")
        target_root.mkdir(parents=True, exist_ok=True)
        for rel_path in verified_paths:
            fname = rel_path.split("/", 1)[1]
            dst = target_root / fname
            dst.write_bytes(raw_files[rel_path])
            extracted.append(str(dst))
        if store_files_key in raw_files:
            sf_dst = target_root / ".store_files"
            sf_dst.write_bytes(raw_files[store_files_key])
            extracted.append(str(sf_dst))

    return {
        "verified": True,
        "dry_run": dry_run,
        "module_id": mod_id,
        "version": manifest.get("version"),
        "dest_dir": manifest.get("dest_dir"),
        "file_count": len(verified_paths),
        "total_bytes": total,
        "extracted": extracted,
    }


def _build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        description="Pack, verify, and unpack o65m MASS high-speed module bundles."
    )
    sub = p.add_subparsers(dest="command", required=True)

    pk = sub.add_parser("pack", help="Pack a .canopus archive or module dir into a MASS bundle.")
    src = pk.add_mutually_exclusive_group(required=True)
    src.add_argument("--canopus", type=Path, help="Input .canopus USTAR tar package.")
    src.add_argument("--module-dir", type=Path, help="Input module directory.")
    pk.add_argument("--resource", type=Path, action="append", default=[], help="Extra resource file/dir.")
    pk.add_argument("--id", dest="module_id", help="Module ID (a-z, 0-9, _, -).")
    pk.add_argument("--version", default="0.1.0", help="Module version string.")
    pk.add_argument("--target", default=DEFAULT_TARGET_ID, help="Target firmware ID.")
    pk.add_argument("--max-file-bytes", type=int, default=DEFAULT_MAX_FILE_BYTES)
    pk.add_argument("--max-total-bytes", type=int, default=DEFAULT_MAX_TOTAL_BYTES)
    pk.add_argument("-o", "--output", type=Path, required=True, help="Output .mass.tar path.")
    pk.add_argument("--json", action="store_true", help="Print manifest as JSON.")

    vf = sub.add_parser("verify", help="Verify a MASS bundle's manifest and SHA-256 checksums.")
    vf.add_argument("bundle", type=Path, help="Path to .mass.tar bundle.")
    vf.add_argument("--max-file-bytes", type=int, default=DEFAULT_MAX_FILE_BYTES)
    vf.add_argument("--max-total-bytes", type=int, default=DEFAULT_MAX_TOTAL_BYTES)
    vf.add_argument("--json", action="store_true", help="Print result as JSON.")

    up = sub.add_parser("unpack", help="Verify and unpack a MASS bundle into <dest>/m.<id>/.")
    up.add_argument("bundle", type=Path, help="Path to .mass.tar bundle.")
    up.add_argument("-d", "--dest", type=Path, required=True, help="Destination root directory.")
    up.add_argument("--dry-run", action="store_true", help="Validate without writing files.")
    up.add_argument("--max-file-bytes", type=int, default=DEFAULT_MAX_FILE_BYTES)
    up.add_argument("--max-total-bytes", type=int, default=DEFAULT_MAX_TOTAL_BYTES)
    up.add_argument("--json", action="store_true", help="Print result as JSON.")
    return p


def main(argv: list[str] | None = None) -> int:
    args = _build_parser().parse_args(argv)
    try:
        if args.command == "pack":
            res = pack_mass_module(
                args.output,
                canopus_pkg=args.canopus,
                module_dir=args.module_dir,
                extra_resources=args.resource,
                module_id=args.module_id,
                version=args.version,
                target_id=args.target,
                max_file_bytes=args.max_file_bytes,
                max_total_bytes=args.max_total_bytes,
            )
            if args.json:
                print(json.dumps(res, indent=2, sort_keys=True))
            else:
                print(
                    f"packed {res['module_id']} v{res['version']} -> {args.output} "
                    f"({res['file_count']} files, {res['total_bytes']} bytes, dest={res['dest_dir']})"
                )
        elif args.command == "verify":
            res = verify_and_unpack_mass(
                args.bundle,
                dry_run=True,
                max_file_bytes=args.max_file_bytes,
                max_total_bytes=args.max_total_bytes,
            )
            if args.json:
                print(json.dumps(res, indent=2, sort_keys=True))
            else:
                print(
                    f"verified {res['module_id']} v{res['version']} "
                    f"({res['file_count']} files, {res['total_bytes']} bytes)"
                )
        elif args.command == "unpack":
            res = verify_and_unpack_mass(
                args.bundle,
                unpack_dir=args.dest,
                dry_run=args.dry_run,
                max_file_bytes=args.max_file_bytes,
                max_total_bytes=args.max_total_bytes,
            )
            if args.json:
                print(json.dumps(res, indent=2, sort_keys=True))
            else:
                mode = "dry-run OK" if args.dry_run else f"unpacked {len(res['extracted'])} files"
                print(f"{mode}: {res['module_id']} v{res['version']} -> {args.dest}/m.{res['module_id']}")
    except MassPackError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
