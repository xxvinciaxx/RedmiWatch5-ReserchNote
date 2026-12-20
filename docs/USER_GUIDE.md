# REDMI Watch 5 eSIM (`o65m`) 普通用户指南

> 这份指南专门写给**日常使用和刷机的表友**：尽量不讲晦涩代码术语，只讲**选哪个包、装完能干嘛、哪些插件省电好用、出问题怎么一键恢复**。如果你是开发者，请直接看 [开发者文档](DEVELOPER_GUIDE.md)。

> **刷机前必看**：所有固件和插件**仅适用于 REDMI Watch 5 eSIM（`3.110.078`）**，蓝牙版或其他型号切勿刷入。`*-dangerous.zip` 属于作者个人高危实验包，主力手表千万不要刷。

## 一、30 秒选对适合你的固件

直接去 [在线下载页 (`/releases/`)](https://canopus-store-o65m.pages.dev/releases/)（国内直连）或 [GitHub Releases](https://github.com/xxvinciaxx/RedmiWatch5-ReserchNote/releases/latest) 下载。**绝大多数人只看下面 3 个推荐版本就够了：**

1. **最稳日常首选（推荐 90% 用户 · 默认内置 HRV）**：`3.110.078_o65m_hrv_debloat_canopus_gnss_clean_mod.zip`
   - **特点**：精简多余预装、解除 20 个应用上限、修复第三方软件 GPS 定位、支持手表商店装插件。
   - **为什么推荐**：100% 保留原厂省电调频，没有后台采集和调试服务，**eSIM 信号和续航最稳**。
2. **想要 HyperOS 4 颜值（稳妥杂交版 · 默认内置 HRV）**：`3.110.078_o65m_hrv_debloat_canopus_gnss_clean_mod-hybrid-os4.zip`
   - **特点**：在最稳日常版的基础上，额外换装 HyperOS 4 字体、提示音、充电动画以及全套新版图标，**同样不含耗电后台**。
3. **想要更跟手流畅（极客流畅版）**：`3.110.078_o65m_debloat_canopus_gnss_mod.zip`
   - **特点**：滑动操作时自动瞬时升频更顺滑（息屏零额外唤醒），并自带按需唤醒的调试桥。

### 刷机包后缀怎么选？（一句话记住）

- **原厂 `3.110.078` 第一次刷机** → 选 **`*_ddelta.zip`**（几 MB，最省流量，只认纯净原厂系统）。
- **以后日常升级 / 换版本** → 选 **`*_slim.zip`**（十几 MB，不丢个人数据和已装插件）。
- **从 `hybrid` 杂交版退回普通版，或救机兜底** → 选 **完整全量 `.zip`**（约 170 MB）。

<details>
<summary>展开查看全部 13 个固件变体完整对照表（含 HRV 版与个人定制版）</summary>

| 固件包名 | 预装 HRV | 精简预装 | 支持插件商店 | GPS 修复 | 说明与适用人群 |
| :--- | :---: | :---: | :---: | :---: | :--- |
| `3.110.078_o65m_hrv_debloat_canopus_gnss_clean_mod.zip` | **是（默认内置）** | 是 | 是 | 是 | **首选日常版**：最稳、续航最好、默认含低功耗 HRV |
| `3.110.078_o65m_hrv_debloat_canopus_gnss_clean_mod-hybrid-os4.zip` | **是（默认内置）** | 是 | 是 | 是 | **日常杂交版**：最稳基底（内置 HRV）+ HyperOS 4 字体/音效/图标 |
| `3.110.078_o65m_debloat_canopus_clean_mod.zip` | 否 | 是 | 是 | 否 | 日常稳定版（不含 GPS 修复） |
| `3.110.078_o65m_debloat_canopus_gnss_mod.zip` | 否 | 是 | 是 | 是 | **极客流畅版**：滑动动态升频 + 调试桥 |
| `3.110.078_o65m_hrv_debloat_canopus_gnss_mod.zip` | 是 | 是 | 是 | 是 | **全功能版**：极客版 + 内置 HRV 后台监测 |
| `3.110.078_o65m_hrv_canopus_gnss_mod.zip` | 是 | 否 | 是 | 是 | 全功能但保留全部原厂预装应用 |
| `3.110.078_o65m_hrv_debloat_canopus_mod.zip` | 是 | 是 | 是 | 否 | 极客版 + HRV（不含 GPS 修复） |
| `3.110.078_o65m_hrv_debloat_debug_mod.zip` | 是 | 是 | 否 | 否 | 只要精简、升频与 HRV，不用插件生态 |
| `3.110.078_o65m_debloat_mod.zip` | 否 | 是 | 否 | 否 | 仅精简 + 滑动升频 |
| `3.110.078_o65m_base_mod.zip` | 否 | 否 | 否 | 否 | 仅解除安装上限，其余完全原厂 |
| `...-mod-private.zip` | 是 | 是 | 是 | 是 | 作者个人定制版 |
| `...-mod-hybrid-private.zip` | 是 | 是 | 是 | 是 | 作者个人定制 + HyperOS 4 杂交版 |
| `...-mod-hybrid-dangerous.zip` | 是 | 激进精简 | 是 | 是 | **高危实验包，普通用户严禁刷入** |

</details>

## 二、最值得装的核心插件与主打功能

刷好带插件支持的固件后，用 **OronBox / AstroBox** 安装一次 **「模块商店」**（`com.canopus.store.release.*.rpk`），以后就能直接在手表上联网一键安装、更新插件（国内自动走 Cloudflare 节点，无需电脑）。

### 1. 主打高频插件（推荐优先体验）

| 插件名称 | 它能干什么（大白话） | 续航影响 |
| :--- | :--- | :--- |
| **硬件视频播放器** (`video_player v2.1.8`) | 让手表流畅播放本地 MP4、B站离线/在线视频和电视直播（支持硬件缩放省内存、拖动进度、亮屏防熄屏） | 播放时正常耗电；不看视频时几乎无感 |
| **录音机高速导出** (`rec_export v1.3.0`) | 原厂蓝牙导录音慢如蜗牛；装完它可直连安卓手机 Termux 高速导出（提速 5–8 倍，支持断点续传与失败重试） | **零待机耗电**（仅导出时运行） |
| **HyperOS 4 健康三件套** (`sleep_h4` / `pressure_h4` / `breath_h4` `v1.2.2`) | 全新圆角卡片风格的睡眠、压力、呼吸应用：直接读原厂数据不改算法，带独立桌面图标，可联动 60 帧流畅动效卡 | **零待机耗电**（打开才运行） |
| **实时液态玻璃** (`frosted_glass v1.1.1`) | 给手表带来类似 HyperOS 4 的实时毛玻璃模糊质感，并开放给桌面浮层和新版健康插件使用 | 轻度（仅亮屏生效） |
| **VelaMotion 动效引擎** (`motion_vg v0.5.1`) | 给睡眠/压力/呼吸提供 60 帧丝滑弹簧动效卡，并支持可点击交互的顶部灵动胶囊 | 轻度（默认关闭后台事件监听，按需在面板开启） |
| **通知与灵动胶囊桥** (`notify_bridge v0.1.1`) | 让普通快应用也能定时弹出顶部灵动胶囊、挂实时倒计时，并支持点胶囊直达对应页面（退出快应用依然生效） | 轻度（息屏自动挂起，无后台传感器占用） |
| **HyperOS 4 核心引擎（四合一 · 仅限 Dangerous）** (`o65m_core v1.0.0`) | **仅限 `hybrid-dangerous` 试验版测试**：将以上三项与 HRV 状态面板合并为单定时器模块；常规固件请继续使用上面独立模块，切勿混装 | 轻度（单 500 ms 亮屏定时器，仅限试验版） |
| **CPU 频率控制** (`cpu_freq v1.3.1`) | 在手表上直接切换省电 / 均衡 / 流畅档位（注意：`333 MHz` 档仅建议关闭 eSIM 时使用） | 极低（息屏自动挂起） |

> **续航小贴士**：插件并非装得越多越好。上面标为「零待机耗电」的插件可以放心全装；如果近期追求最长待机，建议只装自己真正每天会用的 3–5 个核心插件。

<details>
<summary>展开查看次要 / 极客实验插件（滚动条增强、GPU 演示、外部资源加载器）</summary>

| 插件名称 | 用途说明 | 安装建议 |
| :--- | :--- | :--- |
| **原生滚动条增强** (`scrollbar v7.0.1`) | 强行显示系统隐藏的列表滚动条 | 亮屏期需要周期扫描界面，**追求续航或流畅度不建议常驻安装** |
| **GPU 矢量演示** (`vglite_demo v1.0.3`) | 测试手表硬件图形芯片的 30 帧矢量动画演示 | 仅用于体验测试，不占后台，随时可卸 |
| **外部资源加载器** (`ext_res v1.0.3`) | 仅配合 `hybrid-dangerous` 实验包自动下载外置呼吸动画资源 | 普通固件无需安装 |

</details>

## 三、录音机高速导出 & 手机传视频（免电脑）

装好 **`rec_export v1.3.0`** 后，只需在安卓手机装一个 F-Droid 版 Termux，运行单文件接收脚本 [`rec_export_server/rec_server.py`](../rec_export_server/rec_server.py)：

- **导录音**：手表默认直连手机本机地址（户外没 Wi-Fi 也能导），录音自动存进手机 **「下载 → WatchRecordings」**，传完的文件下次秒跳过。
- **传视频**：把 `.mp4` 放进手机 **「下载 → WatchVideos」**，手表视频播放器就能直接高速点播、随意拖进度条。
- 电脑用户（Windows / macOS / Linux）直接运行 `python3 rec_server.py` 即可。完整图文步骤见 [保姆级教程](../rec_export_server/README.md)。

## 四、防变砖安全模式与常见问题

- **开机前 30 秒插件还没出现？** 这是正常的错峰保护机制——开机先让原厂系统稳稳启动，第 45 秒左右插件服务才陆续就绪。
- **装错插件导致重启怎么办？** 放心不会变砖。只要 90 秒内连续异常重启 2 次，第 3 次开机会自动触发**安全模式**，跳过全部第三方插件直接进纯净原厂系统，你可以从容卸载问题插件。
- **刷了新版固件会自动清理旧残留**：每次通过 `slim` / `ddelta` / 全量包升级后，首次开机会自动比对版本并清理旧的热覆盖残留，同时完整保留你已安装的插件与个人数据。
- **不想要 HRV 了怎么彻底关掉？** 直接刷一个不含 `_hrv_` 的常规 **`*_slim.zip`** 增量包（不丢数据）最干净；或者先在「HRV监测」里把自动采集切为「关闭」。

<details>
<summary>展开查看进阶内容：HRV 趋势看板（Docker 部署）、数据导出与调试桥紧急开关</summary>

### 1. HRV 电脑 / NAS 趋势看板与开放数据导出

如果你刷了 `_hrv_` 版固件，可以用 Docker 一键启动趋势看板（支持查看睡眠恢复趋势、自动过滤松动异常数据，并一键导出至 **Intervals.icu / Apple Health / Android Health Connect / CSV / JSON**）：

```bash
mkdir -p hrv-server/exports && cd hrv-server
curl -fsSLO https://raw.githubusercontent.com/xxvinciaxx/RedmiWatch5-ReserchNote/main/deploy/hrv-server/docker-compose.yml
docker compose up -d
```

打开 `http://<服务器IP>:8766` 即可使用；手表端在 **「HRV监测 → 历史 → 导出」** 填入局域网 IP 即可增量同步。离线直转手表导出的 `hrv_history.jsonl` 可运行：

```bash
python3 scripts/hrv_open_export.py --input hrv_history.jsonl --format intervals --output wellness.csv
```

> macOS / Windows Docker Desktop 用户请注释 `docker-compose.yml` 中的 `network_mode: host`，并取消注释 `ports: ["8765:8765", "8766:8766"]`。

### 2. 单组件紧急开关（仅限已开启调试桥的高级用户）

在调试终端执行 `echo 1 > /data/<文件名>` 并重启，即可单独停用对应组件：

- `/data/no_canopus`：停用 Canopus 插件框架
- `/data/no_canopus_store`：停用模块商店桥接
- `/data/no_uiboost`：停用滑动动态升频
- `/data/no_hrv`：停用 HRV 后台采集
- `/data/no_frosted_sys`：关闭液态玻璃的系统浮层拦截
- `/data/no_motion_events`：关闭 VelaMotion 的充电/高心率灵动药丸监听

</details>
