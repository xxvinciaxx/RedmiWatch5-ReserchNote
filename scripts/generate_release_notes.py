#!/usr/bin/env python3
"""Generate accurate, diff-driven GitHub Release notes for o65m-hyperos4-hybrid.

Inspects git history between the previous `v*` release tag and HEAD so every
release explicitly states:
  1. Whether any firmware image / pre-baked component changed (or explicitly
     declares "无固件改动 / No Firmware Changes" when untouched).
  2. Exactly which Canopus modules (.canopus), QuickApps (.rpk), host tools,
     Docker dashboard, or docs changed — with old -> new versions.
  3. A concise commit changelog since the previous release tag.
"""

from __future__ import annotations

import argparse
import json
import subprocess
import tomllib
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parent.parent

# Paths whose modification changes one or more built firmware images.
FIRMWARE_PATH_LABELS: list[tuple[str, str, str]] = [
    ("tools/o65m-pack/", "o65m-pack 固件打包与补丁器", "o65m-pack firmware patcher/packer"),
    ("patch_rmw5.py", "AP 固件补丁脚本", "AP firmware patch script"),
    ("scripts/patch_o65m_3110078.py", "o65m 3.110.078 补丁脚本", "o65m 3.110.078 patch script"),
    ("scripts/patch_quickapp_romfs.py", "QuickApp ROMFS 精简/注入器", "QuickApp ROMFS debloat/injector"),
    ("scripts/build_hybrid_private.py", "HyperOS 4 杂交固件构建脚本", "HyperOS 4 hybrid firmware builder"),
    ("scripts/port_hyperos4_assets.py", "HyperOS 4 资源移植脚本", "HyperOS 4 asset porting script"),
    ("scripts/port_q65_assets.py", "红米手表 7 (q65) 资源移植脚本", "Redmi Watch 7 (q65) asset porting script"),
    ("scripts/egmi_res_tool.py", "EGMI 资源打包工具", "EGMI resource packer"),
    ("scripts/release_ota.py", "代码与资源基线选择", "OTA resource baseline selection"),
    ("scripts/build_incremental_ota.py", "增量 OTA 打包工具", "Incremental OTA builder"),
    ("assets/", "固件内置视听/图标资源 (assets/)", "Firmware-baked visual/audio assets (assets/)"),
    ("canopus/canopus_supervisor.elf", "Canopus Supervisor 核心", "Canopus Supervisor core"),
    ("canopus/manager_icon.bin", "Canopus Manager 图标", "Canopus Manager icon"),
    ("canopus/canopus_i18n.bin", "Canopus 多语言资源包", "Canopus i18n pack"),
    ("debug_bridge/hrv_daemon.c", "内置 HRV 守护进程 (hrv_daemon.wasm)", "Pre-baked HRV daemon (hrv_daemon.wasm)"),
    ("debug_bridge/hrv_daemon.wasm", "内置 HRV 守护进程 (hrv_daemon.wasm)", "Pre-baked HRV daemon (hrv_daemon.wasm)"),
    ("debug_bridge/ui_boost.c", "内置 UI 升频守护进程 (ui_boost.wasm)", "Pre-baked UI Boost daemon (ui_boost.wasm)"),
    ("debug_bridge/ui_boost.wasm", "内置 UI 升频守护进程 (ui_boost.wasm)", "Pre-baked UI Boost daemon (ui_boost.wasm)"),
    ("debug_bridge/cpc_boot_init.c", "内置 Canopus 启动器 (cpc_boot_init.wasm)", "Pre-baked Canopus boot init (cpc_boot_init.wasm)"),
    ("debug_bridge/cpc_boot_init.wasm", "内置 Canopus 启动器 (cpc_boot_init.wasm)", "Pre-baked Canopus boot init (cpc_boot_init.wasm)"),
    ("debug_bridge/canopus_store_bridge.c", "内置商店桥接器 (canopus_store_bridge.wasm)", "Pre-baked Store bridge (canopus_store_bridge.wasm)"),
    ("debug_bridge/canopus_store_bridge.wasm", "内置商店桥接器 (canopus_store_bridge.wasm)", "Pre-baked Store bridge (canopus_store_bridge.wasm)"),
]

QUICKAPP_DEFS: list[tuple[str, str, str, str, str]] = [
    (
        "canopus_store/",
        "canopus_store/src/manifest.json",
        "「模块商店」快应用 (`com.canopus.store`)",
        "Canopus Store QuickApp (`com.canopus.store`)",
        "com.canopus.store.release.*.rpk",
    ),
    (
        "hrv_quickapp/",
        "hrv_quickapp/src/manifest.json",
        "「HRV 监测」快应用 (`com.hrv.o65m`，已全线预装于所有固件)",
        "HRV Monitor QuickApp (`com.hrv.o65m`, pre-baked in all firmware builds)",
        "com.hrv.o65m.release.*.rpk",
    ),
    (
        "debug_quickapp/",
        "debug_quickapp/src/manifest.json",
        "「调试桥」快应用 (`com.dbg.o65m`)",
        "Debug Bridge QuickApp (`com.dbg.o65m`)",
        "com.dbg.o65m.release.*.rpk",
    ),
    (
        "iptv_quickapp/",
        "iptv_quickapp/src/manifest.json",
        "IPTV 快应用 (`iptv_quickapp`)",
        "IPTV QuickApp (`iptv_quickapp`)",
        "iptv_quickapp",
    ),
]

PUBLISHED_MODULE_DIRS: list[tuple[str, str]] = [
    ("o65m-core-o65m", "o65m_core"),
    ("video-player-o65m", "video_player"),
    ("cpu-freq-o65m", "cpu_freq"),
    ("scrollbar-o65m", "scrollbar"),
    ("rec-export-o65m", "rec_export"),
    ("sleep-h4-o65m", "sleep_h4"),
    ("pressure-h4-o65m", "pressure_h4"),
    ("breath-h4-o65m", "breath_h4"),
]

SHARED_H4_HEADER = "canopus/modules/h4_health_ui.h"
H4_MODULE_DIRS = ("sleep-h4-o65m", "pressure-h4-o65m", "breath-h4-o65m")


def _run_git(repo_root: Path, *args: str) -> str | None:
    try:
        proc = subprocess.run(
            ["git", *args],
            cwd=repo_root,
            capture_output=True,
            text=True,
            check=True,
        )
        return proc.stdout.strip()
    except (subprocess.CalledProcessError, FileNotFoundError):
        return None


def find_previous_release_tag(repo_root: Path, current_tag: str) -> str | None:
    """Return the most recent `v*` tag before `current_tag`."""
    raw = _run_git(repo_root, "tag", "--list", "v*", "--sort=-version:refname")
    if not raw:
        return None
    tags = [t.strip() for t in raw.splitlines() if t.strip() and t.strip() != current_tag]
    if not tags:
        return None
    for tag in tags:
        # Prefer tags that are ancestors of HEAD (or HEAD~1 if HEAD is tagged)
        rc = subprocess.run(
            ["git", "merge-base", "--is-ancestor", tag, "HEAD"],
            cwd=repo_root,
            capture_output=True,
        ).returncode
        if rc == 0:
            return tag
    return tags[0]


def read_module_versions(repo_root: Path) -> dict[str, str]:
    versions: dict[str, str] = {}
    for folder, mod_id in PUBLISHED_MODULE_DIRS:
        toml_path = repo_root / "canopus" / "modules" / folder / "Canopus.toml"
        if toml_path.is_file():
            data = tomllib.loads(toml_path.read_text(encoding="utf-8"))
            versions[mod_id] = str(data["module"]["version"])
    return versions


def _read_prev_module_version(repo_root: Path, prev_tag: str | None, folder: str) -> str | None:
    if not prev_tag:
        return None
    raw = _run_git(repo_root, "show", f"{prev_tag}:canopus/modules/{folder}/Canopus.toml")
    if not raw:
        return None
    try:
        return str(tomllib.loads(raw)["module"]["version"])
    except Exception:
        return None


def _read_quickapp_version(repo_root: Path, manifest_rel: str, prev_tag: str | None = None) -> str | None:
    if prev_tag:
        raw = _run_git(repo_root, "show", f"{prev_tag}:{manifest_rel}")
        if not raw:
            return None
        try:
            return str(json.loads(raw).get("versionName", "")) or None
        except Exception:
            return None
    p = repo_root / manifest_rel
    if not p.is_file():
        return None
    try:
        return str(json.loads(p.read_text(encoding="utf-8")).get("versionName", "")) or None
    except Exception:
        return None


def get_changed_files(repo_root: Path, prev_tag: str | None) -> list[str]:
    if not prev_tag:
        return []
    raw = _run_git(repo_root, "diff", "--name-only", f"{prev_tag}..HEAD")
    if not raw:
        return []
    return [line.strip() for line in raw.splitlines() if line.strip()]


def get_commit_lines(repo_root: Path, prev_tag: str | None, limit: int = 12) -> list[tuple[str, str]]:
    args = ["log", "--no-merges", f"-n{limit}", "--pretty=format:%h\t%s"]
    if prev_tag:
        args.append(f"{prev_tag}..HEAD")
    raw = _run_git(repo_root, *args)
    if not raw:
        return []
    out: list[tuple[str, str]] = []
    for line in raw.splitlines():
        if "\t" in line:
            sha, subj = line.split("\t", 1)
            out.append((sha.strip(), subj.strip()))
    return out


def classify_changes(
    repo_root: Path,
    changed_files: list[str],
    prev_tag: str | None,
    module_versions: dict[str, str],
) -> dict[str, Any]:
    firmware_zh: list[str] = []
    firmware_en: list[str] = []
    seen_fw: set[str] = set()

    for path in changed_files:
        for prefix, zh_label, en_label in FIRMWARE_PATH_LABELS:
            matched = path.startswith(prefix) if prefix.endswith("/") else path == prefix
            if matched and zh_label not in seen_fw:
                seen_fw.add(zh_label)
                firmware_zh.append(zh_label)
                firmware_en.append(en_label)

    # Canopus modules
    changed_module_dirs: set[str] = set()
    for path in changed_files:
        if path == SHARED_H4_HEADER:
            changed_module_dirs.update(H4_MODULE_DIRS)
        elif path.startswith("canopus/modules/"):
            parts = path.split("/")
            if len(parts) >= 3:
                changed_module_dirs.add(parts[2])

    modules_zh: list[str] = []
    modules_en: list[str] = []
    for folder, mod_id in PUBLISHED_MODULE_DIRS:
        if folder not in changed_module_dirs:
            continue
        cur_v = module_versions.get(mod_id, "?")
        prev_v = _read_prev_module_version(repo_root, prev_tag, folder)
        if prev_v is None and prev_tag is not None:
            modules_zh.append(f"`{mod_id}` (`v{cur_v}`，新增)")
            modules_en.append(f"`{mod_id}` (`v{cur_v}`, new)")
        elif prev_v and prev_v != cur_v:
            modules_zh.append(f"`{mod_id}` (`v{prev_v}` → `v{cur_v}`)")
            modules_en.append(f"`{mod_id}` (`v{prev_v}` → `v{cur_v}`)")
        else:
            modules_zh.append(f"`{mod_id}` (`v{cur_v}`)")
            modules_en.append(f"`{mod_id}` (`v{cur_v}`)")

    # QuickApps
    quickapps_zh: list[str] = []
    quickapps_en: list[str] = []
    for prefix, manifest_rel, zh_name, en_name, _rpk in QUICKAPP_DEFS:
        if any(p.startswith(prefix) for p in changed_files):
            cur_v = _read_quickapp_version(repo_root, manifest_rel)
            prev_v = _read_quickapp_version(repo_root, manifest_rel, prev_tag)
            if cur_v and prev_v and prev_v != cur_v:
                v_str = f" (`v{prev_v}` → `v{cur_v}`)"
            elif cur_v:
                v_str = f" (`v{cur_v}`)"
            else:
                v_str = ""
            quickapps_zh.append(f"{zh_name}{v_str}")
            quickapps_en.append(f"{en_name}{v_str}")

    # Companion tools / server / docs / CI
    other_zh: list[str] = []
    other_en: list[str] = []

    def add_other(cond: bool, zh: str, en: str) -> None:
        if cond and zh not in other_zh:
            other_zh.append(zh)
            other_en.append(en)

    add_other(
        any(
            p in ("debug_bridge/debug_server.py", "debug_bridge/debug_agent.c", "debug_bridge/debug_agent.wasm", "debug_bridge/boot.sh.example")
            for p in changed_files
        ),
        "调试桥宿主机工具与 Agent (`debug_bridge/`)",
        "Debug Bridge host server & agent (`debug_bridge/`)",
    )
    add_other(
        any(p.startswith("rec_export_server/") for p in changed_files),
        "录音机高速导出接收端 (`rec_export_server/`)",
        "Voice Recording high-speed receiver (`rec_export_server/`)",
    )
    add_other(
        any(
            p.startswith(("dashboard/", "deploy/hrv-server/"))
            or p in ("scripts/hrv_dashboard.py", "scripts/hrv_export_server.py", "scripts/hrv_open_export.py")
            for p in changed_files
        ),
        "HRV 网页看板与多格式数据导出服务 (Docker / `hrv_open_export.py`)",
        "HRV Web Dashboard & open data exporter (Docker / `hrv_open_export.py`)",
    )
    add_other(
        any(p.startswith("docs/") or p in ("README.md", "scripts/build_docs_site.py") for p in changed_files),
        "文档与在线指南站点 (`docs/`)",
        "Documentation & portal site (`docs/`)",
    )
    add_other(
        any(
            p.startswith(".github/workflows/")
            or p in ("scripts/build_canopus_store_manifest.py", "scripts/generate_release_notes.py", "scripts/stage_pages_ota.py")
            for p in changed_files
        ),
        "CI 构建、商店清单与发布流程",
        "CI build, store manifest & release automation",
    )

    return {
        "firmware_changed": bool(firmware_zh),
        "firmware_zh": firmware_zh,
        "firmware_en": firmware_en,
        "modules_zh": modules_zh,
        "modules_en": modules_en,
        "quickapps_zh": quickapps_zh,
        "quickapps_en": quickapps_en,
        "other_zh": other_zh,
        "other_en": other_en,
    }


def _build_summary_zh(summary: dict[str, Any], prev_tag: str | None, commits: list[tuple[str, str]]) -> str:
    lines: list[str] = []
    if summary["firmware_changed"]:
        fw_list = "、".join(summary["firmware_zh"])
        lines.append(
            f"> **本次更新说明（含固件改动）**：本次发布包含固件 / 预装组件更新（{fw_list}），"
            "请按下方代码和资源基线选择同档增量包或全量包。"
        )
    else:
        lines.append(
            "> **本次更新说明（无固件改动）**：本次发布不包含任何固件镜像改动，"
            "**已经运行同档上一版完整固件的用户无需重新刷机**。"
        )

    parts: list[str] = []
    if summary["modules_zh"]:
        parts.append(f"- **Canopus 原生模块更新**：{'、'.join(summary['modules_zh'])}（直接在手表 **「模块商店」** 刷新更新即可）")
    if summary["quickapps_zh"]:
        parts.append(f"- **手表端快应用更新**：{'、'.join(summary['quickapps_zh'])}（重新安装对应 `.rpk` 即可）")
    if summary["other_zh"]:
        parts.append(f"- **配套工具 / 服务端 / 文档**：{'、'.join(summary['other_zh'])}")
    if not parts and not summary["firmware_changed"]:
        parts.append("- **组件变更**：无新增组件版本升级（常规构建同步）")

    lines.append(">")
    lines.append(
        "> **适用机型**：仅限 **REDMI Watch 5 eSIM（代号 `o65m`，底包 `3.110.078`）**，"
        "请勿刷入标准蓝牙版或其他型号。刷机前建议核对 `SHA256SUMS.txt`。"
    )

    compare_label = f"（对比 `{prev_tag}`）" if prev_tag else ""
    lines.append("")
    lines.append(f"### 本版更新内容{compare_label}")
    lines.append("")
    lines.extend(parts)
    if commits:
        lines.append("")
        lines.append("<details>")
        lines.append(f"<summary>提交记录（共 {len(commits)} 条）</summary>")
        lines.append("")
        for sha, subj in commits:
            lines.append(f"- `{sha}` {subj}")
        lines.append("")
        lines.append("</details>")
    return "\n".join(lines)


def _build_summary_en(summary: dict[str, Any], prev_tag: str | None, commits: list[tuple[str, str]]) -> str:
    lines: list[str] = []
    if summary["firmware_changed"]:
        fw_list = ", ".join(summary["firmware_en"])
        lines.append(
            f"> **Firmware Changes Included**: This release updates firmware / pre-baked components ({fw_list}). "
            "Check both code and resource baselines below before selecting an incremental package."
        )
    else:
        lines.append(
            "> **No Firmware Changes in This Release**: This release contains no firmware image changes — "
            "**users on the complete previous release of the same variant do not need to re-flash**."
        )

    parts: list[str] = []
    if summary["modules_en"]:
        parts.append(f"- **Updated Canopus Modules**: {', '.join(summary['modules_en'])} (update directly in the on-watch **Canopus Store**)")
    if summary["quickapps_en"]:
        parts.append(f"- **Updated QuickApps**: {', '.join(summary['quickapps_en'])}")
    if summary["other_en"]:
        parts.append(f"- **Tools / Server / Docs**: {', '.join(summary['other_en'])}")
    if not parts and not summary["firmware_changed"]:
        parts.append("- **Component Changes**: No component version bumps (maintenance rebuild)")

    compare_label = f" (since `{prev_tag}`)" if prev_tag else ""
    lines.append("")
    lines.append(f"### What's Changed{compare_label}")
    lines.extend(parts)
    if commits:
        lines.append("")
        for sha, subj in commits[:8]:
            lines.append(f"- `{sha}` {subj}")
    return "\n".join(lines)


def _format_compat_range(tags: list[str] | None, base: str | None) -> str:
    clean = [t for t in (tags or []) if t]
    if len(clean) >= 2:
        return f"{clean[0]} ~ {clean[-1]}"
    if len(clean) == 1:
        return clean[0]
    return base or ""


def resource_notes(manifest: dict | None, tag: str) -> str:
    if manifest is None:
        return "未提供资源清单，请使用同档全量包。 / No verified resource manifest. Use the full ZIP."
    if manifest["release_tag"] != tag:
        raise ValueError("OTA manifest release tag mismatch")
    lines = []
    for entry in manifest["packages"]:
        base = entry.get("resource_base_tag")
        mode = entry.get("resource_mode")
        compat = _format_compat_range(entry.get("compatible_from_tags"), base)
        if entry.get("code_base_tag"):
            tags = entry.get("compatible_from_tags") or []
            if not tags:
                raise ValueError("Empty compatibility intersection")
            change = "仅资源更新" if entry["code_mode"] == "unchanged" else (
                "含资源差分" if mode == "delta" else "仅代码更新")
            lines.append(f"- `{entry['name']}` — {change}，仅限同档完整基线 / Same variant only **{', '.join(tags)}**")
            continue
        hint = "基线未核实，请用全量包 / Unknown base, use full ZIP"
        if mode == "omitted":
            hint = "资源差分超限，请用全量包获取新版资源 / Code only, use full ZIP for new assets"
        elif mode == "delta" and compat:
            hint = (
                f"含资源差分，适用于同档 **{compat}** 直接升级（资源层一致，含完整资源更新） / "
                f"Includes resource delta; directly compatible with same-variant **{compat}**"
            )
        elif mode == "unchanged" and compat:
            hint = (
                f"仅代码更新（本版未改动资源层），适用于同档 **{compat}** 直接升级（沿用同档 {base or compat} 完整资源） / "
                f"Code only (unchanged assets); directly compatible with same-variant **{compat}**"
            )
        lines.append(f"- `{entry['name']}` — {hint}")
    for entry in manifest.get("skipped", []):
        reason = {
            "oversize": "完整差分超限，请使用全量包 / Use the full ZIP",
            "no_base": "基线未核实，请使用全量包 / Use the full ZIP",
            "unchanged": f"与同档 {entry.get('code_base_tag')} 固件一致，无需刷机 / No firmware update needed",
        }[entry["status"]]
        lines.append(f"- `{entry['variant']}` — {reason}")
    return "\n".join(lines)


def render_release_notes(
    tag: str,
    repo_root: Path = REPO_ROOT,
    prev_tag: str | None = None,
    changed_files: list[str] | None = None,
    commits: list[tuple[str, str]] | None = None,
    ota_manifest: dict | None = None,
) -> str:
    if prev_tag is None:
        prev_tag = find_previous_release_tag(repo_root, tag)
    if changed_files is None:
        changed_files = get_changed_files(repo_root, prev_tag)
    if commits is None:
        commits = get_commit_lines(repo_root, prev_tag)

    v = read_module_versions(repo_root)
    summary = classify_changes(repo_root, changed_files, prev_tag, v)
    unavailable = {entry["variant"] for entry in (ota_manifest or {}).get("skipped", [])}
    if ota_manifest and "skipped" in ota_manifest:
        if unavailable and not ota_manifest["packages"] and all(
                e["status"] == "unchanged" for e in ota_manifest["skipped"]):
            summary["firmware_changed"] = False
        elif not summary["firmware_changed"]:
            summary["firmware_changed"] = True
            summary["firmware_zh"] = ["请查看各档固件对比"]
            summary["firmware_en"] = ["check per-variant results"]

    def slim_label(variant: str, prefix: str = "") -> str:
        if variant in unavailable:
            return "" if prefix else "—"
        return f"{prefix}`3.110.078_o65m_{variant}_code_slim.zip`"

    zh_summary = _build_summary_zh(summary, prev_tag, commits)
    en_summary = _build_summary_en(summary, prev_tag, commits)

    return f"""## REDMI Watch 5 eSIM (`o65m`, 固件 `3.110.078`) — 构建版本 {tag}

{zh_summary}

### 中文下载指南（精简为 2 款 HyperOS 4 杂交固件）

- 两款固件均默认内置 **HyperOS 4 全套视听与原生 App 资源 + 低功耗 HRV（`hrv_daemon.wasm` + `HRV监测` 快应用）+ 完整 GNSS/GPS 修复（零值过滤 + 海拔刷新 + EPO 修复）+ Canopus 插件商店 + 精简预装**。
- **绝大多数用户直接选**：`3.110.078_o65m_os4.zip`（100% 原厂调频、无调试后门，eSIM 与续航最稳）。
- **首次安装、跨档、来源版本未列出或不确定当前分区内容**时，请直接刷入目标档全量包。
- **商店精简与资产收口**：`vglite_demo` 已正式下架（由 `o65m_core` 内置矢量动效演示替代）；原 8 个底层开发运行时文件已合并为单个 **`o65m_dev_runtime.zip`**。

#### 增量包适用版本说明 / Incremental OTA Compatibility

> Slim 仅适用于下列代码和资源都匹配的完整同档基线。改过分区、缺少资源或不确定时请使用全量包。 / Use the full ZIP if either baseline is uncertain.

{resource_notes(ota_manifest, tag)}

#### 1. 固件包对照表（全线精简为 2 款，原 `os4_lab` 已全量合入）

| 全量固件包 | 同档增量包（需核对代码和资源基线） | 核心特性与定位 | 适合人群 |
| :--- | :--- | :--- | :--- |
| `3.110.078_o65m_os4.zip` | {slim_label('os4')} | 原厂调频与 16ms 触控 / 无调试后门 / **829 枚零解压热图标 + 255KB 字体缓存 + 深度续航治理（AP 深睡解锁 + `offline_log`/DVFS/RIL 日志静音）** | **公开主力版（90% 用户推荐）**：最稳最省电且极致流畅 |
| `3.110.078_o65m_os4_private.zip` | {slim_label('os4_private')} | 主力版全部特性 + **Tileview 零透明混合 + 激进遥测裁剪** + `boot.sh` 调试钩子 + 骑行心率广播（亮屏调频改由商店 `cpu_freq v2.0.0` 按需开启） | **极客满血版**：兼顾续航、流畅与调试能力 |

#### 2. Canopus 模块商店（推荐：表端一键下载、校验并安装插件）

- 下载安装 `com.canopus.store.release.*.rpk`（应用名 **「模块商店」**），配合全线固件已预内置开机自启的 `canopus_store_bridge.wasm`，即可直接在手表上安装/更新原生插件，无需电脑：
  1. 刷入上方任意一款 `os4` 固件；
  2. 使用 AstroBox / OronBox 安装本页的 `com.canopus.store.release.*.rpk`；
  3. 保持手表联网（`bt-net` 或 eSIM），打开手表 **「模块商店」→「刷新」**，点击模块即可自动校验并安装激活。
- **默认下载源**：Cloudflare Pages 主源（`https://canopus-store-o65m.pages.dev/manifest.json`），失败自动回退至 GitHub Releases 备用源（`canopus_manifest.json`）。

#### 3. 本版全部 Canopus 原生插件版本清单

- `o65m_core-{v.get('o65m_core', '?')}.canopus`：**HyperOS 4 核心引擎（四合一）**（实时液态玻璃 + 60 帧超级岛 2.0 声明式交互浮窗 + 软墓碑/分层后台租约 + 6h 传输残留自动 GC + 内置 HRV 摘要）
- `video_player-{v.get('video_player', '?')}.canopus`：**硬件视频播放器与快应用播放服务**（Hantro x170 硬解 + VG-Lite + File IPC）
- `cpu_freq-{v.get('cpu_freq', '?')}.canopus`：**CPU 频率控制**（`200 / 250 / 500 MHz` 原生 `cpufreq_qos` + `动态 / 常驻`，100% 兼容 eSIM）
- `scrollbar-{v.get('scrollbar', '?')}.canopus`：**原生滚动条增强**
- `rec_export-{v.get('rec_export', '?')}.canopus`：**录音机高速导出服务**（`bt-net` 100–150 KB/s 直推 `rec_export_server/rec_server.py`）
- `sleep_h4-{v.get('sleep_h4', '?')}.canopus`：**HyperOS 4 睡眠（前端测试）**
- `pressure_h4-{v.get('pressure_h4', '?')}.canopus`：**HyperOS 4 压力（前端测试）**
- `breath_h4-{v.get('breath_h4', '?')}.canopus`：**HyperOS 4 呼吸训练（前端测试）**

#### 4. 其他配套文件与 Docker 面板

- `com.canopus.store.release.*.rpk` & `canopus_manifest.json`：Canopus 模块商店快应用与清单索引。
- `com.hrv.o65m.release.*.rpk`：独立 HRV 监测快应用前端（已全线预装于固件中，配合 `hrv_daemon.wasm`）。
- `com.dbg.o65m.release.*.rpk`：独立「调试桥」快应用（配合 `os4_private` 使用）。
- `o65m_dev_runtime.zip`：底层开发运行时合集包（内含 `hrv_daemon.wasm`、`cpc_boot_init.wasm`、`canopus_store_bridge.wasm`、`debug_agent.wasm`、`canopus_supervisor.elf`、`manager_icon.bin`、`canopus_i18n.bin`、`boot.sh.example`）。
- `vital_flow_cycling_hr_120917345996.bin` & `SHA256SUMS.txt`：骑行心率表盘与全量文件校验和。

```bash
docker pull ghcr.io/xxvinciaxx/redmiwatch5-hrv-server:{tag}
docker pull ghcr.io/xxvinciaxx/redmiwatch5-hrv-server:latest
```

<details>
<summary>English Release Notes (Click to expand)</summary>

{en_summary}

### Firmware Variants (2 HyperOS 4 Hybrid Builds — Former Lab Merged)
Both variants include HyperOS 4 hybrid assets (829 zero-decompression hot-UI/widget icons + 255KB FreeType cache + built-in 2.97 MiB OS 4 `breath.res`), built-in low-power HRV, full GNSS/GPS fixes, Canopus plugin runtime, and debloating:
- `3.110.078_o65m_os4.zip`{slim_label('os4', ' + ')} — Primary daily driver (stock CPU frequency & 16ms touch poll, no debug hook, 255KB FT cache, 829 uncompressed hot icons, AP deep-sleep & kmsg/offline_log/DVFS/RIL power optimization)
- `3.110.078_o65m_os4_private.zip`{slim_label('os4_private', ' + ')} — Power-user full-featured build (tileview opa skip, telemetry removal, `boot.sh` debug hook, cycling HR broadcast; stock 16ms touch poll & full low-power suite; optional wake boost via standalone `cpu_freq v2.0.0`)

### Canopus Modules Included
- `o65m_core-{v.get('o65m_core', '?')}.canopus` — Unified HyperOS 4 core engine (Q12 frosted glass, VelaMotion 60 FPS, QuickApp notify bridge, HRV reader; `vglite_demo` retired)
- `video_player-{v.get('video_player', '?')}.canopus` — H.264/AAC hardware video player & QuickApp File IPC service
- `cpu_freq-{v.get('cpu_freq', '?')}.canopus` — Standalone native `cpufreq_qos` controller (`200/250/500 MHz`, 100% eSIM-safe)
- `scrollbar-{v.get('scrollbar', '?')}.canopus` — Native LVGL scrollbar enhancer
- `rec_export-{v.get('rec_export', '?')}.canopus` — High-speed stock voice recording exporter (`bt-net` HTTP PUT)
- `sleep_h4-{v.get('sleep_h4', '?')}.canopus` — HyperOS 4 Sleep frontend (preview)
- `pressure_h4-{v.get('pressure_h4', '?')}.canopus` — HyperOS 4 Pressure/Stress frontend (preview)
- `breath_h4-{v.get('breath_h4', '?')}.canopus` — HyperOS 4 guided Breathing frontend (preview)

### Companion Assets
- QuickApps: `com.canopus.store.release.*.rpk`, `com.hrv.o65m.release.*.rpk`, `com.dbg.o65m.release.*.rpk`
- Developer runtime bundle: `o65m_dev_runtime.zip` (bundles all 4 WASM daemons, `canopus_supervisor.elf`, `manager_icon.bin`, `canopus_i18n.bin`, and `boot.sh.example`)
- Watchface & checksums: `vital_flow_cycling_hr_120917345996.bin`, `canopus_manifest.json`, `SHA256SUMS.txt`

</details>
"""


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate diff-driven GitHub Release notes.")
    parser.add_argument("--tag", required=True, help="Release tag (e.g. v1.4.11)")
    parser.add_argument("--ota-manifest", type=Path)
    parser.add_argument("--prev-tag", default=None, help="Optional previous release tag override")
    parser.add_argument("--output", default=None, help="Output markdown file path (stdout if omitted)")
    args = parser.parse_args()

    manifest = json.loads(args.ota_manifest.read_text(encoding="utf-8")) if args.ota_manifest else None
    notes = render_release_notes(tag=args.tag, repo_root=REPO_ROOT, prev_tag=args.prev_tag, ota_manifest=manifest)
    if args.output:
        Path(args.output).write_text(notes, encoding="utf-8")
    else:
        print(notes)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
