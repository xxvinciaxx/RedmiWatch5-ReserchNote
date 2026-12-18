# HyperOS 4 Reusable LVGL v9 Assets for `o65m` (REDMI Watch 5 eSIM)

本资产包提取自两款公开 HyperOS 4 纯 Vela 固件，已剔除 `.riv`（`o65m` 无 Rive 运行时）及百帧超大序列帧（如 `stress/measure`、`stress/nodata`），保留全部可直接被 `o65m` LVGL v9.1 原生解码（主力 `cf=10` / `cf=16`）的核心图标、状态图、背景与方屏预览卡片。

## 目录说明

- `p62lte_circle_480/` — 来源：`miwear.watch.p62lte v4.113.071`（小米手表 S5 eSIM 46mm）
  - `sleep/`：HyperOS 4 睡眠图标与背景
  - `stress/`：压力图标、Widget 卡片与精简待机分层素材（已剔除 200 帧大序列帧与 `.riv`）
  - `heartrate/`：心率图标与 Widget
  - `health_summary/`：今日健康摘要图标与彩色底图
  - `health_common_icons/`：通用健康状态小图标
  - `control_center/`：控制中心图标、栏位与详情素材（已剔除 `.riv`）
- `p67cn_rect_336/` — 来源：`miwear.watch.p67cn v4.103.053`（小米手环 10 Pro，方屏无 Rive 降级版）
  - `sleep/`、`heartrate/`、`stress/`、`common/`：官方方屏无 Rive 布局素材与卡片预览图（适配 `o65m` 432×514 时按需居中或微调边距）
- `MANIFEST.json`：全量文件索引（含每个文件的来源、大小、`lvgl_v9` 校验标记、`cf` 编码格式及 `width × height` 分辨率），可供编译脚本直接筛选打包。
