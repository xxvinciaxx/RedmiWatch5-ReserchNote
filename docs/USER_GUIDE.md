# REDMI Watch 5 eSIM (`o65m`) 普通用户指南

> 本指南面向日常使用和刷机玩家，只讲**怎么选包、怎么装、怎么用、出问题怎么救**，不涉及底层汇编与逆向细节。如果你准备二次开发或研究固件原理，请移步 [开发者文档](DEVELOPER_GUIDE.md)。

> **适用设备与风险提示**：本仓库所有固件与模块**仅适用于 REDMI Watch 5 eSIM（`miwear.watch.o65m`，固件 `3.110.078`）**，切勿刷入蓝牙版或其他型号。刷机前请核对 `SHA256SUMS.txt`，并确认了解回退方式。

## 一、30 秒选对固件包

前往 [GitHub Releases 最新版本](https://github.com/xxvinciaxx/RedmiWatch5-ReserchNote/releases/latest) 下载对应 `.zip` 固件包，或直接从国内镜像索引 [`/ota/manifest.json`](https://canopus-store-o65m.pages.dev/ota/manifest.json) 获取常规版的 **`*_slim.zip`（约 12–19 MB）** 与 **`*_ddelta.zip`（约 1–8 MB）** 增量更新包，按你的需求任选其一：

- **大多数用户首选（稳妥日常版，不含 HRV）**：`3.110.078_o65m_debloat_canopus_gnss_clean_mod.zip`
  - 包含系统精简、Canopus 原生模块框架、模块商店桥接与完整 GNSS / 快应用 GPS 修复。
  - **100% 保留原厂 CPU 调频策略**，无调试钩子、不含 HRV 后台，eSIM 稳定性与续航最稳。
- **稳妥日常 + HyperOS 4 杂交版（不含 HRV）**：`3.110.078_o65m_debloat_canopus_gnss_clean_mod-hybrid-os4.zip`
  - 以稳妥日常版为基底（精简 + Canopus + GNSS 修复、**不含 HRV、无调试、100% 原厂调频**），叠加 HyperOS 4 音效、MiSans v4.009 字体、57 帧充电动画、53 个 OS4 桌面/入口图标（含红米手表 7 q65 原生「活力指标」与「元气值」桌面及应用图标）、506 个红米手表 7（q65）原生应用内图标与 66 个热图标零解压提速。
- **想要更跟手流畅、不需要 HRV（极客纯净版）**：`3.110.078_o65m_debloat_canopus_gnss_mod.zip`
  - 在日常版基础上加入 `ui_boost` 500 MHz 动态升频（息屏零唤醒）与按需唤醒的 `boot.sh` 调试桥（开机默认休眠零蓝牙唤醒，在「调试桥」快应用中一键唤醒/休眠）。
- **需要 HRV 监测（全功能预装版）**：`3.110.078_o65m_hrv_debloat_canopus_gnss_mod.zip`
  - 在极客版基础上预装独立沙箱 **`hrv_daemon.wasm`**（息屏自适应低频休眠，睡眠/摘表/充电时 15s 级唤醒）与 **「HRV监测」** 快应用（随时可放置 `/data/no_hrv` 关停）。

> **严禁普通用户刷入 `*-dangerous.zip`**：Releases 中的 `3.110.078_o65m_hrv_debloat_canopus_gnss_mod-hybrid-dangerous.zip` 为**极高风险激进实验版**（含未长期验证的遥测裁剪、底层轮询改动及外置 `breath.res` 改造），仅限作者本人测试，日常主力手表切勿刷入。

### 全量包、Slim 增量包、DDelta 差分包怎么选？

| 包类型 | 文件名后缀与体积 | 适用场景 | 能否跨版本升降级 / 互切变体？ |
| :--- | :--- | :--- | :--- |
| **DDelta 极速差分包**（本站直连） | `*_ddelta.zip`（约 0.8–8 MB） | **纯净原厂 `3.110.078` 首次刷入魔改版**（最省流量） | **不能**。只认原厂底层；若已在魔改版上刷它，会因校验不符自动安全退出（不变砖，但装不进去） |
| **Slim 通用增量包**（本站直连） | `*_slim.zip`（约 12–19 MB） | **已在 `3.110.078` 魔改版上的日常升级、降级、切换变体首选** | **可以**。任意 tag 升级/降级、或从 `_hrv_` 切回无 HRV 版均可直接刷且不丢数据（**唯一例外**：从 `hybrid` 杂交版退回常规版需刷一次全量包） |
| **全量固件包**（GitHub Releases） | `*.zip`（约 170+ MB） | 首次刷机保底、跨底层大版本、或从 `hybrid` 退回常规版 | **可以**（完整覆盖全部分区） |

> **一句话速记**：原厂 `3.110.078` 第一次刷选 **`ddelta`**，以后每次升级、降级或换版本（非 `hybrid`）一律用 **`slim`**，遇到异常或从 `hybrid` 退回常规版就用**全量包**。直接前往 [在线下载页 (`/releases/`)](https://canopus-store-o65m.pages.dev/releases/) 即可按类型一键下载。

### 全部 13 个固件变体速查

| 固件包名 | 预装 HRV | 精简预装 | Canopus 生态 | GNSS / GPS 修复 | 调频与定位 | 适合谁 |
| :--- | :---: | :---: | :---: | :---: | :--- | :--- |
| `3.110.078_o65m_debloat_canopus_gnss_clean_mod.zip` | 否 | 是 | 是 | 是 | 原厂调频 / 无调试 | **首选日常版**：最稳、支持插件与 GPS 修复 |
| `3.110.078_o65m_debloat_canopus_gnss_clean_mod-hybrid-os4.zip` | 否 | 是 | 是 | 是 | 原厂调频 / 无调试 + HyperOS 4 | **日常杂交版**：无 HRV 稳妥基底 + OS4 视听/字体/图标 |
| `3.110.078_o65m_debloat_canopus_clean_mod.zip` | 否 | 是 | 是 | 否 | 原厂调频 / 无调试 | 日常稳定版（不需要 GNSS 修复） |
| `3.110.078_o65m_debloat_canopus_gnss_mod.zip` | 否 | 是 | 是 | 是 | 500MHz 动态升频 + 调试 | **极客纯净版**：要流畅与插件，不要 HRV |
| `3.110.078_o65m_hrv_debloat_canopus_gnss_mod.zip` | 是 | 是 | 是 | 是 | 500MHz 动态升频 + 调试 | **全功能极客版**：全套能力 + 内置 HRV |
| `3.110.078_o65m_hrv_canopus_gnss_mod.zip` | 是 | 否 | 是 | 是 | 500MHz 动态升频 + 调试 | 全功能但保留全部原厂预装快应用 |
| `3.110.078_o65m_hrv_debloat_canopus_mod.zip` | 是 | 是 | 是 | 否 | 500MHz 动态升频 + 调试 | 极客版 + HRV（不含 GNSS 补丁） |
| `3.110.078_o65m_hrv_debloat_debug_mod.zip` | 是 | 是 | 否 | 否 | 500MHz 动态升频 + 调试 | 只要精简、升频、调试与 HRV，不用 Canopus |
| `3.110.078_o65m_debloat_mod.zip` | 否 | 是 | 否 | 否 | 500MHz 动态升频 / 无调试 | 仅需精简 + 滑动升频 |
| `3.110.078_o65m_base_mod.zip` | 否 | 否 | 否 | 否 | 仅基础补丁 / 原厂调频 | 保留全部原厂预装与原厂调频 |
| `...-mod-private.zip` | 是 | 是 | 是 | 是 | 500MHz + 个人定制 | 作者个人定制版（含特定快捷入口改动） |
| `...-mod-hybrid-private.zip` | 是 | 是 | 是 | 是 | 500MHz + HyperOS 4 杂交 | Private + OS4 音效/字体/充电动画/图标 |
| `...-mod-hybrid-dangerous.zip` | 是 | 激进精简 | 是 | 是 | **极高风险实验项** | **仅作者自测，普通用户切勿刷入** |

## 二、Canopus Store 模块商店使用教程

**「模块商店」（`com.canopus.store`）** 让你无需连电脑，直接在手表上浏览、校验并一键安装/更新原生插件。

### 1. 准备工作

1. 刷入任意包含 `canopus` 的固件包。
2. 从 Releases 下载 `com.canopus.store.release.*.rpk`，通过 **OronBox / AstroBox** 安装到手表。
3. 确保手表已联网（通过手机蓝牙网络共享 `bt-net` 或手表 eSIM）。

### 2. 表端安装插件步骤

1. 打开手表应用列表中的 **「模块商店」**，确认顶部桥接状态在线。
2. 点击 **「刷新」** 获取最新模块列表。
3. 点击目标模块的安装或更新按钮：商店会自动下载、做 SHA-256 完整性校验并完成安装激活。
4. 安装后在 **Canopus Manager** 或手表桌面应用列表中直接打开使用。

### 3. 下载源切换

点击首页顶部 **「源设置」** 可切换 3 种模式：

- **自动切换（推荐）**：优先走国内访问更快的 **Cloudflare Pages**（`https://canopus-store-o65m.pages.dev/manifest.json`），失败自动回退 GitHub Releases。
- **仅 Cloudflare Pages**：适合国内直连环境。
- **仅 GitHub Releases**：备用源。

> **备选手动安装**：也可从 Releases 下载 `.canopus` 文件，用 OronBox / AstroBox 或 `canopus-push` 手动推送。

### 4. 已上架与新增原生模块一览

| 模块 ID | 名称 | 功能简介 | 固件要求 |
| :--- | :--- | :--- | :--- |
| `video_player` | 硬件视频播放器与播放服务 | Hantro x170 硬解 + VG-Lite 播放 H.264/AAC（`v2.1.7+` 支持本地与网络流硬件缩放输出参数（可直播 360P 宽屏流并省内存），修复二次播放/切集卡加载、原厂堆回退与快应用 SDK 兼容性、亮屏锁与遮盖息屏恢复），并为 `iptv_quickapp` 等快应用提供嵌入式硬解播放 | 任意 `canopus` 固件 |
| `cpu_freq` | CPU 频率控制 | 表端切换 `200 / 250 / 333.3 / 500 MHz` 与动态/常驻策略（`333 MHz` 仅建议关闭 eSIM 时使用） | 含 `ui_boost` 的 `canopus` 固件 |
| `scrollbar` | 原生滚动条增强 | 解锁系统隐藏的原生 LVGL 滚动条，支持自动淡出或常驻显示 | 任意 `canopus` 固件 |
| `vglite_demo` | VG-Lite 2.5D GPU 演示 | 直调原厂 Vivante VG-Lite 硬件矢量 GPU 自检与 30 FPS 贝塞尔动画 | 任意 `canopus` 固件 |
| `frosted_glass` | 实时液态玻璃引擎（v1.1.0） | 移植红米手表 7（q65）HyperOS 4 Q12 线性空间实时高斯模糊，默认开启精确白名单系统浮层拦截（仅 `gaussian_blur_1/2.bin`，支持 `/data/no_frosted_sys` 紧急开关与面板切换），并向原生应用 / Canopus 模块 / 快应用开放模糊能力 | 任意 `canopus` 固件 |
| `motion_vg` | VelaMotion 动效引擎（v0.5.0） | 真机实测 60 FPS（约 2 ms/帧、峰值 6 ms、0 超时）的 VG-Lite 硬件矢量 + 可打断弹簧动效引擎，新增系统事件灵动药丸（监听充电连接/断开与亮屏高心率，支持面板开关与 `/data/no_motion_events` 紧急关闭），内置液态玻璃灵动胶囊、矢量形变开关与共享动效卡接口 | 任意 `canopus` 固件 |
| `notify_bridge` | 快应用通知与灵动胶囊桥（v0.1.0） | 为快应用提供托管定时提醒、自驱动倒计时灵动胶囊与点击直达指定页面的能力（联动 `motion_vg`，退出快应用后仍可到点提醒） | 任意 `canopus` 固件 |
| `rec_export` | 录音机高速导出服务 | 走 `bt-net` 明文 HTTP 满速推送原厂录音（`v1.3.0+` `100 KB/s` 稳态高速推送，支持大文件 HTTP 断点续传、已传秒过、手表端直改电脑 IP 与「仅导出失败的录音」重试，提速 5–8 倍），兼容蓝牙 L2 导出 | 任意 `canopus` 固件 |
| `ext_res` | 外部资源加载器 | 配合 `hybrid-dangerous` 实验版自动拉取外置 `breath.res` | 仅 `hybrid-dangerous` 实验版 |
| `sleep_h4` | HyperOS 4 风格睡眠（v1.2.0） | 直接读取原厂睡眠与分期数据（不改算法），提供 H4 视觉前端、桌面图标与 60 FPS 液态睡眠动效卡（联动 `motion_vg`） | 任意 `canopus` 固件（`feat/o65m`） |
| `pressure_h4` | HyperOS 4 风格压力（v1.2.0） | 直接读取原厂压力分布与趋势数据，提供四档状态卡片、桌面图标与 60 FPS 液态压力动效卡（联动 `motion_vg`） | 任意 `canopus` 固件（`feat/o65m`） |
| `breath_h4` | HyperOS 4 风格呼吸（v1.2.0） | 独立呼吸引导应用（4-4 / 4-7-8 / 5-5 节律 + 阶段震动引导），支持一键启动 60 FPS 液态呼吸光环（联动 `motion_vg`），资源外置 `/data` 不占 app 分区 | 任意 `canopus` 固件（`feat/o65m`） |

### HyperOS 4 前端候选版

此分支适配 REDMI Watch 5 eSIM 3.110.078。以下变化还没有实机验证。

- **动效**　打开 VelaMotion 的胶囊演示，轻点图形可在展开和收起之间反向切换。高光跟随形变移动。退出演示后可看绘制耗时、超时帧和失败帧。打开演示时取一次背景，未启用玻璃模块时使用深色底。
- **液态玻璃**　预览出现 `Fallback` 表示未取得可用的完整屏幕，显示的是备用渐变。预览占用画面时，请关闭预览再导出图片。
- **睡眠、压力、呼吸**　三个独立的 Canopus 页面采用圆角分组。睡眠页分行显示已有的 HRV 指标，压力页展示完整的四档插画，呼吸页用随呼吸阶段变化的色块和进度条引导节奏。现有记录读取、传感器、震动节奏与同步逻辑保持原样。
- **血氧**　测量波形和提醒图属于杂交包原厂页面的资源更新。只安装上述模块不会改变血氧页面。

## 三、录音机高速导出与明文视频中转（手机 Termux 零依赖直收）

原厂录音经蓝牙小包导出约 `20 KB/s`；装好 **`rec_export v1.2.2+`** 后可走手表 `bt-net` 通道明文 HTTP 满速直推，**无需电脑与 Docker**，同一个接收脚本还兼任手机端明文视频中转站：

- **安卓手机（推荐）**：安装 F-Droid 版 Termux，运行单文件脚本 [`rec_export_server/rec_server.py`](../rec_export_server/rec_server.py)。手表默认目标地址即为 `http://127.0.0.1:8768`（免填 IP、户外无 Wi-Fi 也能导），录音自动保存到手机 **「下载 → WatchRecordings」**。
- **视频高速直传与免 TLS 中转**：把 `.mp4` 视频放进手机 **「下载 → WatchVideos」** 即可通过 `http://127.0.0.1:8768/videos/<文件名>` 明文高速传给手表（支持断点续传与进度拖动）；公网 HTTPS 视频流也可经手机 Termux 的 `/proxy?url=...` 卸载加密开销后再转发给手表。
- **电脑接收**：Windows / macOS / Linux 直接运行 `python3 rec_server.py` 即可（如需局域网内共享 `/proxy` 可加 `--allow-lan-proxy`）。
- 详细图文步骤见 [录音机高速导出与明文视频中转教程](../rec_export_server/README.md)。

## 四、HRV 监测与趋势看板（可选）

- **手表端**：刷入文件名含 `_hrv_` 的固件后，开机第 45 秒自动启动独立沙箱 `hrv_daemon.wasm`，打开「HRV监测」快应用即可查看实时数据与历史趋势。
- **电脑 / NAS 趋势看板**：使用 Docker 一键部署接收端（`:8765`）和趋势看板（`:8766`）：

```bash
mkdir -p hrv-server/exports && cd hrv-server
curl -fsSLO https://raw.githubusercontent.com/xxvinciaxx/RedmiWatch5-ReserchNote/main/deploy/hrv-server/docker-compose.yml
docker compose up -d
```

打开 `http://<服务器IP>:8766` 查看 `lnRMSSD` 正常带、恢复评分与 PPG 波形；在手表 **「HRV监测 → 历史 → 导出」** 填入服务器局域网 IP 即可增量同步。

### 开放数据导出（Intervals.icu / Apple Health / Health Connect / CSV / JSON）

- **看板一键导出**：在看板顶部栏选好时间范围与状态筛选（如「7天」「睡眠」）后，右侧选择目标格式并点击 **「导出」**（对应接口 `GET /api/export?format=intervals|apple_health|health_connect|csv|json`），自动过滤松动/异常记录并下载标准文件：
  - **Intervals.icu Wellness CSV**（`intervals`）：生成 `date,hrv,hrvSDNN,restingHR,readiness`，夜间睡眠自动归属到次日清晨日期，可直接上传至 Intervals.icu；
  - **Apple Health XML**（`apple_health`）：生成含 `HKQuantityTypeIdentifierHeartRateVariabilitySDNN` 与 `HeartRate` 的标准 `export.xml`；
  - **Android Health Connect JSON**（`health_connect`）：生成 `HeartRateVariabilityRmssdRecord` 与 `HeartRateRecord` 结构化数据；
  - **标准 CSV / JSON**（`csv` / `json`）：适合自行用 Excel、Python 或 BI 工具二次分析。
- **离线直转手表日志**：若直接从手表拷贝出 `/data/quickapp/files/com.hrv.o65m/hrv_history.jsonl` 或本地 `exports/` 目录，也可不启动看板直接转换：

```bash
python3 scripts/hrv_open_export.py --input hrv_history.jsonl --format intervals --output wellness.csv
```

> macOS / Windows Docker Desktop 用户请注释 `docker-compose.yml` 中的 `network_mode: host`，并取消注释 `ports: ["8765:8765", "8766:8766"]`。

## 五、防变砖安全模式与常见问题

- **开机错峰启动**：刷机后开机前 30 秒优先保障原厂系统稳定，第三方后台会在第 45 秒后陆续启动，属正常现象。
- **OTA 刷机自动生效（不留旧版残留）**：每次刷入新版全量包或 `slim` / `ddelta` 增量包后，系统会在首次开机时自动比对固件版本指纹，清理 `/data` 中旧版的底层热覆盖文件并同步新版图标，确保修复立即生效，同时完整保留你已安装的插件与个人数据。
- **自动安全模式（三连重启熔断）**：如果某个插件导致手表连续 2 次在 90 秒内异常重启，第 3 次开机会自动触发安全模式（`/tmp/.u_safe_mode`），**一次性跳过全部第三方组件**并以纯净原厂状态开机，故障记录保存在 `/data/safe_mode.log`。
- **不想用 HRV 了怎么关（无需 Root / 调试桥）**：如果刷了 `_hrv_` 版但不再需要 HRV，普通用户推荐直接采用以下任一方式：
  - **最干净**：直接刷一个不含 `_hrv_` 的常规 **`*_slim.zip`** 增量包（约 14 MB，不丢数据），即可彻底移除 HRV 后台；
  - **免刷机**：在手表「HRV监测」快应用里把自动采集模式切为「关闭」，后台不再自动采集。
- **单组件紧急开关（仅限已启用调试桥的高级用户）**：普通快应用无权写入 `/data/` 根目录；已接入调试桥的用户可在 `ap>` 终端执行 `echo 1 > /data/<文件名>` 并重启来单独停用某项后台：
  - `/data/no_canopus`：停用 Canopus 框架
  - `/data/no_canopus_store`：停用模块商店桥接
  - `/data/no_uiboost`：停用动态升频守护
  - `/data/no_hrv`：停用 HRV 后台采集
- **关于 `hrv_engine` 下线**：原 Canopus 后装版 `hrv_engine` 已归档，现在需要 HRV 请直接刷 `_hrv_` 固件，不需要则刷普通版。
