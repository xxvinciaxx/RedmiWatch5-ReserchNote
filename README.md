# REDMI Watch 5 eSIM (`o65m`) 魔改固件、Canopus 原生生态与健康/影音套件

> 基于 [sensen1234/RedmiWatch5-ReserchNote](https://github.com/sensen1234/RedmiWatch5-ReserchNote) 持续扩展与工程化维护（Apache-2.0）。
>
> [!WARNING]
> **适用设备与风险提示**：本仓库仅针对 **REDMI Watch 5 eSIM（代号 `miwear.watch.o65m`，固件版本 `3.110.078`）**，请勿刷入标准蓝牙版或其他型号。AP 补丁会修改已签名分区并破坏官方 AVB 校验，`--enable-canopus` 会放行 MPU Region 1 的 `XN/PXN` 位以支持原生模块动态加载。刷机存在变砖风险，操作前请务必核对 `SHA256SUMS.txt` 并做好回退准备；非信任网络下请勿长期启用调试桥。

## 一、项目整体现状（`v1.2.13`）

本项目围绕 **REDMI Watch 5 eSIM (`3.110.078`)** 构建了一套完整的定制固件、原生模块生态与快应用能力体系，现已完成长期物理实机验证与 GitHub Actions 自动化发布：

- **固件精简、系统增强与 GNSS/快应用定位修复（`v1.2.13`）**：由 Rust 并行打包引擎 `tools/o65m-pack` 对 `vela_ap.bin` / `vela_sensor.bin` 与 `/quickapp` ROMFS 做字节级精准修补，解除 20 个快应用/表盘上限（→ 256）与 350 MB 空间保留（→ 32 MB）、精简 17 个冗余轻应用与 3 个重复包（节省约 6.49 MB）、关闭 `onetrack` 遥测、保留 iOS 同步后的自制快应用、修复 WAMR（`iwasm`）多实例破坏 `/etc/ofonod.aot` 导致 eSIM 异常的问题，并提供实机验证的 **GNSS 全套修复**：
  - **快应用 `system.geolocation` 零值过滤修复（`v1.2.13` 新增，实机窗边 14 秒定位成功）**：修复 `vela_ap.bin` 中 `sensor_gps_topic_cb @ 0x60D699A0` 对 `altitude`/`speed`/`haccuracy`/`vaccuracy` 误用 `isnormal()` 导致静止（`speed=0`）或无 GST 语句（`hacc/vacc=0`）时有效定位帧被 100% 丢弃的问题，同时保留经纬度零值与全部 `NaN`/`Inf` 防护；
  - **海拔实时刷新 & EPO 辅助定位修复**：解除 `0x60D69AE0` 静态海拔缓存锁死，修复 `vela_sensor.bin` `gnss_epo_6h_aiding` 重复打开文件与 `lseek` 失败时的 FD 泄漏。
- **开箱即用的 Canopus 原生模块生态与模块商店**：预埋 Canopus Supervisor（`L2 0x43`）、Native Manager UI、`cpc_boot_init.wasm` 与零待机唤醒的商店桥接守护进程 `canopus_store_bridge.wasm`，支持在手表上通过 **「模块商店」（`com.canopus.store` `v1.0.3`）** 直接浏览、SHA-256 校验并一键热装/更新原生 C/Rust 插件，现已上架 **`video_player`、`cpu_freq`、`scrollbar`、`vglite_demo`、`ext_res`、`rec_export`** 六大模块。
- **快应用硬件视频播放能力服务 & IPTV 直播（`v1.2.8+`）**：`video_player` 升级至 **`v2.1.1`**，依托 Hantro x170 硬解、VG-Lite GPU 与运行时 MPU 无损 Non-Cacheable 堆切片，通过 File IPC 向第三方快应用开放全屏与嵌入式 `(x,y,w,h)` H.264/AAC 硬件播放、Seek/音量/HUD 与看门狗能力；并配套推出基于该能力的 **`iptv_quickapp`（`com.iptv.o65m`）** 表端直播快应用。
- **原生 HRV 监测体系（统一预装 `hrv_daemon.wasm` 独立沙箱引擎）**：
  - 所有文件名含 `_hrv_` 的固件内置独立 WAMR（`iwasm`）沙箱后台引擎 **`hrv_daemon.wasm`** 与零后台薄 UI 快应用 `com.hrv.o65m`（`25 Hz` 双通道 PPG 相干融合 + 腕温/睡眠分期读取 + 运动退避 + 紧跟系统官方心率周期低功耗采样 + `bt-net` 静默局域网同步），配套本地/Docker HRV 趋势看板；
  - **选包原则**：需要 HRV 直接刷带 `_hrv_` 的固件（可随时放置 `/data/no_hrv` 关停）；不需要 HRV 直接刷不含 `_hrv_` 的纯净/日常固件。原 Canopus `hrv_engine` 模块因与 LVGL 主线程共享栈、故障域无隔离且双引擎维护成本过高，已正式下线归档（详见 [hrv-engine-o65m/README.md](canopus/modules/hrv-engine-o65m/README.md)）。
- **两级防变砖安全模式与单次自愈机制（`v1.2.0+`）**：
  - **+30 秒错峰启动**：开机后优先保障系统与 Canopus 就绪，非核心后台延后至第 45 秒启动，留出充足的 OronBox / 调试桥救砖缓冲窗口；
  - **单组件自愈 + 全局三连重启熔断**：`canopus` 与 `hrv_daemon` 具备 `.loading` / `.hrv_loading` 单次跳过自愈机制；若任意组件导致连续 2 次在 90 秒内异常重启，第 3 次开机自动进入全局安全模式（`/tmp/.u_safe_mode`），**一次性跳过全部第三方组件**并记录 `/data/safe_mode.log`，确保手表以纯净原厂状态开机不断联、不变砖。
- **流畅度与续航平衡**：提供 100% 原厂调频的稳定日常版（`clean`）与带离线动态升频守护 `ui_boost.wasm`（v2.4，默认 eSIM 安全的 `500 MHz` 动态策略，息屏 `poll(-1)` 零唤醒）的极客版；配套 `cpu_freq` `v1.3.1` 模块在息屏/AOD 时即时释放 `cpufreq_qos` 投票。
- **完整 CI/CD 与双源分发**：每次打 `v*` 标签自动通过 `o65m-pack` 并行生成全部固件变体、HRV / 模块商店 / 调试桥 `.rpk`、全部 6 个 `.canopus` 原生模块、多架构 Docker 镜像，并同步部署静态目录至 **Cloudflare Pages**（主源）与 **GitHub Releases**（备用源）。

## 二、普通用户快速上手

### 1. 选哪一个固件包？

前往本仓库的 [Releases 页面](https://github.com/xxvinciaxx/RedmiWatch5-ReserchNote/releases/latest) 下载对应 `.zip` 固件包（按需任选一个刷入即可）：

- **绝大多数用户推荐（稳妥省心日常版，不含 HRV）**：`3.110.078_o65m_debloat_canopus_gnss_clean_mod.zip`
  包含系统精简 + Canopus 原生模块框架 + 模块商店桥接 + 完整 GNSS/快应用 GPS 修复，**100% 保留原厂 CPU 调频策略、无调试钩子且不含 HRV 后台**，eSIM 稳定性与待机续航最稳。
- **折腾 / 追求流畅但不需要 HRV（极客纯净版）**：`3.110.078_o65m_debloat_canopus_gnss_mod.zip`
  在日常版基础上加入 `ui_boost` 500 MHz 动态升频与 `boot.sh` 调试钩子，同样不含 HRV。
- **需要 HRV 监测（全功能预装版）**：`3.110.078_o65m_hrv_debloat_canopus_gnss_mod.zip`
  包含精简 + Canopus + GNSS 修复 + `ui_boost` 动态升频 + `boot.sh` 调试钩子 + **预装独立沙箱 `hrv_daemon.wasm` 与「HRV监测」快应用**。

> **HRV 选包规则**：HRV 后台已统一收口为预装独立沙箱 `hrv_daemon.wasm`（不再提供 Canopus 后装版 `hrv_engine`）。**需要 HRV 请直接刷文件名含 `_hrv_` 的版本；不需要 HRV 请直接刷不含 `_hrv_` 的版本**（含 `_hrv_` 版本也可通过放置 `/data/no_hrv` 随时停用）。
>
> [!CAUTION]
> **关于 `*-dangerous.zip` 产物的极高风险提示**：Releases 中新增的 `3.110.078_o65m_hrv_debloat_canopus_gnss_mod-hybrid-dangerous.zip` 为**极高风险 / 激进精简实验版**，包含尚未经过长期实机验证的激进遥测裁剪、底层渲染/触摸轮询参数修改及 `breath.res` 外置改造，**仅限作者本人刷机测试，普通用户切勿刷入**！其余常规版本（包括 `clean` 日常版、`gnss` 极客版、`private` 与 `hybrid-private`）均未合入这些实验性改动，保持稳定。

<details>
<summary>查看全部 12 个固件变体对照表（含实验性 dangerous 版）</summary>

| 固件包名 | 预装 HRV (`hrv_daemon`) | 精简预装 | Canopus 生态 | GNSS / GPS 修复 | 调频 / 调试策略 | 适用场景 |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| `3.110.078_o65m_debloat_canopus_gnss_clean_mod.zip` | 否 | 是 | 是 | 是 | 原厂调频 / 无调试 | **首选日常版**：最稳、支持插件与快应用 GPS 修复（不需要 HRV 时首选） |
| `3.110.078_o65m_debloat_canopus_clean_mod.zip` | 否 | 是 | 是 | 否 | 原厂调频 / 无调试 | 日常稳定版（不需要 GNSS 补丁，不含内置 HRV） |
| `3.110.078_o65m_debloat_canopus_gnss_mod.zip` | 否 | 是 | 是 | 是 | 500MHz 动态升频 + 调试钩子 | **极客纯净版**：需升频、调试、Canopus 与 GPS 修复，但不内置 HRV |
| `3.110.078_o65m_hrv_debloat_canopus_gnss_mod.zip` | 是 | 是 | 是 | 是 | 500MHz 动态升频 + 调试钩子 | **全功能极客版**：需升频、调试、Canopus、GPS 修复与内置 HRV |
| `3.110.078_o65m_hrv_canopus_gnss_mod.zip` | 是 | 否 | 是 | 是 | 500MHz 动态升频 + 调试钩子 | **全功能保留原厂版**：同上，但保留全部原厂预装快应用 |
| `3.110.078_o65m_hrv_debloat_canopus_mod.zip` | 是 | 是 | 是 | 否 | 500MHz 动态升频 + 调试钩子 | 极客版（不含 GNSS 补丁，内置 HRV 后台） |
| `3.110.078_o65m_hrv_debloat_debug_mod.zip` | 是 | 是 | 否 | 否 | 500MHz 动态升频 + 调试钩子 | 仅需精简 + 升频 + `boot.sh` 调试 + 内置 HRV，不用 Canopus |
| `3.110.078_o65m_debloat_mod.zip` | 否 | 是 | 否 | 否 | 500MHz 动态升频 / 无调试 | 仅需系统精简 + 滑动升频（不含内置 HRV） |
| `3.110.078_o65m_base_mod.zip` | 否 | 否 | 否 | 否 | 仅基础 AP 补丁 / 无调试 | 保留全部原厂预装与原厂调频（不含内置 HRV） |
| `3.110.078_o65m_hrv_debloat_canopus_gnss_mod-private.zip` | 是 | 是 | 是 | 是 | 500MHz 动态升频 + 调试钩子 + 个人定制 | **作者按个人需求定制的开发版**（含骑行心率广播、设置顶栏与指南针快捷入口改动） |
| `3.110.078_o65m_hrv_debloat_canopus_gnss_mod-hybrid-private.zip` | 是 | 是 | 是 | 是 | 500MHz 升频 + 调试 + 个人定制 + HyperOS 4 杂交 | **Private + HyperOS 4 杂交版**（OS4 音效/字体/57 帧充电动画/51 图标 + 66 个热图标零解压） |
| `3.110.078_o65m_hrv_debloat_canopus_gnss_mod-hybrid-dangerous.zip` | 是 | **激进精简** | 是 | 是 | **⚠️ 极高风险试验项** | **⚠️ 极高风险 / 激进精简（仅作者自测，普通用户切勿刷入！）**：在 `hybrid-private` 基础上叠加激进遥测/日志裁剪（`power_log`、`OFONO_RIL_TRACE`、9 处 `event_track`/`log_uploader` 打桩）、8ms 触摸轮询、255KB FreeType 缓存、关闭 TileView 滑动透明度重绘，以及外置 `breath.res`（需装 `ext_res` 模块）+ 829 张小部件素材全量解压缩，待实机验证稳定后再合并入常规产物 |

</details>

### 2. 刷机后的日常使用要点

- **HRV 监测使用方式**：
  - 统一使用预装方案：刷入文件名含 `_hrv_` 的固件后，开机第 45 秒自动启动独立沙箱 `hrv_daemon.wasm`，打开预装的「HRV监测」快应用即可查看实时数据、历史趋势与局域网导出（放置 `/data/no_hrv` 或在快应用中关闭采集可随时停用）；
  - 不需要 HRV 的用户直接刷入不含 `_hrv_` 的日常/纯净固件即可，不再提供 Canopus 后装版 `hrv_engine`。
- **快应用与表盘安装**：可通过 OronBox / AstroBox 等工具直接安装 Releases 中的 `.rpk`（模块商店 `com.canopus.store`、HRV 监测 `com.hrv.o65m`、独立调试桥 `com.dbg.o65m`）及自定义表盘（如 `vital_flow_cycling_hr_120917345996.bin`）；IPTV 直播快应用（`com.iptv.o65m`）可在 `iptv_quickapp/` 源码目录本地构建安装。
- **紧急开关与安全模式**：如需临时停用单个组件，可在手表 `/data/` 放置 `/data/no_canopus`、`/data/no_canopus_store`、`/data/no_uiboost` 或 `/data/no_hrv` 并重启；若因异常导致连续 2 次在 90 秒内重启，第 3 次开机将自动进入安全模式并禁用全部第三方组件（日志见 `/data/safe_mode.log`）。

## 三、Canopus Store 模块商店使用与访问教程

**Canopus Store（「模块商店」，包名 `com.canopus.store` `v1.0.3`）** 是专为 `o65m` 打造的轻量级表端插件商店，配合预埋在固件中的原生桥接守护进程 `canopus_store_bridge.wasm`，让你无需连接电脑即可在手表上浏览、校验并一键安装/更新 Canopus 原生模块。

### 1. 前置准备

1. **刷入任意 `canopus` 版本固件**（如 `3.110.078_o65m_debloat_canopus_gnss_clean_mod.zip` 或 `3.110.078_o65m_debloat_canopus_gnss_mod.zip`），固件已预置 Canopus Supervisor、静默引导器和零待机唤醒的 `canopus_store_bridge.wasm`。
2. **安装模块商店快应用**：在 [Releases 页面](https://github.com/xxvinciaxx/RedmiWatch5-ReserchNote/releases/latest) 下载 `com.canopus.store.release.*.rpk`，使用 OronBox / AstroBox 安装到手表。
3. **保持手表联网**：确保手表已通过手机蓝牙网络共享（`bt-net`）或 eSIM 连通外网。

### 2. 表端操作步骤

1. 打开手表应用列表中的 **「模块商店」**，顶部会显示当前下载源标识与桥接器在线状态。
2. 点击顶部 **「刷新」**，拉取最新模块清单并展示各模块的版本号、体积与本地安装状态。
3. 点击目标模块的安装/更新按钮：快应用会先下载 `.canopus` 包并执行纯 JS **SHA-256 完整性校验**，校验通过后由 `canopus_store_bridge.wasm` 通过 `/dev/canopus` 完成原生安装、启用与激活。
4. 安装完成后，即可在手表的 **Canopus Manager** 中打开或管理对应原生模块。

### 3. 下载源说明与「源设置」

点击商店首页顶部的 **「源设置」** 可切换 3 种网络策略：**自动切换（推荐，优先 Cloudflare Pages，失败自动回退 GitHub Releases）**、**仅 Cloudflare Pages**、**仅 GitHub Releases**。

- **Cloudflare Pages 线上清单（主源）**：`https://canopus-store-o65m.pages.dev/manifest.json`
- **GitHub Releases 清单（备用源）**：`https://github.com/xxvinciaxx/RedmiWatch5-ReserchNote/releases/latest/download/canopus_manifest.json`

### 4. 当前已上架原生模块

| 模块 ID | 名称 | 当前版本 | 功能简介 | 固件要求 |
| :--- | :--- | :---: | :--- | :--- |
| `video_player` | 硬件视频播放器与播放服务 | `v2.1.1` | 调用 Hantro x170 硬解与 VG-Lite 播放 H.264/AAC 视频；提供面向快应用的 File IPC 全屏/嵌入式 `(x,y,w,h)` 硬件播放能力（支持 `iptv_quickapp` 及 [serve_video.py](canopus/modules/video-player-o65m/serve_video.py) 拉流） | 任意 `canopus` 固件 |
| `cpu_freq` | CPU 频率控制 | `v1.3.1` | 表端切换 `200 / 250 / 333.3 / 500 MHz` 与 `动态 / 常驻` 策略（息屏/AOD 即时释放 QoS 投票防漏电；`333 MHz` 仅建议关闭 eSIM 时使用） | 需含 `ui_boost` 的 `canopus` 固件 |
| `scrollbar` | 原生滚动条增强 | `v7.0.1` | 运行时按需解锁系统隐藏的原生 LVGL 滚动条，支持「自动淡出 / 常驻显示」与 TileView 开关 | 任意 `canopus` 固件 |
| `vglite_demo` | VG-Lite 2.5D 硬件矢量 GPU 测试 | `v1.0.1` | 零刷机直调原厂 24 个 Vivante VG-Lite 硬件矢量 API，提供 GPU 自检与 30 FPS 抗锯齿贝塞尔动画演示 | 任意 `canopus` 固件 |
| `ext_res` | 外部资源加载器 | `v1.0.2` | 配合 `hybrid-dangerous` 试验固件使用：自动从 Cloudflare Pages 拉取外置 `breath.res` 至 `/data/res/` 并零重启热挂载至 LVGL `S:` 驱动（未就绪时弹窗提示并触发后台下载） | `hybrid-dangerous` 试验固件 |
| `rec_export` | 录音机高速导出服务 | `v1.2.0` | 支持表端一键经 `bt-net` 高速推送原厂录音（`100–150 KB/s`，手机 Termux / 电脑零依赖直收，无需 Docker，详见 [零基础保姆级教程](rec_export_server/README.md)），并兼容 BLE L2 `0x43` 插件拉取 | 任意 `canopus` 固件 |

> 注：原 `hrv_engine` 模块已正式下线归档，HRV 统一使用 `_hrv_` 固件预装的独立沙箱 `hrv_daemon.wasm`（原因复盘见 [hrv-engine-o65m/README.md](canopus/modules/hrv-engine-o65m/README.md)）。

> **备选手动安装方式**：也可直接从 Releases 下载 `.canopus` 文件，通过 **OronBox / AstroBox** 或 `canopus-push` 手动推送安装。

## 四、录音机高速导出专区（零基础 / 无需 Docker，手机 Termux 直收）

原厂录音机通过蓝牙小包（BLE L2 `0x43`）导出仅有 `~20 KB/s`，较长录音耗时明显。升级 **`rec_export v1.2.0+`** 后，可改走手表自带的 **`bt-net` 蓝牙网络通道直推 HTTP**，实测速度达 **`100–150 KB/s`**（提速 **5～7 倍**），且**完全不需要 Docker 或电脑**：

- **零基础保姆级图文教程（推荐先看）**：👉 **[进入录音机高速导出专区（`rec_export_server/README.md`）](rec_export_server/README.md)**
- **安卓手机 Termux 离线直收（最推荐）**：在手机安装 F-Droid 版 Termux 并运行零依赖单脚本 [`rec_export_server/rec_server.py`](rec_export_server/rec_server.py)，手表默认目标地址即 `http://127.0.0.1:8768`（免填 IP、户外无 Wi-Fi 也能直接导出）。导出后录音自动存入手机 **「下载 → WatchRecordings」**，也可在手机浏览器打开 `http://127.0.0.1:8768` 直接在线试听与下载。
- **Windows / macOS / Linux 电脑直收**：直接运行 `python3 rec_server.py` 即可接收（无需 Docker）。
- **100% 向下兼容**：原 AstroBox / OronBox 蓝牙 L2 `0x43` 插件拉取与删除接口全部保留。

## 五、HRV 趋势看板一键部署（可选）

使用 Docker 在局域网电脑、NAS 或软路由上启动数据接收端（`:8765`）与零依赖 HRV 趋势看板（`:8766`）：

```bash
mkdir -p hrv-server/exports && cd hrv-server
curl -fsSLO https://raw.githubusercontent.com/xxvinciaxx/RedmiWatch5-ReserchNote/main/deploy/hrv-server/docker-compose.yml
docker compose up -d
```

- 浏览器打开 `http://<服务器IP>:8766`，即可查看个人 `lnRMSSD` 稳态正常带、恢复准备度评分（`0–100`）、整夜修复斜率、24 小时昼夜节律，以及逐搏 **RR 折线图、Poincaré 散点图与 12s 去基线 PPG 脉搏波**。
- 在手表 **「HRV监测 → 历史 → 导出」** 中填入服务器局域网 IP（端口 `8765`），即可通过手机蓝牙网络共享一键增量同步数据。

> macOS / Windows Docker Desktop 用户请在 `docker-compose.yml` 中注释 `network_mode: host`，并取消注释 `ports: ["8765:8765", "8766:8766"]`。

## 六、核心技术架构（面向开发者）

1. **Rust 极速固件打包引擎（[tools/o65m-pack/](tools/o65m-pack/)）**
   CI 生产环境主力打包器，基于 `rayon` 并行修补 `vela_ap.bin` / `vela_sensor.bin` / `vela_quickapp.bin` 并零拷贝重组全部 **10 个** OTA `.zip` 变体，内建 `genromfs -a 512` 校验与 NuttX NSH `u.sh` 两级防变砖脚本生成。
2. **AP / Sensor 精准补丁与 ROMFS 脚本（[scripts/patch_o65m_3110078.py](scripts/patch_o65m_3110078.py) & [scripts/patch_quickapp_romfs.py](scripts/patch_quickapp_romfs.py)）**
   与 `o65m-pack` 保持同步的零依赖纯 Python 参考实现：快应用与表盘上限 `20 → 256`、空间保留 `350 MB → 32 MB`、`sensor_ppgd` 裸 FIFO 映射至 `subscribeHumidity()`、解除 `music_timeout_cb` 60s 强杀、保留 iOS 同步自制应用、WAMR 多实例安全修复（保护 `/etc/ofonod.aot` 与 eSIM）、禁用 `onetrack` 遥测、可选 `--enable-canopus`（清除 `xr_mpu_init @ 0x60f5e2d4` Region 1 `XN+PXN`）、`--fix-gnss-altitude`（含 `sensor_gps_topic_cb @ 0x60D699A0` 12 字节 `isnormal()` 零值过滤修复 + `0x60D69AE0` 海拔刷新修复）、`--fix-gnss-epo` 与 `--enable-boot-hook`；ROMFS 精简 17 个轻应用与 3 个冗余包（节省约 6.49 MB）。
3. **无调试口下的 WAMR 原生引擎与调试桥（[debug_bridge/](debug_bridge/)）**
   利用固件内置 `iwasm` 导出的 691 个原生 C/POSIX/Socket/`posix_spawn`/`insmod` 符号，实现：
   - `hrv_daemon.wasm`：唯一官方 HRV 后台引擎，双通道 PPG 相干融合 + 腕温/睡眠分期采集，带运动退避与官方心率周期对齐，采用有界 `usleep()` 轮询与静态 BSS 缓冲（规避 NuttX WAMR uORB `poll()` 挂死与栈溢出）；
   - `ui_boost.wasm`（v2.4）：基于 `/dev/uorb/screen_status0` 的息屏零唤醒动态调频守护；
   - `canopus_store_bridge.wasm`：监听快应用暂存目录并经 `/dev/canopus` CPC2 协议完成原生安装激活；
   - `debug_agent.wasm` + [debug_server.py](debug_bridge/debug_server.py) + 独立「调试桥」快应用（[debug_quickapp/](debug_quickapp/)，`com.dbg.o65m`）：经 `bt-net` 主动出站的反向 TCP `ap>` root NuttX 终端（已与 HRV 快应用解耦，开机钩子执行 `/data/quickapp/files/com.dbg.o65m/boot.sh`）。
4. **Canopus `o65m` 原生模块开发（[canopus/](canopus/)）**
   上游移植分支见 [xxvinciaxx/Canopus (feat/o65m)](https://github.com/xxvinciaxx/Canopus/tree/feat/o65m)。本仓库提供 C 与 `#![no_std]` Rust 模板、`video_player v2.1.1` 硬件视频播放服务（运行时 MPU `R1/R7/R8/R15` 无损切片提供 Non-Cacheable VPU 堆 + File IPC 供快应用调用）、`rec_export` 录音机 BLE 导出、`cpu_freq`、`scrollbar`、`vglite_demo`、`ext_res` 等原生模块及完整开发规范。

## 七、本地源码构建与测试

```bash
# 1. 使用 Rust 打包引擎一次构建并校验全部 10 个固件变体（推荐）
cd tools/o65m-pack && cargo test && cargo build --release && cd ../..

# 2. 或使用 Python 脚本单独生成基础版 / 精简版固件
python3 scripts/patch_o65m_3110078.py /path/to/3.110.078.zip --all -o 3.110.078_o65m_base_mod.zip
python3 scripts/patch_quickapp_romfs.py 3.110.078_o65m_base_mod.zip \
  --debloat --inject-ui-boost debug_bridge/ui_boost.wasm \
  -o 3.110.078_o65m_debloat_mod.zip

# 3. 生成「活力骑行」快捷键表盘
python3 scripts/patch_watchface_cycling_hr.py --from-firmware /path/to/3.110.078.zip --new-id 120917345996 -o vital_flow_cycling_hr_120917345996.bin

# 4. 运行 Python 与前端单元测试
python3 -m unittest discover -s scripts -p "test_*.py" -v
cd hrv_quickapp && npm test
cd ../canopus_store && npm test
cd ../debug_quickapp && npm test

# 5. 启动宿主机 HTTP 一键下发（:9998）+ 反向 TCP 调试控制台（:9999）
python3 debug_bridge/debug_server.py --host 0.0.0.0 --port 9999 --stage-port 9998 --keepalive 5
```

## 八、仓库目录与文档索引

- [tools/o65m-pack/](tools/o65m-pack/)：Rust 并行固件修补与 ROMFS 打包引擎（CI 主力构建工具）
- [canopus/](canopus/)：实机验证版 `canopus_supervisor.elf`、`manager_icon.bin`，全部在役原生模块源码（[video-player-o65m](canopus/modules/video-player-o65m/)、[cpu-freq-o65m](canopus/modules/cpu-freq-o65m/)、[scrollbar-o65m](canopus/modules/scrollbar-o65m/)、[vglite-demo-o65m](canopus/modules/vglite-demo-o65m/)、[ext-res-o65m](canopus/modules/ext-res-o65m/)、[rec-export-o65m](canopus/modules/rec-export-o65m/)）、已下线归档的 [hrv-engine-o65m](canopus/modules/hrv-engine-o65m/) 以及 [rust-o65m 模板](canopus/templates/rust-o65m/)
- [rec_export_server/](rec_export_server/)：**录音机高速导出专区** — 零依赖 Python 接收端（`rec_server.py`，支持安卓 Termux 离线直收与电脑接收）及零基础保姆级使用教程（`README.md`）
- [canopus_store/](canopus_store/)：手表端「模块商店」快应用（`com.canopus.store`）源码与单测
- [hrv_quickapp/](hrv_quickapp/)：纯 HRV 零后台薄 UI 快应用（`com.hrv.o65m`）源码与 `node --test` 单测
- [debug_quickapp/](debug_quickapp/)：独立表端「调试桥」快应用（`com.dbg.o65m`）源码与 `node --test` 单测（配合 `debug_bridge/debug_server.py` 一键下发 `boot.sh` / `debug_agent.wasm`）
- [iptv_quickapp/](iptv_quickapp/)：基于 `video_player v2.0.x` 硬件视频播放服务的表端 IPTV 直播快应用（`com.iptv.o65m`）源码
- [debug_bridge/](debug_bridge/)：WAMR 原生守护进程与工具源码（`hrv_daemon.c`、`ui_boost.c`、`canopus_store_bridge.c`、`cpc_boot_init.c`、`debug_agent.c`）、宿主机控制台及 `boot.sh.example`
- [scripts/](scripts/)：Python 固件补丁、`/quickapp` ROMFS 打包参考实现、表盘生成、Canopus Store 清单构建与 HRV 看板后端脚本
- [dashboard/](dashboard/) & [deploy/hrv-server/](deploy/hrv-server/)：离线 HRV 趋势看板前端与多架构 Docker Compose 配置
- [docs/CANOPUS_O65M_MODULE_DEV_GUIDE.md](docs/CANOPUS_O65M_MODULE_DEV_GUIDE.md) & [AGENTS.md](AGENTS.md)：`o65m` Canopus 原生模块开发指南与工程约束
- [patch_rmw5.py](patch_rmw5.py)：原上游基础补丁脚本
- [analysis/](analysis/)：逆向分析与工程排障笔记
  - [CANOPUS-O65M-BRINGUP.md](analysis/CANOPUS-O65M-BRINGUP.md)：Canopus `o65m` 实机移植、MPU `XN/PXN`、`insmod ET_REL` 与 ABI 适配记录
  - [VIDEO-PLAYER-O65M.md](analysis/VIDEO-PLAYER-O65M.md)：H.264/AAC 硬解播放器逆向、MPU Non-Cacheable 动态切片与 `mediad` 死锁修复
  - [QUICKAPP-ROMFS-DEBLOAT.md](analysis/QUICKAPP-ROMFS-DEBLOAT.md)：`/quickapp` 分区结构、冗余包清理、RPK 预埋与 `onetrack` 禁用
  - [NATIVE-DEBUG-AND-WAMR.md](analysis/NATIVE-DEBUG-AND-WAMR.md)：117 个 builtin 清单、`bt-net` 调试通道与 WAMR 691 原生符号 ABI
  - [RECOVERY-AND-BOOT-ARCHITECTURE.md](analysis/RECOVERY-AND-BOOT-ARCHITECTURE.md)：`o65m` 启动链、`user/factory` 双槽、`ota_recovery.sh` 验签退出及零售机 Recovery 不可用原因分析
  - [CURRENT-FIRMWARE-SENSOR-ACCESS.md](analysis/CURRENT-FIRMWARE-SENSOR-ACCESS.md) / [HEALTH-SENSOR-INTERFACES.md](analysis/HEALTH-SENSOR-INTERFACES.md)
  - [QUICKAPP-BRIDGE.md](analysis/QUICKAPP-BRIDGE.md) / [QUICKAPP-CAPTURE-STARTUP.md](analysis/QUICKAPP-CAPTURE-STARTUP.md) / [CAPTURE-NORMAL-MODE.md](analysis/CAPTURE-NORMAL-MODE.md)
  - [AP-PATCH-ACCEPTANCE-RECOVERY.md](analysis/AP-PATCH-ACCEPTANCE-RECOVERY.md) / [LOADING-OPTIONS.md](analysis/LOADING-OPTIONS.md)