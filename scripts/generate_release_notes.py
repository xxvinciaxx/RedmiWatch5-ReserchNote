#!/usr/bin/env python3
"""Generate accurate, diff-driven GitHub Release notes for RedmiWatch5-ReserchNote.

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
    ("scripts/build_incremental_ota.py", "增量 OTA 打包工具", "Incremental OTA builder"),
    ("assets/", "固件内置视听/图标资源 (assets/)", "Firmware-baked visual/audio assets (assets/)"),
    ("canopus/canopus_supervisor.elf", "Canopus Supervisor 核心", "Canopus Supervisor core"),
    ("canopus/manager_icon.bin", "Canopus Manager 图标", "Canopus Manager icon"),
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
        "「HRV 监测」快应用 (`com.hrv.o65m`，同时预装于 `_hrv_` 固件)",
        "HRV Monitor QuickApp (`com.hrv.o65m`, also pre-baked in `_hrv_` builds)",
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
    ("video-player-o65m", "video_player"),
    ("cpu-freq-o65m", "cpu_freq"),
    ("scrollbar-o65m", "scrollbar"),
    ("vglite-demo-o65m", "vglite_demo"),
    ("ext-res-o65m", "ext_res"),
    ("rec-export-o65m", "rec_export"),
    ("frosted-glass-o65m", "frosted_glass"),
    ("motion-vg-o65m", "motion_vg"),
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
            "建议已有魔改固件用户下载对应变体的 `*_slim.zip` 进行增量升级。"
        )
    else:
        lines.append(
            "> **本次更新说明（无固件改动）**：本次发布不包含任何固件镜像改动，"
            "**所有固件包与上一版完全一致，已刷写旧版魔改固件的用户无需重新刷机**。"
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
            "Existing modded firmware users can upgrade quickly using the matching `*_slim.zip` incremental package."
        )
    else:
        lines.append(
            "> **No Firmware Changes in This Release**: This release contains no firmware image changes — "
            "**all firmware archives are identical to the previous release, and existing modded firmware users do not need to re-flash**."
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


def render_release_notes(
    tag: str,
    repo_root: Path = REPO_ROOT,
    prev_tag: str | None = None,
    changed_files: list[str] | None = None,
    commits: list[tuple[str, str]] | None = None,
) -> str:
    if prev_tag is None:
        prev_tag = find_previous_release_tag(repo_root, tag)
    if changed_files is None:
        changed_files = get_changed_files(repo_root, prev_tag)
    if commits is None:
        commits = get_commit_lines(repo_root, prev_tag)

    v = read_module_versions(repo_root)
    summary = classify_changes(repo_root, changed_files, prev_tag, v)
    zh_summary = _build_summary_zh(summary, prev_tag, commits)
    en_summary = _build_summary_en(summary, prev_tag, commits)

    return f"""## REDMI Watch 5 eSIM (`o65m`, 固件 `3.110.078`) — 构建版本 {tag}

{zh_summary}

### 中文下载指南（不知道下哪个？看这里）

- **绝大多数用户推荐（最稳 / 省心日常版，不含 HRV）**：下载 `3.110.078_o65m_debloat_canopus_gnss_clean_mod.zip`（精简 + Canopus 插件框架 + 完整 GPS/GNSS 修复，100% 保留原厂 CPU 调频、无调试后门、**未预装 HRV 后台与快应用**，eSIM 与续航最稳）。
- **想要 HyperOS 4 视听体验的稳妥日常版（不含 HRV）**：下载 `3.110.078_o65m_debloat_canopus_gnss_clean_mod-hybrid-os4.zip`（在首选日常版基础上集成 HyperOS 4 音效、MiSans v4.009 字体、57 帧充电动画、53 个 OS4 桌面/入口图标（含红米手表 7 q65 原生「活力指标」与「元气值」桌面及应用图标）与 66 个热图标零解压提速；**不含 HRV、无调试后门、100% 原厂调频**）。
- **折腾 / 追求流畅但不需要 HRV（极客纯净版）**：下载 `3.110.078_o65m_debloat_canopus_gnss_mod.zip`（精简 + Canopus + 完整 GPS/GNSS 修复 + `ui_boost` 500MHz 动态升频 + `boot.sh` 调试钩子，不含 HRV）。
- **需要 HRV 监测（一步到位预装版）**：下载 `3.110.078_o65m_hrv_debloat_canopus_gnss_mod.zip`（在极客纯净版基础上**预装独立沙箱 `hrv_daemon.wasm` 后台引擎与 `HRV监测` 快应用**；不再提供 Canopus 后装版 `hrv_engine`）。
- **HRV 选包与架构说明**：HRV 后台已统一收口至固件预装的独立 `iwasm` 沙箱守护进程 `hrv_daemon.wasm`（原 Canopus `hrv_engine` 模块已正式下线归档，详见 `canopus/modules/hrv-engine-o65m/README.md`）。**需要 HRV 请直接刷文件名含 `_hrv_` 的版本；不需要 HRV 请直接刷不含 `_hrv_` 的版本**（含 `_hrv_` 版本也可通过放置 `/data/no_hrv` 随时关闭）。
- **GNSS / 快应用 GPS 修复说明**：所有含 `_gnss_` 的变体均内置 `vela_ap.bin` **快应用 `system.geolocation` 零值过滤修复** + **海拔实时刷新修复**，以及 `vela_sensor.bin` **EPO 辅助定位与 FD 泄漏修复**。

#### 1. 固件包对照表（按需任选一个 `.zip` 刷入即可）

| 文件名 | 预装 HRV (`hrv_daemon`) | 精简预装 | Canopus 插件 | GNSS / GPS 修复 | UI 升频 / 调试钩子 | 适合人群 |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| `3.110.078_o65m_debloat_canopus_gnss_clean_mod.zip` | **否**（未装） | 是 | 是 | 是 | 原厂调频 / 无调试 | **首选日常版**：最稳、支持插件与快应用 GPS 修复（不需要 HRV 时首选） |
| `3.110.078_o65m_debloat_canopus_gnss_clean_mod-hybrid-os4.zip` | **否**（未装） | 是 | 是 | 是 | 原厂调频 / 无调试 + HyperOS 4 杂交 | **日常版 + HyperOS 4 杂交**：最稳无 HRV 基底 + OS4 音效/字体/充电动画/图标与热图标零解压 |
| `3.110.078_o65m_debloat_canopus_clean_mod.zip` | **否**（未装） | 是 | 是 | 否 | 原厂调频 / 无调试 | 同上，不需要 GNSS 补丁的稳定版（不含 HRV 后台） |
| `3.110.078_o65m_debloat_canopus_gnss_mod.zip` | **否**（未装） | 是 | 是 | 是 | 500MHz 动态升频 + 调试钩子 | **极客纯净版**：精简 + Canopus + GPS 修复 + 升频/调试，不含 HRV |
| `3.110.078_o65m_hrv_debloat_canopus_gnss_mod.zip` | **是**（已预装） | 是 | 是 | 是 | 500MHz 动态升频 + 调试钩子 | **全功能极客版**：需调频、调试、GPS 修复与内置 HRV 后台 |
| `3.110.078_o65m_hrv_canopus_gnss_mod.zip` | **是**（已预装） | 否 | 是 | 是 | 500MHz 动态升频 + 调试钩子 | **全功能保留原厂版**：需调频、调试、Canopus、GPS 修复与内置 HRV，但保留全部原厂预装 |
| `3.110.078_o65m_hrv_debloat_canopus_mod.zip` | **是**（已预装） | 是 | 是 | 否 | 500MHz 动态升频 + 调试钩子 | 极客版（不含 GNSS 补丁，已预装 HRV 后台） |
| `3.110.078_o65m_hrv_debloat_debug_mod.zip` | **是**（已预装） | 是 | 否 | 否 | 500MHz 动态升频 + 调试钩子 | 仅需精简 + 升频 + `boot.sh` 调试 + 内置 HRV，不用 Canopus |
| `3.110.078_o65m_debloat_mod.zip` | **否**（未装） | 是 | 否 | 否 | 500MHz 动态升频 / 无调试 | 仅需精简系统 + 滑动升频（不含 HRV 后台） |
| `3.110.078_o65m_base_mod.zip` | **否**（未装） | 否 | 否 | 否 | 仅基础 AP 补丁 / 无调试 | 保留全部原厂预装与原厂调频（不含 HRV 后台） |
| `3.110.078_o65m_hrv_debloat_canopus_gnss_mod-private.zip` | **是**（已预装） | 是 | 是 | 是 | 500MHz 动态升频 + 调试钩子 + 个人定制 | **作者按个人需求定制的开发版**（含骑行心率广播、设置顶栏与指南针快捷入口改动，不一定适合所有人） |
| `3.110.078_o65m_hrv_debloat_canopus_gnss_mod-hybrid-private.zip` | **是**（已预装） | 是 | 是 | 是 | 500MHz 升频 + 调试 + 个人定制 + HyperOS 4 杂交 | **Private 全功能 + HyperOS 4 杂交全优化版** |
| `3.110.078_o65m_hrv_debloat_canopus_gnss_mod-hybrid-dangerous.zip` | **是**（已预装） | **激进精简** | 是 | 是 | **极高风险试验项** | **⚠️ 极高风险 / 激进精简（仅作者自测，普通用户切勿刷入！）** |

- **高速增量刷机包（推荐已在 `3.110.078` 底包上的用户）**：
  - **`*_slim.zip`（分区级精简增量包，约 12–21 MB）**：支持在任意 `3.110.078` 魔改变体之间互相升级/切换。
  - **`*_ddelta.zip`（`DDELTA50` 字节级差分包，约 0.8–5 MB）**：**仅限从原厂未修改 `3.110.078` 首次升至对应魔改版**。

#### 2. Canopus 模块商店（推荐：表端一键下载、校验并安装插件）

- 下载安装 `com.canopus.store.release.*.rpk`（应用名 **「模块商店」**），配合全部 `canopus` 固件已预内置开机自启的 `canopus_store_bridge.wasm`，即可直接在手表上安装/更新原生插件，无需电脑：
  1. 刷入任意带 `canopus` 的固件（如首选日常版或极客纯净版）；
  2. 使用 AstroBox / OronBox 安装本页的 `com.canopus.store.release.*.rpk`；
  3. 保持手表联网（`bt-net` 或 eSIM），打开手表 **「模块商店」→「刷新」**，点击模块即可自动校验并安装激活。
- **默认下载源**：Cloudflare Pages 主源（`https://canopus-store-o65m.pages.dev/manifest.json`），失败自动回退至 GitHub Releases 备用源（`canopus_manifest.json`）。

#### 3. 本版全部 Canopus 原生插件版本清单

- `video_player-{v.get('video_player', '?')}.canopus`：**硬件视频播放器与快应用播放服务**（Hantro x170 硬解 + VG-Lite + File IPC）
- `cpu_freq-{v.get('cpu_freq', '?')}.canopus`：**CPU 频率控制**（`200 / 250 / 333.3 / 500 MHz` + `动态 / 常驻`）
- `scrollbar-{v.get('scrollbar', '?')}.canopus`：**原生滚动条增强**
- `vglite_demo-{v.get('vglite_demo', '?')}.canopus`：**Vivante VG-Lite 2.5D 硬件矢量 GPU 测试**
- `ext_res-{v.get('ext_res', '?')}.canopus`：**外部资源加载器**（配合 `hybrid-dangerous` 外置 `breath.res`）
- `rec_export-{v.get('rec_export', '?')}.canopus`：**录音机高速导出服务**（`bt-net` 100–150 KB/s 直推 `rec_export_server/rec_server.py`）
- `frosted_glass-{v.get('frosted_glass', '?')}.canopus`：**HyperOS 4 实时液态玻璃引擎**（q65 Q12 线性空间模糊 + 共享 ABI / PNG 桥接）
- `motion_vg-{v.get('motion_vg', '?')}.canopus`：**VelaMotion 硬件矢量与弹簧物理动效引擎**（VG-Lite `.vmot` 形变 + 阻尼弹簧 + 灵动胶囊）
- `sleep_h4-{v.get('sleep_h4', '?')}.canopus`：**HyperOS 4 睡眠（前端测试）**
- `pressure_h4-{v.get('pressure_h4', '?')}.canopus`：**HyperOS 4 压力（前端测试）**
- `breath_h4-{v.get('breath_h4', '?')}.canopus`：**HyperOS 4 呼吸（前端测试）**

#### 4. 其他配套文件与 Docker 面板

- `com.hrv.o65m.release.*.rpk`：独立 HRV 监测快应用前端（已随 `_hrv_` 固件预装，配合 `hrv_daemon.wasm`）。
- `com.dbg.o65m.release.*.rpk` & `debug_agent.wasm`：独立「调试桥」快应用与反向终端 Agent。
- `com.canopus.store.release.*.rpk`、`canopus_store_bridge.wasm` & `canopus_manifest.json`：Canopus 模块商店快应用与零唤醒桥接器。
- `hrv_daemon.wasm`、`boot.sh.example`、`vital_flow_cycling_hr_120917345996.bin`、`ui_boost.wasm`、`cpc_boot_init.wasm`、`canopus_supervisor.elf`、`manager_icon.bin`、`SHA256SUMS.txt`。

```bash
docker pull ghcr.io/xxvinciaxx/redmiwatch5-hrv-server:{tag}
docker pull ghcr.io/xxvinciaxx/redmiwatch5-hrv-server:latest
```

<details>
<summary>English Release Notes (Click to expand)</summary>

{en_summary}

### Canopus Modules Included
- `video_player-{v.get('video_player', '?')}.canopus` — H.264/AAC hardware video player & QuickApp File IPC service
- `cpu_freq-{v.get('cpu_freq', '?')}.canopus` — CPU frequency & DVFS policy controller (`200/250/333.3/500 MHz`)
- `scrollbar-{v.get('scrollbar', '?')}.canopus` — Native LVGL scrollbar enhancer
- `vglite_demo-{v.get('vglite_demo', '?')}.canopus` — Vivante VG-Lite 2.5D hardware vector GPU verification & demo
- `ext_res-{v.get('ext_res', '?')}.canopus` — External EGMI resource loader (`breath.res`)
- `rec_export-{v.get('rec_export', '?')}.canopus` — High-speed stock voice recording exporter (`bt-net` HTTP PUT)
- `frosted_glass-{v.get('frosted_glass', '?')}.canopus` — HyperOS 4 real-time Q12 frosted glass engine
- `motion_vg-{v.get('motion_vg', '?')}.canopus` — VelaMotion hardware vector `.vmot` & spring physics engine
- `sleep_h4-{v.get('sleep_h4', '?')}.canopus` — HyperOS 4 Sleep frontend (preview)
- `pressure_h4-{v.get('pressure_h4', '?')}.canopus` — HyperOS 4 Pressure frontend (preview)
- `breath_h4-{v.get('breath_h4', '?')}.canopus` — HyperOS 4 Breath frontend (preview)

### Companion Assets
- Firmware variants (`3.110.078_o65m_*_mod.zip`), incremental `*_slim.zip` / `*_ddelta.zip` packages, and `SHA256SUMS.txt`
- QuickApps: `com.canopus.store.release.*.rpk`, `com.hrv.o65m.release.*.rpk`, `com.dbg.o65m.release.*.rpk`
- Daemons & watchface: `hrv_daemon.wasm`, `ui_boost.wasm`, `cpc_boot_init.wasm`, `canopus_store_bridge.wasm`, `debug_agent.wasm`, `boot.sh.example`, `vital_flow_cycling_hr_120917345996.bin`

</details>
"""


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate diff-driven GitHub Release notes.")
    parser.add_argument("--tag", required=True, help="Release tag (e.g. v1.4.11)")
    parser.add_argument("--prev-tag", default=None, help="Optional previous release tag override")
    parser.add_argument("--output", default=None, help="Output markdown file path (stdout if omitted)")
    args = parser.parse_args()

    notes = render_release_notes(tag=args.tag, repo_root=REPO_ROOT, prev_tag=args.prev_tag)
    if args.output:
        Path(args.output).write_text(notes, encoding="utf-8")
    else:
        print(notes)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
