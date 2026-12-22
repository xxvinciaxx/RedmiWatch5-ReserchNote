"""Reuse the published, signed HRV RPK when the app's build inputs are unchanged."""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import tempfile
import zipfile
from pathlib import Path

from scripts.release_ota import download_verified, github_assets, previous_release

APP = Path("hrv_quickapp")
MANIFEST = APP / "src/manifest.json"
PACKAGE = "com.hrv.o65m"


def inputs_changed(tag: str, manifest: dict) -> bool:
    # Compare actual app inputs, not firmware tags or tests. During migration
    # the checked-in version differs from the one CI baked into the old RPK.
    old = json.loads(subprocess.check_output(["git", "show", f"{tag}:{MANIFEST}"]))
    old.update({key: manifest[key] for key in ("versionName", "versionCode")})
    paths = subprocess.check_output([
        "git", "diff", "--name-only", tag, "--", str(APP / "src"),
        str(APP / "package.json"), str(APP / "package-lock.json"),
        f":(exclude){MANIFEST}",
    ])
    return bool(paths) or old != manifest


def reuse(tag: str, asset: dict, manifest: dict, output: Path) -> bool:
    name = asset["name"]
    if Path(name).name != name or not name.startswith(PACKAGE + ".release."):
        raise ValueError("Unexpected HRV release artifact")
    with tempfile.TemporaryDirectory() as td:
        path = Path(td) / name
        download_verified(tag, asset, path)
        with zipfile.ZipFile(path) as z:
            published = json.loads(z.read("manifest.json"))
        if published["package"] != PACKAGE or manifest["package"] != PACKAGE:
            raise ValueError("Wrong HRV app ID")
        if name != f"{PACKAGE}.release.{published['versionName']}.rpk":
            raise ValueError("HRV release filename/version mismatch")
        same_name = manifest["versionName"] == published["versionName"]
        if manifest["versionCode"] > published["versionCode"] and not same_name:
            return False
        if not same_name or manifest["versionCode"] != published["versionCode"] or inputs_changed(tag, manifest):
            raise ValueError("Bump HRV versionName and increase versionCode in hrv_quickapp/src/manifest.json")
        output.mkdir(parents=True, exist_ok=True)
        (output / name).write_bytes(path.read_bytes())
        print(f"Reusing {name} from {tag}")
        return True


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tag", default="")
    args = parser.parse_args()
    previous = previous_release(args.tag)
    reused = False
    if previous:
        matches = [a for a in github_assets(previous)
                   if a["name"].startswith(PACKAGE + ".release.") and a["name"].endswith(".rpk")]
        if len(matches) != 1:
            raise ValueError(f"Expected one verified HRV RPK in {previous}")
        reused = reuse(previous, matches[0], json.loads(MANIFEST.read_text()), APP / "dist")
    if not previous and args.tag:
        raise RuntimeError("Cannot verify the previous HRV release before publishing")
    if os.getenv("GITHUB_OUTPUT"):
        with open(os.environ["GITHUB_OUTPUT"], "a") as f:
            print(f"reused={str(reused).lower()}", file=f)


if __name__ == "__main__":
    main()
