# REDMI Watch 5 eSIM 录音高速导出 & 明文 HTTP 视频中转专区（零基础保姆级教程）

> **一句话总结**：原厂手表录音导出走蓝牙小包（`~20 KB/s`）非常慢；升级 **`rec_export v1.2.1+`** 后，改走手表自带的 **蓝牙网络通道（`bt-net`）明文 HTTP 满速直推**（解除旧版 `120 KB/s` 人为限速、跳过 `Expect: 100-continue` 握手停顿并将多文件轮询间隔压缩到 `200 ms`），**不需要电脑、不需要 Docker**，在安卓手机 **Termux** 里运行单文件 `rec_server.py`，即可同时搞定 **录音高速导出**、**本地视频免 TLS 传给手表（支持 Range 断点/拖进度）** 与 **手机端 HTTPS 代理卸载（替手表省掉 TLS 加密开销）**！

---

## 一、三种导出方式怎么选？

| 导出方式 | 实测速度 | 导出 10 分钟录音（约 1.2 MB） | 需要电脑 / Docker？ | 户外没 Wi-Fi 能用吗？ | 推荐指数 |
| :--- | :---: | :---: | :---: | :---: | :---: |
| **方案 1：安卓手机 Termux 直收（最推荐）** | **bt-net 满速（无人工限速）** | **约 8–10 秒** | 不需要 | **可以（纯离线直连）** | ⭐⭐⭐⭐⭐ |
| **方案 2：Windows / macOS 电脑直收** | **bt-net 满速（无人工限速）** | **约 8–10 秒** | 仅需 Python（无需 Docker） | 需手机与电脑在同一 Wi-Fi | ⭐⭐⭐⭐ |
| **方案 3：AstroBox / OronBox 蓝牙插件（兼容保底）** | ~20 KB/s | 约 60–90 秒 | 不需要 | 可以 | ⭐⭐⭐ |

> **为什么手机 Termux 连户外没网都能用，还能省掉 TLS 开销？**
> 小米手表连接手机蓝牙后，系统会自动建立一条蓝牙底层已加密的虚拟网络隧道（`bt-net`）。手表访问 `http://127.0.0.1:8768` 时，流量会直接穿透到**你手里这台手机的 `8768` 端口**，不经过外网也不消耗手机流量；同时因为手表到手机这一段走纯明文 HTTP，手表 Cortex-M55 彻底免去了重复的 TLS 握手与加解密负担，`rec_export v1.2.1+` 默认地址就是 `http://127.0.0.1:8768`，**连 IP 都不用填**！

---

## 二、前置准备（手表端，只需做一次）

1. **确认固件**：手表已刷入本仓库任意带 `canopus` 的固件（例如推荐日常版 `3.110.078_o65m_debloat_canopus_gnss_clean_mod.zip`）。
2. **安装 / 更新模块**：
   - 打开手表里的 **「模块商店」**（`Canopus Store`）→ 点击 **「刷新」**；
   - 找到 **「录音机导出服务（`rec_export`）」**，确认版本为 **`v1.2.1` 或更高**，点击安装/更新。
3. **确认入口**：安装完成后，打开手表应用列表中的 **Canopus Manager**，应该能看到 **「录音导出」** 页面。

---

## 三、方案 1：安卓手机 Termux 高速直收（最推荐，零基础照抄）

只需跟着下面 5 步复制粘贴，**全过程大约 3 分钟**，以后每次启动只需要输入 1 个词！

### 第 1 步：安装 Termux（务必从 F-Droid 下载）

> [!IMPORTANT]
> **千万不要从 Google Play 商店下载 Termux**（Google Play 上的旧版早已停止维护，会导致无法安装 Python）。

1. 用手机浏览器打开 F-Droid 官网下载页：[https://f-droid.org/zh_Hans/packages/com.termux/](https://f-droid.org/zh_Hans/packages/com.termux/)
2. 页面往下滑，找到最新版本下面的 **「下载 APK」** 并安装到手机。

### 第 2 步：给 Termux 授权访问手机「下载」文件夹

1. 打开刚装好的 **Termux**（会看到一个黑色命令行窗口）。
2. 复制下面这行命令，在 Termux 黑色空白处**长按 → Paste（粘贴）→ 按键盘回车**：

```bash
termux-setup-storage
```

3. 手机会弹出「是否允许 Termux 访问文件和媒体？」的提示，点击 **「允许」**。
   > 授权后，收到的所有录音都会自动存到手机自带文件管理器的 **`Download/WatchRecordings`** 文件夹；把想传给手表的 `.mp4` 视频放进 **`Download/WatchVideos`** 就能直接被手表高速明文拉取！

### 第 3 步：一键安装 Python 并下载服务端脚本（仅首次需要）

复制下面**一整行**命令，粘贴进 Termux 并回车（期间如果提示 `[Y/n]` 或询问是否保留配置，直接按回车即可）：

```bash
pkg update -y && pkg install -y python curl && curl -fsSL https://raw.githubusercontent.com/xxvinciaxx/RedmiWatch5-ReserchNote/main/rec_export_server/rec_server.py -o ~/rec_server.py
```

*(如果国内访问 GitHub Raw 较慢，也可以直接从电脑把本仓库的 `rec_export_server/rec_server.py` 发到手机的 `Download` 文件夹，然后在 Termux 里运行 `cp ~/storage/downloads/rec_server.py ~/rec_server.py` 即可。)*

*(可选快捷方式)* 再粘贴下面这行回车，以后每次启动只要敲 3 个字母 `rec` 就行：

```bash
echo "alias rec='python ~/rec_server.py'" >> ~/.bashrc && source ~/.bashrc
```

### 第 4 步：启动手机中转服务

在 Termux 里输入并回车：

```bash
python ~/rec_server.py
```

看到类似下面这样的提示，就说明手机已经准备好接收录音并提供明文视频服务了：

```text
============================================================
  REDMI Watch 5 eSIM 明文 HTTP 录音/视频高速中转站 (零依赖 Python)
============================================================
  录音保存目录 : /data/data/com.termux/files/home/storage/downloads/WatchRecordings
  视频共享目录 : /data/data/com.termux/files/home/storage/downloads/WatchVideos
  监听端口     : 0.0.0.0:8768
  手机 Termux 本机地址 : http://127.0.0.1:8768  (手表默认即为此地址！)
  视频列表 JSON        : http://127.0.0.1:8768/videos.json
  TLS 卸载中转 (/proxy): 仅允许本机/Termux bt-net (127.0.0.1)
  按 Ctrl+C 停止服务
============================================================
```

> **小提示**：保持 Termux 在前台或后台运行（建议下拉手机通知栏，点一下 Termux 通知里的 **`Acquire wakelock`** 防止手机息屏杀后台）。

### 第 5 步：在手表上一键导出！

1. 确保手表已正常通过蓝牙连接手机（小米运动健康 / 蓝牙网络保持连接）。
2. 在手表上打开 **Canopus Manager → 录音导出**。
3. 你会看到本地录音数量和总大小，以及默认接收地址 `http://127.0.0.1:8768`。
4. 点击 **「一键高速导出全部录音」**！
   - 手表会在后台以低优先级（防卡顿）满速逐个推送，屏幕上会实时显示 `高速推送中 1/5: ...`；
   - 同时手机 Termux 窗口里会一行行打印 `[OK] 已接收 xxx.opus (速度 xxx.x KB/s)`。
5. 等手表显示 **「导出完成 · 成功 X/X」**，就全部导完了！

### 第 6 步：试听、分享与管理导出的录音

你有 **两种** 最简单的方式听刚刚导出的录音：

- **方式 A（手机浏览器直接试听）**：趁着 Termux 还没关，打开手机浏览器，地址栏输入 **`http://127.0.0.1:8768`**，就能看到一个干净的网页，上半部分是已收到的录音列表，下半部分是 `WatchVideos` 视频直链列表，点播放键即可试听或复制视频地址！
- **方式 B（手机文件管理器查看/发微信）**：打开手机自带的 **「文件管理」→「内部存储」→「Download」→「WatchRecordings」**，里面就是全部 `.opus` 录音文件，可以直接分享到微信、QQ 或网盘。

---

## 四、进阶提速：明文 HTTP 视频托管与 HTTPS TLS 卸载（配合 `video_player`）

同一个 `rec_server.py` 无需任何额外配置，启动后即自动开启两项针对手表视频下载/播放的明文提速能力：

### 1. 本地视频明文直传 / 边下边播（`/videos/<文件名>`）
- 将准备好的 H.264/AAC `.mp4`（或 `.m4v` / `.mov` / `.ts` / `.m3u8`）放进 **`Download/WatchVideos`**（电脑端为当前目录下的 `./WatchVideos/`）。
- 手表端可直接通过明文 HTTP 拉取或在线播放，内置完整的 **`Accept-Ranges: bytes` / `206 Partial Content`** 支持（支持断点续传与拖动进度）：
  - 视频列表 JSON：`http://127.0.0.1:8768/videos.json`
  - 单文件直链：`http://127.0.0.1:8768/videos/demo.mp4`
- 相比走公网 HTTPS，既免去了手表的 TLS 握手与加密算力消耗，也能直接跑满 `bt-net` 带宽。

### 2. 公网 HTTPS 视频流 TLS 卸载代理（`/proxy?url=<完整URL>`）
- 当手表需要拉取公网 HTTPS 视频流（例如 B 站或网盘直链）时，可把原地址交给手机 Termux 的 `/proxy` 接口，由手机完成 HTTPS/TLS 握手与解密，再通过 `bt-net` 以明文 HTTP 流式转发给手表（自动透传 `Range` / `Referer` / `User-Agent`）：
  ```text
  http://127.0.0.1:8768/proxy?url=https%3A%2F%2Fexample.com%2Fvideo.mp4
  ```
- **默认安全策略**：`/proxy` 默认**仅允许本机回环（`127.0.0.1` / `::1`，即手机 Termux `bt-net` 直连）访问**，防止被局域网内其他设备滥用。如果需要在电脑端对局域网内手表开放 `/proxy`，启动时显式加上 `--allow-lan-proxy` 即可。

---

## 五、方案 2：Windows / macOS / Linux 电脑高速接收（无需 Docker）

如果你更习惯把录音直接存到电脑硬盘里，也不需要装 Docker，只要电脑有 **Python 3** 就能跑。

### 1. 准备脚本与 Python

- **macOS / Linux**：系统一般已自带 `python3`（可在终端输入 `python3 --version` 确认）。
- **Windows**：前往 [python.org/downloads](https://www.python.org/downloads/) 下载安装 Python 3（安装界面**务必勾选底部的 `Add Python to PATH`**）。
- 下载本仓库里的 `rec_export_server/rec_server.py` 到电脑任意文件夹。

### 2. 在电脑启动服务端

打开终端（Windows 打开「命令提示符」或 PowerShell），进入脚本所在目录并运行：

```bash
# macOS / Linux
python3 rec_server.py

# Windows
python rec_server.py

# 如需向局域网内的手表同时开放 HTTPS TLS 卸载 (/proxy)
python3 rec_server.py --allow-lan-proxy
```

> **Windows 重要提示**：首次运行时 Windows 防火墙会弹出提示，请勾选 **「专用网络」** 并点击 **「允许访问」**，否则手表连不上电脑的 `8768` 端口。

启动后，终端会打印出电脑的局域网地址，例如：`http://192.168.1.50:8768`。

### 3. 将手表的接收地址改为电脑 IP

确保**连接手表的手机和电脑连在同一个 Wi-Fi 下**，然后通过以下任意方式把手表地址设为电脑地址：

- **方式 A（最简单，推荐，无需调试桥 — 直接在手表上改 IP，`v1.2.2+`）**：
  1. 在手表打开 **Canopus Manager → 录音导出 → 「修改电脑接收 IP」**；
  2. 点击 **「切换常用网段」** 快速切到电脑所在的网段（支持 `192.168.1.x` / `192.168.0.x` / `192.168.31.x` / `192.168.50.x` / `10.0.0.x`）；
  3. 用 **`+100` / `+10` / `+1` / `-1` / `-10` / `归零`** 调整第 4 段主机号（如需改前 3 段可点 **「切换修改第 1-4 段」**）；
  4. 点击 **「保存并使用此电脑 IP」**，配置会自动持久保存，之后再点 **「一键高速导出全部录音」** 即可。
- **方式 B（通过 AstroBox / OronBox / CanopusConnect 发送指令）**：向 `rec_export` 发送文本命令：
  ```text
  SET_URL http://192.168.1.50:8768
  ```
- **方式 C（如果装了调试桥，直接写入配置文件）**：
  ```sh
  echo -n "http://192.168.1.50:8768" > /data/canopus/m.rec_export/server_url.txt
  ```

改好后，在手表 **Canopus Manager → 录音导出** 点击 **「一键高速导出全部录音」**，录音就会直接飞进电脑当前目录下的 `WatchRecordings/` 文件夹，电脑浏览器打开 `http://127.0.0.1:8768` 即可直接试听。

*(以后想改回手机 Termux 接收？在手表「录音导出」页面点一下 **「恢复默认 Termux 地址」** 即可一键重置为 `http://127.0.0.1:8768`！)*

---

## 六、方案 3：兼容保底（AstroBox / OronBox 蓝牙 L2 导出）

如果你只有一两条几十秒的短录音，不想装 Termux 也不想开电脑，`rec_export v1.2.1` **100% 向下兼容** 原来的 CanopusConnect BLE L2（通道 `0x43`）协议，依然可以直接使用手机端 AstroBox / OronBox 插件慢速（`~20 KB/s`）拉取或删除录音，无需任何额外配置。

---

## 七、常见问题排查（FAQ）

### Q1：手表点「一键高速导出全部录音」后提示「部分失败」怎么办？
按顺序检查这 3 件事，99% 的问题都能解决：
1. **手机 Termux 还在运行吗？** 切回 Termux 看看是不是被手机系统杀后台了，或是不是忘了运行 `python ~/rec_server.py`。
2. **手表蓝牙网络（`bt-net`）通吗？** 试着打开手表「模块商店」点一下刷新，如果商店也刷不出来，说明手机蓝牙网络共享没连通，重连一下手表蓝牙（或打开小米运动健康）再试。
3. **如果是电脑接收**：检查电脑和手机是否在**同一个 Wi-Fi**，以及 **Windows 防火墙**有没有放行 Python 的 `8768` 端口。

### Q2：解除 `120 KB/s` 限速后，导出过程中手表会卡死吗？
不会。`rec_export v1.2.1` 依然把后台上传任务的 NuttX 调度优先级保持在 `60`（低于表盘与系统 UI），且导出过程仅为只读 Flash I/O（不占用 LittleFS 写锁），导出期间手表依然可以正常滑动、亮息屏；单文件超时设为 5 分钟（`300s`），超长录音也能稳稳传完。

### Q3：为什么 `.opus` 录音在手机自带播放器里打不开，或者想转成 MP3 怎么办？
手表原厂录音机录制的是标准 **16 kHz 单声道 Ogg Opus（`.opus`）** 无加密音频：
- **直接播放**：在浏览器打开 `http://127.0.0.1:8768` 可直接播放；手机端推荐使用免费开源的 **VLC** 或 **MX Player**，电脑端用 **VLC / PotPlayer / Chrome 浏览器** 都能直接拖进去播放。
- **在 Termux 一键批量转成 MP3**（可选）：
  ```bash
  pkg install -y ffmpeg
  cd ~/storage/downloads/WatchRecordings
  for f in *.opus; do ffmpeg -i "$f" -b:a 64k "${f%.opus}.mp3"; done
  ```

### Q4：可以自定义保存路径、视频目录或端口号吗？
可以！运行脚本时加上参数即可：
```bash
python3 rec_server.py --port 9000 --dir /path/to/recordings --video-dir /path/to/videos
```
如果改了端口号，记得把手表端的接收地址也同步改成对应端口（例如 `http://127.0.0.1:9000`）。

### Q5：导出完成后会自动删除手表上的原录音吗？
**不会**，高速导出是纯只读上传，绝不会擅自删除手表上的原录音。确认手机/电脑都收齐并能正常播放后，可以在手表原厂「录音机」App 里手动清理，释放手表存储空间。
