"""Check an offline source ZIP or partition snapshots against the published OTA manifest."""
from __future__ import annotations

import argparse
import hashlib
import json
import zipfile
from pathlib import Path

from scripts.release_ota import TRACKED, VARIANTS


def verify(manifest: dict, slim: Path, source: Path, tag: str, variant: str) -> None:
    name = f"3.110.078_o65m_{variant}_code_slim.zip"
    matches = [e for e in manifest["packages"] if e["name"] == name]
    if len(matches) != 1 or slim.name != name or variant not in VARIANTS:
        raise ValueError("Wrong or unavailable Slim variant")
    entry = matches[0]
    if entry["variant"] != variant or any(tag not in entry[k] for k in (
        "compatible_from_tags", "code_compatible_from_tags", "resource_compatible_from_tags"
    )):
        raise ValueError("Source version is not verified for both code and resources")
    if hashlib.sha256(slim.read_bytes()).hexdigest() != entry["sha256"]:
        raise ValueError("Slim checksum mismatch")
    expected = entry["base_partitions"]
    if set(expected) != TRACKED:
        raise ValueError("Incomplete source manifest")

    def check(n, stream, exact):
        # A raw flash snapshot may extend beyond the image's logical length.
        length = expected[n]["size"]
        h = hashlib.sha256()
        left = length
        while left > 0:
            block = stream.read(min(left, 1024 * 1024))
            if not block:
                break
            h.update(block)
            left -= len(block)
        if left or (exact and stream.read(1)) or h.hexdigest() != expected[n]["sha256"]:
            raise ValueError(f"Source partition mismatch: {n}")

    if source.is_dir():
        for n in sorted(TRACKED):
            with (source / n).open("rb") as stream:
                check(n, stream, False)
    else:
        with zipfile.ZipFile(source) as z:
            for n in sorted(TRACKED):
                if z.namelist().count(n) != 1:
                    raise ValueError(f"Missing or duplicate source partition: {n}")
                with z.open(n) as stream:
                    check(n, stream, True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("slim", type=Path)
    parser.add_argument("source", type=Path)
    parser.add_argument("--from-tag", required=True)
    parser.add_argument("--variant", choices=VARIANTS, required=True)
    args = parser.parse_args()
    verify(json.loads(args.manifest.read_text()), args.slim, args.source, args.from_tag, args.variant)
    print("Verified the supplied source files and Slim archive. No device was queried.")
