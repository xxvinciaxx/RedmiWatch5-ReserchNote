# REDMI Watch 5 eSIM (`o65m`) 普通用户指南

> 这份指南专门写给**日常使用和刷机的表友**：尽量不讲晦涩代码术语，只讲**选哪个包、装完能干嘛、哪些插件省电好用、出问题怎么一键恢复**。如果你是开发者，请直接看 [开发者文档](DEVELOPER_GUIDE.md)。

> **刷机前必看**：所有固件和插件**仅适用于 REDMI Watch 5 eSIM（`3.110.078`）**，蓝牙版或其他型号切勿刷入。`*_lab.zip` 属于作者个人高危实验包，主力手表千万不要刷。

## 一、30 秒选对适合你的固件

直接去 [在线下载页 (`/releases/`)](https://canopus-store-o65m.pages.dev/releases/)（国内直连）或 [GitHub Releases](https://github.com/xxvinciaxx/RedmiWatch5-ReserchNote/releases/latest) 下载。全线已收口为 **3 款 HyperOS 4 杂交固件**，**全部默认内置**：全套 HyperOS 4 视听与原生 App 资源、低功耗 HRV 后台与快应用、完整 GPS/GNSS 修复、Canopus 模块商店与精简预装（不再区分纯 OS 3 / 非 HRV / 无 GNSS 变体）：

| 固件全量包（首次刷入） | 同档增量包（需核对资源基线） | 核心特性 | 适用人群 |
| :--- | :--- | :--- | :--- |
| `3.110.078_o65m_os4.zip` | `3.110.078_o65m_os4_code_slim.zip` | 100% 原厂调频、无调试后门，eSIM 与续航最稳 | **日常首选（推荐 90% 用户）** |
| `3.110.078_o65m_os4_private.zip` | `3.110.078_o65m_os4_private_code_slim.zip` | 息屏零唤醒 `ui_boost` 500MHz 动态升频 + 按需唤醒调试桥 + 骑行心率广播 | **极客 / 开发者定制版** |
| `3.110.078_o65m_os4_lab.zip` | `3.110.078_o65m_os4_lab_code_slim.zip` | 8ms 触控轮询、255KB 字体缓存、激进遥测裁剪、内置精简 OS 4 `breath.res`（~3 MB）与 829 枚零解压热图标（无需 `ext_res`） | **⚠️ 高危实验版（仅作者自测，主力表勿刷）** |

### 全量包 vs Code Slim 热更包怎么选？（一句话记住）

- **首次从原厂 `3.110.078` 或旧版 OS 3 刷入（或救机兜底）** → 选 **完整全量 `.zip`**（约 170 MB，包含全部 HyperOS 4 资源分区）。
- **同档升级**前先看下载页或 Release 的资源基线。`*_code_slim.zip` 小于 25 MiB。标明「含资源差分」时，手表需已有标注版本、相同档位的完整资源。标明「仅代码」时，安装后沿用手表现有资源。
- **切换档位、跳版、资源差分超限或无法确认当前资源**时，请选目标档位的全量包。差分会逐块写入，不能保证版本不匹配时所有资源都保持原样。
- **从 v1.6.0 起只装过 Slim 的用户**请留意，v1.6.1 的三档增量包均未包含新版资源，v1.6.2 的增量包也未补发。要补齐新版动画，请使用同档全量包。

商店替换旧插件时，如果提示重启生效，请重启后再确认状态。新版通知桥随 `o65m_core` 1.3.1 提供。使用新版 SDK 的快应用会按顺序发送通知，亮屏时可能需要等待一个扫描周期。

## 二、最值得装的核心插件与主打功能

刷好带插件支持的固件后，用 **OronBox / AstroBox** 安装一次 **「模块商店」**（`com.canopus.store.release.*.rpk`），以后就能直接在手表上联网一键安装、更新插件（国内自动走 Cloudflare 节点，无需电脑）。

### 1. 主打高频插件（推荐优先体验）

| 插件名称 | 它能干什么（大白话） | 续航影响 |
| :--- | :--- | :--- |
| **硬件视频播放器** (`video_player v2.1.8`) | 让手表流畅播放本地 MP4、B站离线/在线视频和电视直播（支持硬件缩放省内存、拖动进度、亮屏防熄屏） | 播放时正常耗电；不看视频时几乎无感 |
| **录音机高速导出** (`rec_export v1.3.0`) | 原厂蓝牙导录音慢如蜗牛；装完它可直连安卓手机 Termux 高速导出（提速 5–8 倍，支持断点续传与失败重试） | **零待机耗电**（仅导出时运行） |
| **HyperOS 4 健康三件套** (`sleep_h4` / `pressure_h4` / `breath_h4` `v1.2.2`) | 全新圆角卡片风格的睡眠、压力、呼吸应用：直接读原厂数据不改算法，带独立桌面图标，可联动 60 帧流畅动效卡 | **零待机耗电**（打开才运行） |
| **HyperOS 4 核心引擎（四合一）** (`o65m_core v1.3.1`) | **推荐首选（原独立液态玻璃与动效引擎已下架）**：集齐实时液态玻璃、60 帧灵动胶囊动效、快应用定时/倒计时通知桥与内置 HRV 状态面板；商店安装时自动卸载清理旧版 `frosted_glass` / `motion_vg`，直接点装即可 | 轻度（单 500 ms 亮屏定时器统一调度，息屏零唤醒，系统事件默认关闭） |
| **CPU 频率控制** (`cpu_freq v1.3.1`) | 在手表上直接切换省电 / 均衡 / 流畅档位（注意：`333 MHz` 档仅建议关闭 eSIM 时使用） | 极低（息屏自动挂起） |

> **续航小贴士**：插件并非装得越多越好。上面标为「零待机耗电」的插件可以放心全装；如果近期追求最长待机，建议只装自己真正每天会用的 3–5 个核心插件。

<details>
<summary>展开查看次要 / 极客实验插件（滚动条增强、外部资源加载器）</summary>

| 插件名称 | 用途说明 | 安装建议 |
| :--- | :--- | :--- |
| **原生滚动条增强** (`scrollbar v7.0.1`) | 强行显示系统隐藏的列表滚动条 | 亮屏期需要周期扫描界面，**追求续航或流畅度不建议常驻安装** |
| **外部资源加载器** (`ext_res v1.0.3`) | 仅旧版 `os4_lab` 外置 `breath.res` 兼容用途；新版已直接内置 OS 4 精简呼吸资源，无需再装 | 普通固件无需安装 |

</details>

## 三、录音机高速导出 & 手机传视频（免电脑）

装好 **`rec_export v1.3.0`** 后，只需在安卓手机装一个 F-Droid 版 Termux，运行单文件接收脚本 [`rec_export_server/rec_server.py`](../rec_export_server/rec_server.py)：

- **导录音**：手表默认直连手机本机地址（户外没 Wi-Fi 也能导），录音自动存进手机 **「下载 → WatchRecordings」**，传完的文件下次秒跳过。
- **传视频**：把 `.mp4` 放进手机 **「下载 → WatchVideos」**，手表视频播放器就能直接高速点播、随意拖进度条。
- 电脑用户（Windows / macOS / Linux）直接运行 `python3 rec_server.py` 即可。完整图文步骤见 [保姆级教程](../rec_export_server/README.md)。

## 四、防变砖安全模式与常见问题

- **开机前 30 秒插件还没出现？** 这是正常的错峰保护机制——开机先让原厂系统稳稳启动，第 45 秒左右插件服务才陆续就绪。
- **装错插件导致重启怎么办？** 放心不会变砖。只要 90 秒内连续异常重启 2 次，第 3 次开机会自动触发**安全模式**，跳过全部第三方插件直接进纯净原厂系统，你可以从容卸载问题插件。
- **刷了新版固件会自动清理旧残留**：每次通过 `*_code_slim.zip` 或全量包升级后，首次开机会自动比对版本并清理旧的热覆盖残留，同时完整保留你已安装的插件与个人数据。
- **不想要 HRV 后台采集怎么关掉？** 打开手表 **「HRV监测」** 把自动采集切为「关闭」即可；极客版也可通过调试桥创建 `/data/no_hrv` 并重启彻底跳过后台守护进程。

<details>
<summary>展开查看进阶内容：HRV 趋势看板（Docker 部署）、数据导出与调试桥紧急开关</summary>

### 1. HRV 电脑 / NAS 趋势看板与开放数据导出

全线固件均已内置 HRV 后台，你可以用 Docker 一键启动趋势看板（支持查看睡眠恢复趋势、自动过滤松动异常数据，并一键导出至 **Intervals.icu / Apple Health / Android Health Connect / CSV / JSON**）：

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
