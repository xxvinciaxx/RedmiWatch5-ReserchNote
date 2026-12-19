# VelaMotion 0.2.0

适用 REDMI Watch 5 eSIM（o65m，3.110.078）Canopus ABI 2。目标为 16 ms 动画定时器，设备帧率待测。模块本身不修改原厂固件。

## 演示

- **液态玻璃胶囊**　打开时通过 `/tmp/frosted_glass.abi` 请求一次 108×128 的 Q12 模糊底图。按 432×514 屏幕中画布的实际位置裁切，双线性放大到 288×288。CPU 写底图，VG-Lite 单独绘制高光、胶囊和播放图标。缺少底图时使用深色背景。
- **矢量形变**　轻点切换方向，保留当前弹簧速度。星形到徽章采用三个关键帧。动画收敛后绘制最终姿态并删除定时器，下次点击再启动。
- **通知**　快应用可向 `/tmp/motion_req.txt` 写入 `pill ms=2500 text=同步完成`。创建失败时 `/tmp/motion_status.json` 返回 `ok=0`。
- **绘制统计**　按每次打开演示重新计数。最近一帧、峰值和超过 16 ms 的帧数只统计成功完成的绘制。失败帧单列，出错后停止定时绘制。计时精度为毫秒，不包含屏幕合成和刷新。

## 开发

在 UI 线程使用 `o65m_mvg_discover_api(ctx)` 发现 `draw_vmot`、`draw_capsule` 和 `show_pill`。模块卸载后不得再使用之前的函数指针。每批最多 8 个绘图槽，提交下一批前应等待 GPU 完成。

研究仓库的 `scripts/svg2vmot.py` 支持单轮廓路径 M、L、H、V、C、Q、Z 及其相对形式。使用 `--from`、可重复的 `--via` 和 `--to`，原始路径可用 `--from-d`、`--via-d`、`--to-d`。支持 1 至 8 帧、均匀间隔和 `--even-odd`。每槽 128 个 32 位字，最多 17 条三次贝塞尔曲线。首尾段允许弹簧过冲，输入进度范围为 -1 到 2。无效路径返回零长度。

```sh
python3 scripts/svg2vmot.py --from play.svg --via middle.svg --to stop.svg --out icon.vmot
python3 -m scripts.build_vmot_demos
```
