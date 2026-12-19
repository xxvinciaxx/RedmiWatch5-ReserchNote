# video_player v2.1.7 — 快应用硬解视频播放能力（o65m 3.110.078）

`video_player.ko` 是面向小米 Vela 快应用的**原生硬件视频播放服务**（Hantro x170 VPU + VG-Lite 2D GPU + `/dev/audio/pcm0p` 音画同步 + 动态 MPU Non-Cacheable VPU 堆）。快应用无需修改固件、无需 `.wasm` 桥接，通过 `@system.file` 即可零拷贝调起全屏或指定区域 `(x, y, w, h)` 的本地文件或网络码流硬解播放。

## 工作机制
- `video_player.ko` 激活后以 150 ms 间隔监听当前调用方目录的 `vp_cmd.json`（每 450 ms 自动发现 `/data/quickapp/files/<包名>/vp_cmd.json` 及全局 `/data/canopus/vp_cmd.json`）。
- 收到指令后立即消费（`unlink`）执行，并以原子方式（`vp_status.tmp` → `rename`）把状态写回调用方同目录的 `vp_status.json`。
- 自动解析快应用沙箱路径与网络流 URL（最长支持 **1536 字节**，完整容纳 B 站等 CDN 签名长链接；全静态 `.bss` 缓冲，不占 LVGL 定时器栈）：
  - `internal://files/xxx.mp4` → `/data/quickapp/files/<包名>/xxx.mp4`
  - `internal://cache/xxx.mp4` → `/data/quickapp/cache/<包名>/xxx.mp4`
  - `/data/...` 本地绝对路径（禁止 `..`）
  - `http://` / `https://` / `rtsp://` / `rtmp://` 网络流直传（自动跳过本地文件大小探测与 MP4 时长解析；v2.1.0 通过固件原生 `lvx_video_set_src_opt` 注入 `Referer` / `User-Agent` / `Cookie` / `headers` 与 HTTP 断线重连，适用于 B 站 MP4 流、HLS `.m3u8`、IPTV 等防盗链网络流）。
- **全屏触控穿透（`hud: 0, touch_pass: 1`）**：同时清除外层 `overlay` 与内部 `lvx_video` 控件的 `CLICKABLE` / `SCROLLABLE` 标志，所有滑动与点击事件直接透传给底层的快应用页面（如全屏手势换台、亮度、音量控制）。

## IPC 指令协议（`vp_cmd.json`）

| `cmd` | 参数 | 说明 |
| --- | --- | --- |
| `ping` | `seq` | 服务探活与刷新 `ttl_sec` 心跳租约，立即返回 `vp_status.json` |
| `play` | `seq`, `path`, 可选 `x`, `y`, `w`, `h`, `hud`, `loop`, `volume`, `touch_pass`, `ttl_sec`, `duration`, `referer`, `user_agent`, `cookie`, `headers`, `reconnect`, `options` | 启动本地文件或网络流硬解播放（默认全屏 `0,0,432,514`；`http/https` 默认开启 `reconnect=1` 与 5s `rw_timeout`；路径或选项超限时返回 `err=-13`/`-14` 而非静默截断） |
| `pause` / `resume` | `seq` | 暂停 / 恢复播放 |
| `seek` | `seq`, `sec`（绝对秒）或 `delta`（相对秒） | 跳转进度（本地文件 / 点播流） |
| `volume` | `seq`, `value`（0..100） | 调节 `VolMedia2` 音量 |
| `rect` | `seq`, `x`, `y`, `w`, `h` | 播放中动态移动/缩放浮层，无需重启 VPU |
| `hud` | `seq`, `visible`（0/1） | 显示或隐藏内置 HUD |
| `toast` | `seq`, `text`（最长 95 字节）, 可选 `ms`（400..8000，默认 1600） | 在全屏硬解画面最顶层弹出非阻塞半透明药丸提示（频道名、亮度%、音量% 等），到期自动隐藏 |
| `stop` | `seq` | 优雅退出（`PAUSE` → flush → `STOP` → 延迟 1500 ms 恢复 MPU） |

## 状态回传（`vp_status.json`）
```json
{"service":"video_player","version":"2.1.7","seq":1,"state":"playing","pos":12,"dur":60,"vol":80,"loop":0,"x":0,"y":0,"w":432,"h":514,"err":0,"msg":"ok"}
```
`state` 取值：`idle` | `loading` | `playing` | `paused` | `eof` | `exiting` | `error`（直播网络流的 `dur` 为 `0`）。

## 快应用接入
直接复制 `quickapp_sdk/vp_client.js` 到你的快应用工程 `src/common/vp_client.js`（完整实战参考仓库根目录 `iptv_quickapp/`）：

```js
import VideoCapability from '../common/vp_client.js'

// 1. 初始化并探活
this.vp = new VideoCapability()
this.vp.probe().then(st => { console.log('service online:', !!st) })

// 2. 全屏托管播放（自带 HUD + 退出按钮）
this.vp.play({ path: 'internal://files/demo.mp4', hud: 1, ttlSec: 15 })

// 3. 页面内嵌区域播放（自定义控制条，开启 10s 心跳防僵尸浮层）
this.vp.play({
  path: 'internal://files/demo.mp4',
  x: 16, y: 80, w: 400, h: 225,
  hud: 0, loop: 0, volume: 80, ttlSec: 10
})

// 4. 全屏 IPTV / HLS 网络流 + 触控穿透给快应用手势层 + 顶层 Toast 提示
this.vp.play({
  path: 'http://192.168.1.100:8080/live/cctv1.m3u8',
  x: 0, y: 0, w: 432, h: 514,
  hud: 0, touchPass: 1, loop: 0, volume: 75, ttlSec: 20
})
this.vp.toast('1/12 CCTV-1', 2000)

this.vp.startPolling(st => { /* 更新快应用状态与进度 */ })

// 5. 生命周期必须释放
onBackPress() { this.vp.destroy(); return false }
onHide() { this.vp.destroy() }
onDestroy() { this.vp.destroy() }
```

## B 站 / 防盗链 HTTPS 流与码流规范（v2.1.7）
`o65m` 固件仅内置 **H.264 硬解（`h264_mcvdec`）+ AAC（`libfdk_aac`）** 且 `Video0` 为单输入管线，因此 B 站 `playurl` 推荐使用 **`fnval=1&platform=html5` 单文件 MP4（`qn=16` 360P，`640×360`）**，并传入 `outputWidth: 432, outputHeight: 240` 让 Hantro PP 硬件纯下采样（同时节省约 55% PP 缓冲内存）：

```js
this.vp.play({
  path: bilibiliDurlMp4Url, // 最长 1535 字节
  referer: 'https://www.bilibili.com/',
  userAgent: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36',
  // cookie: 'SESSDATA=...', // 可选
  outputWidth: 432, outputHeight: 240, // 640x360 必传，避免命中默认 480x480 混合缩放报错
  // extBufNum: 2, // 可选：内存紧张时可降为 1~2（默认 3）
  x: 0, y: 0, w: 432, h: 514,
  hud: 0, touchPass: 1, volume: 75, ttlSec: 20
})
```

## 码流规范与稳定性注意事项（v2.1.7）
- **升级生效**：通过商店或 `canopus-push` 升级模块后**必须重启一次手表**，Supervisor 才会加载新版 ELF（可通过 `vp_status.json` 的 `version` 核对）。
- **二次起播与切集防卡死（`v2.1.5+`）**：在 `close_video_overlay()` 后增加 `600 ms` 冷却窗口待 `mediad` 释放旧 `Video0` 管线再自动拉起下一条 `play`，并直接校验硬件 MPU R15 寄存器防休眠唤醒后二次播放失效；同时扩容 `.bss` 缓冲区（URL `1536 B` / AVOptions `2048 B` / IPC `4096 B`）、支持点播 `duration` 参数，并在 `vp_client.js` 中加入 `280 ms` 串行发送队列与时间戳 `seq` 防指令覆写。
- **亮屏锁与息屏修复（`v2.1.4+`）**：修正 `screen_turn_on`（`0x60F0BB01`, `source=26`）与 `wakelock_create(6u, "vp_svc")`（`0x60F0498D`）调用，避免泄漏 `g_screen.refcount` 导致退出播放后持续常亮及遮盖息屏失效；暂停（`pause`）或播完（`eof`）时自动释放亮屏锁，恢复/重播时再重新获取。
- **网络探测防 OOM（`v2.1.3+`）**：所有网络流自动注入 `probesize=262144`、`analyzeduration=1000000`，避免 `mediad` 默认 5 MB 探测缓冲与 `vpu5m` 叠加触发 OOM panic。
- **Hantro PP 硬件缩放与 360P（`640×360`）直播**：`h264_mcvdec` 默认输出 `480×480`，而 Hantro PP 禁止一轴放大另一轴缩小（导致默认配置下 `640×360` / `432×512` 报 `Failed to setup the PP`）。`v2.1.7+` 已在本地与网络流同时放开 `options` 并新增 `outputWidth`（`32–640`）、`outputHeight`（`32–480`）、`extBufNum`（`0–16`）：播 B 站 360P（`640×360`）传 `outputWidth: 432, outputHeight: 240`（纯硬件下采样并节省 55% PP 缓冲），播竖屏 `432×512` 传 `outputWidth: 432, outputHeight: 480`；编码 H.264 Baseline/Main（8-bit `yuv420p`）+ AAC-LC（44.1/48 kHz），`bt-net` 在线流总码率控制在 **`300–600 kbps`**，本地 MP4 加 `-movflags +faststart`。
- **HTTPS 客户端推荐架构**：B 站等 HTTPS 站点除直接喂 `fnval=1&qn=16`（360P 单文件 MP4）外，更推荐（1）用固件内置 `curl`（`--limit-rate 100k`）先缓存到 `internal://cache/` 再本地零 TLS 播放，或（2）经手机 Termux `rec_server.py /proxy` 完成 TLS 卸载后走明文 `bt-net` 流式硬解。更多细节见 [`docs/DEVELOPER_GUIDE.md`](../../../docs/DEVELOPER_GUIDE.md)。
