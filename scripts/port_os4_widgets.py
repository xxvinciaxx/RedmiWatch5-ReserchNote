#!/usr/bin/env python3
"""Unified CLI orchestrator for Phase 1 HyperOS 4 widget porting on `o65m`.

Ports HyperOS 4 widget `.res` assets from `grasslte` `vela_app.bin` into `o65m`
`vela_app.bin` by dynamically invoking the per-group porting modules when
available:
  - `port_os4_widgets_health.port_health_widgets` (`health`)
  - `port_os4_widgets_weather_media.port_weather_media_widgets` (`weather`, `media`)
  - `port_os4_widgets_sports_time.port_sports_time_widgets` (`sports`, `time`)

Enforces the `vela_app.bin` flash partition budget (`<= --max-app-size`,
defaulting to `O65M_STOCK_APP_MAX_SIZE`) before writing `--output`.
"""

from __future__ import annotations

import argparse
import hashlib
import importlib
import inspect
import json
import sys
from pathlib import Path
from typing import Any, Callable, Dict, List, Optional, Sequence, Set, Tuple

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from egmi_res_tool import (  # noqa: E402
    DATA_ALIGN,
    IMAGE_PAD_ALIGN,
    O65M_STOCK_APP_MAX_SIZE,
    RomfsDir,
    build_romfs,
    load_bin,
    parse_romfs,
    reorder_romfs_for_delta,
)

VALID_WIDGET_GROUPS: Tuple[str, ...] = ("health", "weather", "media", "sports", "time")

# (module_name, function_name, supported_groups)
PORT_MODULES: Tuple[Tuple[str, str, Tuple[str, ...]], ...] = (
    ("port_os4_widgets_health", "port_health_widgets", ("health",)),
    ("port_os4_widgets_weather_media", "port_weather_media_widgets", ("weather", "media")),
    ("port_os4_widgets_sports_time", "port_sports_time_widgets", ("sports", "time")),
)

GROUP_RES_FILES: Dict[str, Tuple[str, ...]] = {
    "health": ("activities.res", "heartrate.res", "oxygen.res", "sleep.res", "pressure.res"),
    "weather": ("weather.res",),
    "media": ("media.res",),
    "sports": ("sports.res", "sport_record.res"),
    "time": ("timer.res", "chronograph.res", "alarm.res"),
}


def parse_widget_groups(raw: str) -> List[str]:
    """Parse `--widgets` comma-separated list into a deduplicated ordered list."""
    tokens = [t.strip().lower() for t in raw.split(",") if t.strip()]
    if not tokens:
        raise ValueError("`--widgets` must specify at least one group or 'all'")
    valid_set = set(VALID_WIDGET_GROUPS) | {"all"}
    unknown = [t for t in tokens if t not in valid_set]
    if unknown:
        raise ValueError(
            f"Unknown widget group(s): {', '.join(unknown)}. "
            f"Allowed: all, {', '.join(VALID_WIDGET_GROUPS)}"
        )
    if "all" in tokens:
        return list(VALID_WIDGET_GROUPS)
    seen: Set[str] = set()
    ordered: List[str] = []
    for t in tokens:
        if t not in seen:
            seen.add(t)
            ordered.append(t)
    return ordered


def _snapshot_res_sizes(root: RomfsDir) -> Dict[str, int]:
    """Return mapping of top-level `.res` filename -> byte length."""
    sizes: Dict[str, int] = {}
    for entry in root.entries:
        if hasattr(entry, "data") and entry.name.endswith(".res"):
            sizes[entry.name] = len(entry.data)
    return sizes


def _walk_romfs_files(root: RomfsDir, prefix: str = "") -> Dict[str, bytes]:
    """Flatten all RomfsFile entries in `root` into `{rel_path: bytes}`."""
    out: Dict[str, bytes] = {}
    for entry in root.entries:
        rel = f"{prefix}/{entry.name}" if prefix else entry.name
        if isinstance(entry, RomfsDir):
            out.update(_walk_romfs_files(entry, rel))
        elif hasattr(entry, "data"):
            out[rel] = entry.data
    return out


def _collect_o65_res_map(root: RomfsDir, allowed_res: Optional[Set[str]] = None) -> Dict[str, bytes]:
    """Extract top-level `.res` files from `root`, optionally filtered to `allowed_res`."""
    res_map: Dict[str, bytes] = {}
    for entry in root.entries:
        if hasattr(entry, "data") and entry.name.endswith(".res"):
            if allowed_res is None or entry.name in allowed_res:
                res_map[entry.name] = entry.data
    return res_map


def _apply_res_updates(root: RomfsDir, updates: Dict[str, bytes]) -> None:
    """Write updated `.res` byte payloads back into `root` in-place."""
    if not updates:
        return
    for entry in root.entries:
        if hasattr(entry, "data") and entry.name in updates:
            entry.data = updates[entry.name]


def _extract_replaced_counts(result: Any) -> Dict[str, int]:
    """Best-effort extraction of `{res_name: replaced_count}` from module return/stats dict."""
    counts: Dict[str, int] = {}
    if not isinstance(result, dict):
        return counts
    for key in ("packs", "res_stats", "by_res", "files", "per_res"):
        sub = result.get(key)
        if isinstance(sub, dict):
            result = sub
            break
    for k, v in result.items():
        if not isinstance(k, str):
            continue
        res_name = k if k.endswith(".res") else (f"{k}.res" if k in ("weather", "media") else None)
        if res_name is None:
            continue
        if isinstance(v, int):
            counts[res_name] = v
        elif isinstance(v, dict):
            for ck in (
                "replaced",
                "replaced_count",
                "ported_entries",
                "ported_count",
                "total",
                "count",
                "entries_replaced",
            ):
                if isinstance(v.get(ck), int):
                    counts[res_name] = v[ck]
                    break
    return counts


def _invoke_port_func(
    func: Callable[..., Any],
    o65m_root: RomfsDir,
    grasslte_root: RomfsDir,
    grasslte_map: Dict[str, bytes],
    selected_groups: Sequence[str],
    dry_run: bool,
) -> Tuple[Any, Dict[str, Any]]:
    """Invoke a sister widget-porting function using signature-aware args/kwargs."""
    sig = inspect.signature(func)
    params = sig.parameters
    param_names = list(params.keys())
    has_var_kw = any(p.kind == inspect.Parameter.VAR_KEYWORD for p in params.values())

    use_map_contract = bool(param_names) and ("map" in param_names[0].lower())
    stats_bag: Dict[str, Any] = {}
    kwargs: Dict[str, Any] = {}

    if use_map_contract:
        allowed_res: Set[str] = set()
        for g in selected_groups:
            allowed_res.update(GROUP_RES_FILES.get(g, ()))
        o65_map = _collect_o65_res_map(o65m_root, allowed_res or None)
        pos_args: List[Any] = [o65_map, grasslte_map]
        if "stats" in params:
            kwargs["stats"] = stats_bag
        elif "stats_out" in params:
            kwargs["stats_out"] = stats_bag
    else:
        pos_args = [o65m_root, grasslte_root]

    if "groups" in params or has_var_kw:
        if "groups" in params:
            kwargs["groups"] = list(selected_groups)
    elif "widgets" in params:
        kwargs["widgets"] = list(selected_groups)

    if "dry_run" in params:
        kwargs["dry_run"] = dry_run

    ret = func(*pos_args, **kwargs)
    if use_map_contract and isinstance(ret, dict):
        byte_updates = {
            k: bytes(v)
            for k, v in ret.items()
            if isinstance(k, str) and k.endswith(".res") and isinstance(v, (bytes, bytearray))
        }
        _apply_res_updates(o65m_root, byte_updates)
    return ret, stats_bag


def _format_summary_table(rows: Sequence[Dict[str, Any]]) -> str:
    """Format a readable ASCII table of per-`.res` porting results."""
    headers = ("RES File", "Module", "Replaced", "Before (B)", "After (B)", "Delta (B)")
    if not rows:
        return "  (no .res files modified)"
    str_rows = [
        (
            str(r["res_file"]),
            str(r["module"]),
            str(r["replaced"]),
            f"{r['before_bytes']:,}",
            f"{r['after_bytes']:,}",
            f"{r['delta_bytes']:+,}",
        )
        for r in rows
    ]
    widths = [
        max(len(headers[i]), *(len(sr[i]) for sr in str_rows)) for i in range(len(headers))
    ]
    fmt = (
        f"  {{:<{widths[0]}}}  {{:<{widths[1]}}}  {{:>{widths[2]}}}  "
        f"{{:>{widths[3]}}}  {{:>{widths[4]}}}  {{:>{widths[5]}}}"
    )
    lines = [
        fmt.format(*headers),
        "  " + "  ".join("-" * w for w in widths),
    ]
    for sr in str_rows:
        lines.append(fmt.format(*sr))
    return "\n".join(lines)


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=(
            "Unified Phase 1 HyperOS 4 widget `.res` porter for o65m vela_app.bin "
            "using grasslte vela_app.bin."
        )
    )
    parser.add_argument(
        "--o65m-app",
        type=Path,
        required=True,
        help="Path to input o65m vela_app.bin (or zip/dir containing it)",
    )
    parser.add_argument(
        "--grasslte-app",
        type=Path,
        required=True,
        help="Path to grasslte vela_app.bin (or mcu_res_ota.zip / dir containing it)",
    )
    parser.add_argument(
        "--output",
        type=Path,
        required=True,
        help="Path to output patched o65m vela_app.bin",
    )
    parser.add_argument(
        "--widgets",
        default="all",
        help="Comma-separated widget groups: all|health|weather|media|sports|time (default: all)",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Run porting and budget check without writing --output",
    )
    parser.add_argument(
        "--stats-json",
        type=Path,
        default=None,
        help="Optional path to write JSON porting statistics",
    )
    parser.add_argument(
        "--max-app-size",
        type=int,
        default=O65M_STOCK_APP_MAX_SIZE,
        help=f"Maximum allowed vela_app.bin size in bytes (default: {O65M_STOCK_APP_MAX_SIZE})",
    )
    return parser


def run_port(args: argparse.Namespace) -> Tuple[int, Dict[str, Any]]:
    """Execute widget porting pipeline and return `(exit_code, stats_dict)`."""
    selected_groups = parse_widget_groups(args.widgets)
    selected_set = set(selected_groups)

    o65m_raw = load_bin(args.o65m_app, "vela_app.bin")
    grasslte_raw = load_bin(args.grasslte_app, "vela_app.bin")

    vol_name, o_root, _ = parse_romfs(o65m_raw, verify_checksums=True)
    _, g_root, _ = parse_romfs(grasslte_raw, verify_checksums=False)
    grasslte_map = _walk_romfs_files(g_root)

    module_statuses: List[Dict[str, Any]] = []
    res_rows: List[Dict[str, Any]] = []

    for mod_name, func_name, mod_groups in PORT_MODULES:
        active_groups = [g for g in mod_groups if g in selected_set]
        if not active_groups:
            module_statuses.append(
                {
                    "module": mod_name,
                    "function": func_name,
                    "groups": list(mod_groups),
                    "active_groups": [],
                    "status": "skipped_by_filter",
                }
            )
            continue

        try:
            mod = importlib.import_module(mod_name)
            func = getattr(mod, func_name, None)
            if func is None or not callable(func):
                module_statuses.append(
                    {
                        "module": mod_name,
                        "function": func_name,
                        "groups": list(mod_groups),
                        "active_groups": active_groups,
                        "status": "missing_entrypoint",
                    }
                )
                print(
                    f"[OS4_WIDGETS] Skipping {mod_name}.{func_name}: entrypoint not found"
                )
                continue
        except ImportError:
            module_statuses.append(
                {
                    "module": mod_name,
                    "function": func_name,
                    "groups": list(mod_groups),
                    "active_groups": active_groups,
                    "status": "unavailable",
                }
            )
            print(f"[OS4_WIDGETS] Skipping {mod_name}: module not installed/available")
            continue

        before_sizes = _snapshot_res_sizes(o_root)
        result, stats_bag = _invoke_port_func(
            func, o_root, g_root, grasslte_map, active_groups, args.dry_run
        )
        after_sizes = _snapshot_res_sizes(o_root)
        replaced_counts = _extract_replaced_counts(stats_bag if stats_bag else result)

        all_res_names = sorted(set(before_sizes) | set(after_sizes) | set(replaced_counts))
        mod_row_count = 0
        for rname in all_res_names:
            b_sz = before_sizes.get(rname, 0)
            a_sz = after_sizes.get(rname, 0)
            rep = replaced_counts.get(rname, 0)
            if b_sz != a_sz or rep > 0:
                res_rows.append(
                    {
                        "res_file": rname,
                        "module": mod_name,
                        "replaced": rep,
                        "before_bytes": b_sz,
                        "after_bytes": a_sz,
                        "delta_bytes": a_sz - b_sz,
                    }
                )
                mod_row_count += 1

        module_statuses.append(
            {
                "module": mod_name,
                "function": func_name,
                "groups": list(mod_groups),
                "active_groups": active_groups,
                "status": "ok",
                "modified_res_count": mod_row_count,
            }
        )

    reorder_romfs_for_delta(o_root)
    rebuilt = build_romfs(vol_name, o_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    rebuilt_size = len(rebuilt)
    original_size = len(o65m_raw)
    total_delta = rebuilt_size - original_size
    within_budget = rebuilt_size <= args.max_app_size

    stats: Dict[str, Any] = {
        "o65m_app": str(args.o65m_app),
        "grasslte_app": str(args.grasslte_app),
        "output": str(args.output),
        "widgets": selected_groups,
        "dry_run": bool(args.dry_run),
        "max_app_size": int(args.max_app_size),
        "original_size": original_size,
        "rebuilt_size": rebuilt_size,
        "total_delta_bytes": total_delta,
        "total_replaced": sum(r["replaced"] for r in res_rows),
        "within_budget": within_budget,
        "modules": module_statuses,
        "res_summary": res_rows,
    }

    print(f"[OS4_WIDGETS] Groups: {', '.join(selected_groups)} (dry_run={bool(args.dry_run)})")
    print(_format_summary_table(res_rows))
    print(
        f"[OS4_WIDGETS] Size: {original_size:,} B -> {rebuilt_size:,} B "
        f"(delta={total_delta:+,} B, budget={args.max_app_size:,} B, "
        f"headroom={args.max_app_size - rebuilt_size:+,} B)"
    )

    if args.stats_json is not None:
        args.stats_json.parent.mkdir(parents=True, exist_ok=True)
        args.stats_json.write_text(json.dumps(stats, indent=2) + "\n", encoding="utf-8")
        print(f"[OS4_WIDGETS] Wrote stats JSON: {args.stats_json}")

    if not within_budget:
        print(
            f"[OS4_WIDGETS] ERROR: Rebuilt vela_app.bin ({rebuilt_size:,} B) exceeds "
            f"flash budget ({args.max_app_size:,} B) by {rebuilt_size - args.max_app_size:,} B",
            file=sys.stderr,
        )
        return 1, stats

    if not args.dry_run:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_bytes(rebuilt)
        sha = hashlib.sha256(rebuilt).hexdigest()[:12]
        print(f"[OS4_WIDGETS] Wrote {args.output} ({rebuilt_size:,} B, sha256={sha})")
    else:
        print(f"[OS4_WIDGETS] Dry-run complete; did not write {args.output}")

    return 0, stats


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)
    try:
        rc, _ = run_port(args)
        return rc
    except Exception as exc:
        print(f"[OS4_WIDGETS] ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
