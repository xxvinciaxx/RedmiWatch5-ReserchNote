#!/usr/bin/env python3
"""Single-command pre-release health check for o65m-hyperos4-hybrid.

Pure Python 3 stdlib CLI that validates:
  1. All Canopus.toml manifests under canopus/modules/.
  2. All GitHub Actions workflows under .github/workflows/*.yml (YAML syntax +
     no deprecated Node 20 actions).
  3. Python unit tests matching scripts/test_*.py (skippable via --skip-py).
  4. Host C test suites (test_boot_init.c, test_store_bridge.c, test_ui_boost.c)
     compiled with `gcc -std=c11 -Wall -Wextra -Werror` (skippable via --skip-c).
"""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from typing import Any

try:
    import tomllib  # Python 3.11+
except ModuleNotFoundError:  # pragma: no cover - fallback for Python < 3.11
    tomllib = None

DEPRECATED_NODE20_ACTIONS: tuple[str, ...] = (
    "actions/checkout@v4",
    "actions/setup-python@v5",
    "actions/setup-node@v4",
    "actions/upload-artifact@v4",
    "actions/download-artifact@v4",
    "actions/cache@v4",
)

HOST_C_TESTS: tuple[str, ...] = (
    "scripts/test_boot_init.c",
    "scripts/test_store_bridge.c",
    "scripts/test_ui_boost.c",
    "scripts/test_widget_glass_hook.c",
)

REQUIRED_MODULE_FIELDS: tuple[str, ...] = (
    "id",
    "version",
    "kind",
    "language",
    "canopus_abi",
    "description",
)


def _strip_toml_comment(line: str) -> str:
    in_single = False
    in_double = False
    escaped = False
    for idx, ch in enumerate(line):
        if escaped:
            escaped = False
            continue
        if ch == "\\" and in_double:
            escaped = True
            continue
        if ch == "'" and not in_double:
            in_single = not in_single
        elif ch == '"' and not in_single:
            in_double = not in_double
        elif ch == "#" and not in_single and not in_double:
            return line[:idx]
    return line


def _parse_toml_value(raw: str) -> Any:
    val = raw.strip()
    if not val:
        raise ValueError("empty TOML value")
    if val.startswith('"') and val.endswith('"') and len(val) >= 2:
        return val[1:-1].replace('\\"', '"').replace("\\\\", "\\")
    if val.startswith("'") and val.endswith("'") and len(val) >= 2:
        return val[1:-1]
    if val.lower() == "true":
        return True
    if val.lower() == "false":
        return False
    if val.startswith("[") and val.endswith("]"):
        inner = val[1:-1].strip()
        if not inner:
            return []
        items: list[Any] = []
        buf: list[str] = []
        in_single = False
        in_double = False
        for ch in inner:
            if ch == "'" and not in_double:
                in_single = not in_single
            elif ch == '"' and not in_single:
                in_double = not in_double
            if ch == "," and not in_single and not in_double:
                item = "".join(buf).strip()
                if item:
                    items.append(_parse_toml_value(item))
                buf = []
            else:
                buf.append(ch)
        tail = "".join(buf).strip()
        if tail:
            items.append(_parse_toml_value(tail))
        return items
    if re.fullmatch(r"-?\d+", val):
        return int(val)
    raise ValueError(f"unsupported TOML value: {val!r}")


def _fallback_parse_toml(text: str) -> dict[str, Any]:
    """Minimal stdlib TOML parser for Canopus.toml when tomllib is unavailable."""
    data: dict[str, Any] = {}
    current_section: dict[str, Any] = data
    lines = text.splitlines()
    i = 0
    while i < len(lines):
        line = _strip_toml_comment(lines[i]).strip()
        i += 1
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            sec_name = line[1:-1].strip()
            if not sec_name or "[" in sec_name or "]" in sec_name:
                raise ValueError(f"invalid TOML section header: {line!r}")
            node = data
            for part in sec_name.split("."):
                part = part.strip()
                if not part:
                    raise ValueError(f"invalid TOML section name: {sec_name!r}")
                node = node.setdefault(part, {})
                if not isinstance(node, dict):
                    raise ValueError(f"section conflicts with value: {sec_name!r}")
            current_section = node
            continue
        if "=" not in line:
            raise ValueError(f"invalid TOML line (expected key=value): {line!r}")
        key, raw_val = line.split("=", 1)
        key = key.strip()
        raw_val = raw_val.strip()
        if not key:
            raise ValueError(f"empty TOML key on line: {line!r}")
        if raw_val.startswith("[") and not raw_val.endswith("]"):
            chunks = [raw_val]
            while i < len(lines):
                nxt = _strip_toml_comment(lines[i]).strip()
                i += 1
                if nxt:
                    chunks.append(nxt)
                if nxt.endswith("]"):
                    break
            raw_val = " ".join(chunks)
            if not raw_val.endswith("]"):
                raise ValueError(f"unterminated TOML array for key {key!r}")
        current_section[key] = _parse_toml_value(raw_val)
    return data


def parse_toml_file(path: Path) -> dict[str, Any]:
    raw_bytes = path.read_bytes()
    if tomllib is not None:
        return tomllib.loads(raw_bytes.decode("utf-8"))
    return _fallback_parse_toml(raw_bytes.decode("utf-8"))


def validate_manifest(path: Path) -> list[str]:
    """Validate a single Canopus.toml manifest. Returns a list of error strings."""
    errors: list[str] = []
    try:
        data = parse_toml_file(path)
    except Exception as exc:
        return [f"{path}: invalid TOML ({exc})"]

    if "schema" not in data or not isinstance(data["schema"], int):
        errors.append(f"{path}: missing or non-integer 'schema'")

    mod = data.get("module")
    if not isinstance(mod, dict):
        errors.append(f"{path}: missing [module] table")
    else:
        for field in REQUIRED_MODULE_FIELDS:
            val = mod.get(field)
            if not isinstance(val, str) or not val.strip():
                errors.append(f"{path}: [module].{field} must be a non-empty string")

    build = data.get("build")
    if not isinstance(build, dict):
        errors.append(f"{path}: missing [build] table")
    else:
        sources = build.get("sources")
        if not isinstance(sources, list) or not sources:
            errors.append(f"{path}: [build].sources must be a non-empty list")
        else:
            for src in sources:
                if not isinstance(src, str) or not src.strip():
                    errors.append(f"{path}: invalid entry in [build].sources: {src!r}")
                    continue
                src_path = path.parent / src
                if not src_path.exists():
                    errors.append(f"{path}: missing source file '{src}'")

    targets = data.get("targets")
    if not isinstance(targets, dict):
        errors.append(f"{path}: missing [targets] table")
    else:
        include = targets.get("include")
        if not isinstance(include, list) or not include or not all(
            isinstance(t, str) and t.strip() for t in include
        ):
            errors.append(f"{path}: [targets].include must be a non-empty list of strings")

    resources = data.get("resources")
    if resources is not None:
        if not isinstance(resources, dict):
            errors.append(f"{path}: [resources] must be a table")
        else:
            files = resources.get("files", [])
            if not isinstance(files, list):
                errors.append(f"{path}: [resources].files must be a list")
            else:
                for rel in files:
                    if not isinstance(rel, str) or not rel.strip():
                        errors.append(f"{path}: invalid entry in [resources].files: {rel!r}")
                        continue
                    res_path = path.parent / rel
                    if not res_path.exists():
                        errors.append(f"{path}: missing resource file '{rel}'")

    return errors


def check_manifests(repo_root: Path) -> dict[str, Any]:
    modules_dir = repo_root / "canopus" / "modules"
    manifests = sorted(modules_dir.glob("*/Canopus.toml")) if modules_dir.is_dir() else []
    errors: list[str] = []
    if not manifests:
        errors.append(f"No Canopus.toml manifests found under {modules_dir}")
    for manifest in manifests:
        errors.extend(validate_manifest(manifest))
    return {
        "name": "manifests",
        "ok": len(errors) == 0,
        "count": len(manifests),
        "errors": errors,
    }


def _strip_yaml_comment(line: str) -> str:
    in_single = False
    in_double = False
    for idx, ch in enumerate(line):
        if ch == "'" and not in_double:
            in_single = not in_single
        elif ch == '"' and not in_single:
            in_double = not in_double
        elif ch == "#" and not in_single and not in_double:
            if idx == 0 or line[idx - 1].isspace():
                return line[:idx]
    return line


def _validate_yaml_syntax(text: str) -> str | None:
    """Pure-stdlib sanity check for GitHub Actions YAML syntax. Returns error or None."""
    if not text.strip():
        return "empty YAML file"

    in_block_scalar = False
    block_indent = 0
    seen_mapping = False

    for lineno, raw_line in enumerate(text.splitlines(), start=1):
        stripped_nl = raw_line.rstrip("\r\n")
        if not stripped_nl.strip():
            continue
        indent = len(stripped_nl) - len(stripped_nl.lstrip(" "))
        if "\t" in stripped_nl[: indent + 1]:
            return f"line {lineno}: tab character used for indentation"

        if in_block_scalar:
            if indent > block_indent:
                continue
            in_block_scalar = False

        content = _strip_yaml_comment(stripped_nl).strip()
        if not content or content in ("---", "..."):
            continue

        # Reject unmatched single/double quotes on non-block scalar lines
        s_open = False
        d_open = False
        escaped = False
        for ch in content:
            if escaped:
                escaped = False
                continue
            if ch == "\\" and d_open:
                escaped = True
                continue
            if ch == "'" and not d_open:
                s_open = not s_open
            elif ch == '"' and not s_open:
                d_open = not d_open
        if s_open or d_open:
            return f"line {lineno}: unmatched quote"

        if content.startswith("- "):
            item = content[2:].strip()
            if item.endswith(("|", ">", "|-", ">-", "|+", ">+")):
                in_block_scalar = True
                block_indent = indent
            continue

        if re.match(r"^[A-Za-z0-9_.\"'/-]+\s*:", content) or content.startswith("{") or content.startswith("["):
            seen_mapping = True
            after_colon = content.split(":", 1)[1].strip() if ":" in content else ""
            if after_colon in ("|", ">", "|-", ">-", "|+", ">+"):
                in_block_scalar = True
                block_indent = indent
            continue

        if content == "-":
            continue

        # Continuation lines for multi-line values or flow collections are allowed
        if indent == 0:
            return f"line {lineno}: invalid top-level YAML entry: {content!r}"

    if not seen_mapping:
        return "no YAML mappings found"
    return None


def validate_workflow(path: Path) -> list[str]:
    """Validate a single workflow YAML file for syntax and Node 20 deprecated actions."""
    errors: list[str] = []
    try:
        text = path.read_text(encoding="utf-8")
    except Exception as exc:
        return [f"{path}: unable to read file ({exc})"]

    yaml_err = _validate_yaml_syntax(text)
    if yaml_err is not None:
        errors.append(f"{path}: invalid YAML ({yaml_err})")

    for lineno, raw_line in enumerate(text.splitlines(), start=1):
        line = _strip_yaml_comment(raw_line).strip()
        match = re.match(r"^(?:-\s*)?uses:\s*['\"]?([^'\"\s]+)['\"]?", line)
        if not match:
            continue
        action_ref = match.group(1)
        for deprecated in DEPRECATED_NODE20_ACTIONS:
            if action_ref == deprecated or action_ref.startswith(deprecated + "@"):
                errors.append(
                    f"{path}:{lineno}: deprecated Node 20 action '{action_ref}' "
                    f"(upgrade past {deprecated})"
                )
    return errors


def check_workflows(repo_root: Path) -> dict[str, Any]:
    wf_dir = repo_root / ".github" / "workflows"
    workflows = sorted(wf_dir.glob("*.yml")) if wf_dir.is_dir() else []
    errors: list[str] = []
    if not workflows:
        errors.append(f"No workflow YAML files found under {wf_dir}")
    for wf in workflows:
        errors.extend(validate_workflow(wf))
    return {
        "name": "workflows",
        "ok": len(errors) == 0,
        "count": len(workflows),
        "errors": errors,
    }


def check_python_tests(repo_root: Path) -> dict[str, Any]:
    import importlib.util

    scripts_dir = repo_root / "scripts"
    test_files = sorted(scripts_dir.glob("test_*.py")) if scripts_dir.is_dir() else []
    errors: list[str] = []
    skipped: list[str] = []
    if not test_files:
        errors.append(f"No Python tests found under {scripts_dir}/test_*.py")
        return {"name": "python_tests", "ok": False, "count": 0, "skipped": [], "errors": errors}

    has_unicorn = importlib.util.find_spec("unicorn") is not None
    passed = 0
    for test_file in test_files:
        if test_file.name == "test_capture_startup_candidate.py" and not has_unicorn:
            skipped.append(f"{test_file.name} (optional dependency 'unicorn' not installed)")
            continue
        cmd = [
            sys.executable,
            "-m",
            "unittest",
            "discover",
            "-s",
            str(scripts_dir),
            "-p",
            test_file.name,
        ]
        proc = subprocess.run(
            cmd,
            cwd=str(repo_root),
            capture_output=True,
            text=True,
            check=False,
        )
        if proc.returncode != 0:
            tail = (proc.stderr or proc.stdout).strip().splitlines()[-15:]
            errors.append(
                f"{test_file.name} exited with {proc.returncode}:\n" + "\n".join(tail)
            )
        else:
            passed += 1

    return {
        "name": "python_tests",
        "ok": len(errors) == 0,
        "count": len(test_files),
        "passed": passed,
        "skipped": skipped,
        "errors": errors,
    }


def check_c_tests(repo_root: Path) -> dict[str, Any]:
    gcc = shutil.which("gcc")
    if not gcc:
        return {
            "name": "c_tests",
            "ok": False,
            "count": 0,
            "errors": ["gcc not found in PATH"],
        }

    errors: list[str] = []
    passed = 0
    with tempfile.TemporaryDirectory(prefix="o65m_preflight_") as tmp_dir:
        for rel in HOST_C_TESTS:
            src = repo_root / rel
            if not src.is_file():
                errors.append(f"missing C test file: {rel}")
                continue
            out_bin = Path(tmp_dir) / src.stem
            compile_cmd = [
                gcc,
                "-std=c11",
                "-Wall",
                "-Wextra",
                "-Werror",
                str(src),
                "-o",
                str(out_bin),
            ]
            c_proc = subprocess.run(
                compile_cmd,
                cwd=str(repo_root),
                capture_output=True,
                text=True,
                check=False,
            )
            if c_proc.returncode != 0:
                errors.append(f"{rel}: compile failed:\n{(c_proc.stderr or c_proc.stdout).strip()}")
                continue
            r_proc = subprocess.run(
                [str(out_bin)],
                cwd=str(repo_root),
                capture_output=True,
                text=True,
                check=False,
            )
            if r_proc.returncode != 0:
                errors.append(f"{rel}: runtime failed (rc={r_proc.returncode}):\n{(r_proc.stderr or r_proc.stdout).strip()}")
                continue
            passed += 1

    return {
        "name": "c_tests",
        "ok": len(errors) == 0 and passed == len(HOST_C_TESTS),
        "count": len(HOST_C_TESTS),
        "passed": passed,
        "errors": errors,
    }


def run_preflight(
    repo_root: Path,
    skip_py: bool = False,
    skip_c: bool = False,
) -> dict[str, Any]:
    checks: list[dict[str, Any]] = [
        check_manifests(repo_root),
        check_workflows(repo_root),
    ]
    if not skip_py:
        checks.append(check_python_tests(repo_root))
    if not skip_c:
        checks.append(check_c_tests(repo_root))

    all_ok = all(item["ok"] for item in checks)
    return {
        "ok": all_ok,
        "repo_root": str(repo_root),
        "checks": checks,
    }


def build_parser() -> argparse.ArgumentParser:
    default_root = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(
        description="Pre-release health check for o65m-hyperos4-hybrid."
    )
    parser.add_argument(
        "--repo-root",
        type=Path,
        default=default_root,
        help="Repository root directory (defaults to parent of scripts/).",
    )
    parser.add_argument(
        "--skip-py",
        action="store_true",
        help="Skip Python unittest discovery and execution.",
    )
    parser.add_argument(
        "--skip-c",
        action="store_true",
        help="Skip compiling and running host C test suites.",
    )
    parser.add_argument(
        "--json",
        action="store_true",
        help="Output summary as JSON.",
    )
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    summary = run_preflight(
        repo_root=args.repo_root.resolve(),
        skip_py=args.skip_py,
        skip_c=args.skip_c,
    )
    if args.json:
        print(json.dumps(summary, indent=2))
    else:
        for check in summary["checks"]:
            status = "PASS" if check["ok"] else "FAIL"
            print(f"[{status}] {check['name']} ({check['count']} checked)")
            for item in check.get("skipped", []):
                print(f"  - SKIP: {item}")
            for err in check["errors"]:
                print(f"  - {err}")
        overall = "PASS" if summary["ok"] else "FAIL"
        print(f"Preflight result: {overall}")
    return 0 if summary["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
