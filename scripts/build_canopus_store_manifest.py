#!/usr/bin/env python3
"""
Build Canopus Store static manifest & Cloudflare Pages bundle.

Reads module metadata from `canopus/modules/*/Canopus.toml`, matches built
`.canopus` binaries from `--modules-dir`, computes exact sizes and SHA-256
checksums, and writes:
  1. GitHub Releases fallback manifest (`--github-manifest`, e.g. release_assets/canopus_manifest.json)
  2. Cloudflare Pages static directory (`--pages-dir`, e.g. pages_dist/) with:
     - manifest.json
     - modules/<filename>.canopus
     - _headers (immutable 1-year CDN cache on /modules/*, 5-min cache on /manifest.json)
"""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import shutil
import sys
from pathlib import Path

try:
    import tomllib  # Python 3.11+
except ModuleNotFoundError:  # pragma: no cover
    tomllib = None


MODULE_DISPLAY_META: dict[str, dict[str, object]] = {
    "o65m_core": {
        "title": "HyperOS 4 核心引擎（四合一）",
        "description": "统一替代旧版独立液态玻璃与动效引擎：集成 Q12 实时液态玻璃、VelaMotion 60 FPS 灵动胶囊动效、快应用定时/倒计时通知桥与内置 HRV 状态面板；安装时自动清理旧版冲突模块，单定时器驱动更省电。",
        "requires_uiboost": False,
        "order": 5,
    },
    "scrollbar": {
        "title": "原生滚动条增强",
        "description": "解锁系统隐藏原生滚动条，支持自动淡出 / 常驻与 TileView 开关。",
        "requires_uiboost": False,
        "order": 10,
    },
    "cpu_freq": {
        "title": "CPU 频率控制",
        "description": "手表端直调 cpufreq_qos，切换 200/250/333/500 MHz 与动态/常驻策略。",
        "requires_uiboost": False,
        "order": 20,
    },
    "astrolink": {
        "title": "Astrolink 蓝牙直连通信（测试）",
        "description": "为快应用提供 BLE 设备发现与双向 L2CAP LE CoC 直连通道（o65m 静态适配版，激活后常驻内存）。",
        "requires_uiboost": False,
        "order": 40,
    },
    "video_player": {
        "title": "硬件视频播放器",
        "description": "调用 Hantro 硬解播放 H.264/AAC 视频，支持 Wi-Fi / 蓝牙网络拉流。",
        "requires_uiboost": False,
        "order": 30,
    },
    "rec_export": {
        "title": "录音机导出服务",
        "description": "支持手表端一键经 bt-net 高速导出原厂录音（100-150 KB/s，手机 Termux/电脑零依赖直收，无需 Docker），并兼容 BLE L2 0x43 插件拉取。",
        "requires_uiboost": False,
        "order": 60,
    },
    "frosted_glass": {
        "title": "液态玻璃引擎",
        "description": "移植红米手表 7（q65）HyperOS 4 Q12 实时高斯模糊，支持拦截系统静态模糊浮层、实时液态玻璃卡片预览，并向原生应用 / Canopus 模块 / 快应用开放模糊能力。",
        "requires_uiboost": False,
        "order": 70,
    },
    "motion_vg": {
        "title": "VelaMotion 动效引擎",
        "description": "基于 Vivante VG-Lite 硬件矢量 GPU + 可打断阻尼弹簧物理的 60 FPS 现代动效引擎，支持 .vmot 贝塞尔形变、联动液态玻璃灵动胶囊与快应用灵动药丸通知。",
        "requires_uiboost": False,
        "order": 80,
    },
    "sleep_h4": {
        "title": "HyperOS 4 睡眠（前端测试）",
        "description": "【前端测试】HyperOS 4 风格睡眠与 HRV 一体化原生应用：直读原厂睡眠分期与睡眠效率、自动切片聚合昨夜睡眠 HRV，内置 60s 手动测 HRV 与本地 Docker 局域网导出（零待机耗电）。",
        "requires_uiboost": False,
        "order": 90,
    },
    "pressure_h4": {
        "title": "HyperOS 4 压力（前端测试）",
        "description": "【前端测试】HyperOS 4 风格压力/情绪监测原生应用：直读原厂压力明细与日分布数据，提供四档状态视觉（放松/轻度/中度/偏高）与零传感器算法侵入安全展示。",
        "requires_uiboost": False,
        "order": 95,
    },
    "breath_h4": {
        "title": "HyperOS 4 呼吸训练（前端测试）",
        "description": "【前端测试】HyperOS 4 风格呼吸训练原生应用：支持舒缓 4-4、深呼吸 4-7-8、平衡 5-5 三种节奏与 1/2/3/5 分钟时长，提供平滑视觉引导与可选震动节奏提示。",
        "requires_uiboost": False,
        "order": 96,
    },
    "audio_probe": {
        "title": "纯音频扬声器探针（测试用）",
        "description": "【测试用】直调 mediad 纯音频管线（Music / InMedia1），内置 440Hz 2秒测试 WAV 生成器，用于实机验证扬声器发声、硬浮点音量调节、暂停恢复与退出淡出。",
        "requires_uiboost": False,
        "order": 97,
    },
    "vib_player": {
        "title": "VibMusic 本地播放器（测试用）",
        "description": "【测试用】移植自 vibplayer 的 o65m 扬声器版：支持本地曲库、歌单、封面、LRC 歌词与手机插件导歌，通过 mediad 扬声器播放（兼容 VHAP 自动转 WAV 与原生 MP3/M4A/OGG/WAV）。",
        "requires_uiboost": False,
        "order": 98,
    },
}

# Retired modules kept in-repo for archival reference only (never published to store).
DEPRECATED_MODULE_IDS: set[str] = {"hrv_engine", "frosted_glass", "motion_vg", "notify_bridge", "vglite_demo"}


def parse_toml_fallback(path: Path) -> dict:
    """Minimal fallback parser if running on Python < 3.11 without tomllib."""
    section = ""
    out: dict[str, dict[str, object]] = {}
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("[") and line.endswith("]"):
            section = line[1:-1].strip()
            out.setdefault(section, {})
            continue
        if "=" in line and section:
            k, v = line.split("=", 1)
            k = k.strip()
            v = v.strip()
            if (v.startswith('"') and v.endswith('"')) or (v.startswith("'") and v.endswith("'")):
                out[section][k] = v[1:-1]
            elif v.isdigit():
                out[section][k] = int(v)
    return out


def load_canopus_toml(path: Path) -> dict:
    if tomllib is not None:
        with path.open("rb") as f:
            return tomllib.load(f)
    return parse_toml_fallback(path)


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def find_module_binary(modules_dir: Path, mod_id: str, version: str) -> Path | None:
    exact = modules_dir / f"{mod_id}-{version}.canopus"
    # Never attach the current manifest's version_code to a stale build.
    return exact if exact.is_file() else None


def build_manifest(
    repo_root: Path,
    modules_dir: Path,
    release_tag: str,
    github_repo: str,
    pages_base_url: str,
) -> tuple[dict, list[tuple[dict, Path]]]:
    toml_files = sorted((repo_root / "canopus" / "modules").glob("*/Canopus.toml"))
    entries: list[tuple[int, dict, Path]] = []

    gh_base = (
        f"https://github.com/{github_repo}/releases/download/{release_tag}"
        if release_tag
        else f"https://github.com/{github_repo}/releases/latest/download"
    )
    pages_base = pages_base_url.rstrip("/") if pages_base_url else ""

    for toml_path in toml_files:
        data = load_canopus_toml(toml_path)
        mod = data.get("module", {})
        mod_id = str(mod.get("id", "")).strip()
        version = str(mod.get("version", "")).strip()
        version_code = int(mod.get("version_code", 0) or 0)
        raw_desc = str(mod.get("description", "")).strip()
        if not mod_id or not version:
            continue
        if mod_id in DEPRECATED_MODULE_IDS:
            continue

        binary = find_module_binary(modules_dir, mod_id, version)
        if binary is None:
            print(f"warning: skipping {mod_id} (missing {mod_id}-{version}.canopus in {modules_dir})", file=sys.stderr)
            continue

        filename = binary.name
        meta = MODULE_DISPLAY_META.get(mod_id, {})
        size = binary.stat().st_size
        digest = sha256_file(binary)
        pages_path = f"modules/{filename}"

        item = {
            "id": mod_id,
            "title": str(meta.get("title", mod_id)),
            "version": version,
            "version_code": version_code,
            "description": str(meta.get("description", raw_desc)),
            "filename": filename,
            "size": size,
            "sha256": digest,
            "pages_path": pages_path,
            "pages_url": f"{pages_base}/{pages_path}" if pages_base else "",
            "github_url": f"{gh_base}/{filename}",
            "requires_uiboost": bool(meta.get("requires_uiboost", False)),
        }
        order = int(meta.get("order", 100))
        entries.append((order, item, binary))

    entries.sort(key=lambda x: (x[0], x[1]["id"]))
    now_iso = dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    manifest = {
        "schema": 1,
        "target": "redmi-watch-5-esim-3.110.078",
        "release_tag": release_tag,
        "updated_at": now_iso,
        "modules": [item for _, item, _ in entries],
    }
    return manifest, [(item, binary) for _, item, binary in entries]


def write_pages_bundle(
    pages_dir: Path,
    manifest: dict,
    items: list[tuple[dict, Path]],
    external_res_dir: Path | None = None,
) -> list[str]:
    modules_out = pages_dir / "modules"
    modules_out.mkdir(parents=True, exist_ok=True)

    for item, src_path in items:
        dst_path = modules_out / item["filename"]
        shutil.copy2(src_path, dst_path)

    copied_ext: list[str] = []
    if external_res_dir is not None and external_res_dir.is_dir():
        ext_out = pages_dir / "external_res"
        ext_out.mkdir(parents=True, exist_ok=True)
        for src_file in sorted(external_res_dir.iterdir()):
            if src_file.is_file() and (src_file.suffix == ".res" or src_file.name == "manifest.json"):
                shutil.copy2(src_file, ext_out / src_file.name)
                copied_ext.append(src_file.name)

    manifest_path = pages_dir / "manifest.json"
    manifest_path.write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
    )

    headers_content = (
        "/manifest.json\n"
        "  Cache-Control: public, max-age=300\n"
        "  Access-Control-Allow-Origin: *\n"
        "  X-Content-Type-Options: nosniff\n"
        "\n"
        "/modules/*\n"
        "  Cache-Control: public, max-age=31536000, immutable\n"
        "  Access-Control-Allow-Origin: *\n"
        "  X-Content-Type-Options: nosniff\n"
        "\n"
        "/external_res/manifest.json\n"
        "  Cache-Control: public, max-age=300\n"
        "  Access-Control-Allow-Origin: *\n"
        "  X-Content-Type-Options: nosniff\n"
        "\n"
        "/external_res/*\n"
        "  Cache-Control: public, max-age=86400\n"
        "  Access-Control-Allow-Origin: *\n"
        "  X-Content-Type-Options: nosniff\n"
        "\n"
        "/ota/manifest.json\n"
        "  Cache-Control: public, max-age=300\n"
        "  Access-Control-Allow-Origin: *\n"
        "  X-Content-Type-Options: nosniff\n"
        "\n"
        "/ota/*\n"
        "  Cache-Control: public, max-age=86400\n"
        "  Access-Control-Allow-Origin: *\n"
        "  X-Content-Type-Options: nosniff\n"
    )
    (pages_dir / "_headers").write_text(headers_content, encoding="utf-8")
    return copied_ext


def main() -> int:
    parser = argparse.ArgumentParser(description="Build Canopus Store manifest and Cloudflare Pages output")
    parser.add_argument("--repo-root", default=".", help="Repository root containing canopus/modules/")
    parser.add_argument("--modules-dir", required=True, help="Directory containing built *.canopus files")
    parser.add_argument("--release-tag", default="", help="GitHub release tag (e.g. v1.0.17)")
    parser.add_argument("--github-repo", default="xxvinciaxx/o65m-hyperos4-hybrid", help="GitHub owner/repo")
    parser.add_argument("--pages-base-url", default="https://canopus-store-o65m.pages.dev", help="Cloudflare Pages base URL")
    parser.add_argument("--github-manifest", default="", help="Output path for GitHub Releases canopus_manifest.json")
    parser.add_argument("--pages-dir", default="", help="Output directory for Cloudflare Pages static bundle")
    parser.add_argument(
        "--external-res-dir",
        default="",
        help="Optional directory containing externalized *.res + manifest.json to bundle under <pages-dir>/external_res/",
    )
    args = parser.parse_args()

    repo_root = Path(args.repo_root).resolve()
    modules_dir = Path(args.modules_dir).resolve()
    if not modules_dir.is_dir():
        print(f"error: modules dir not found: {modules_dir}", file=sys.stderr)
        return 1

    manifest, items = build_manifest(
        repo_root=repo_root,
        modules_dir=modules_dir,
        release_tag=args.release_tag,
        github_repo=args.github_repo,
        pages_base_url=args.pages_base_url,
    )
    if not items:
        print(f"error: no matching .canopus modules found in {modules_dir}", file=sys.stderr)
        return 1

    if args.github_manifest:
        gh_out = Path(args.github_manifest)
        gh_out.parent.mkdir(parents=True, exist_ok=True)
        gh_out.write_text(
            json.dumps(manifest, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8",
        )
        print(f"wrote GitHub manifest: {gh_out} ({len(items)} modules)")

    if args.pages_dir:
        pages_dir = Path(args.pages_dir)
        ext_dir = Path(args.external_res_dir).resolve() if args.external_res_dir else None
        copied_ext = write_pages_bundle(pages_dir, manifest, items, external_res_dir=ext_dir)
        extra = f", {len(copied_ext)} external_res files ({', '.join(copied_ext)})" if copied_ext else ""
        print(f"wrote Cloudflare Pages bundle: {pages_dir} ({len(items)} modules{extra})")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
