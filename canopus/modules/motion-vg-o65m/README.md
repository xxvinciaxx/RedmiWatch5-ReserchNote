# `motion-vg-o65m` — VelaMotion 硬件矢量 + 弹簧物理动效引擎 (v0.1.0)

面向 REDMI Watch 5 eSIM（`o65m`，固件 `3.110.078`）的零刷机、零 `libc`、零 `libm`、零 `malloc` 现代动效引擎。直接运行在原厂 **Vivante VG-Lite 2.5D 硬件矢量 GPU** 上，以 **可打断阻尼弹簧物理 + `.vmot` 预编译三次贝塞尔形变 + `frosted_glass` Q12 液态玻璃融合** 取代重量级 Rive 运行时。

## 核心特性

1. **Vivante VG-Lite 硬件 60 FPS 矢量形变（`.vmot`）**：每个图标形变资产仅 **136–160 字节**，运行期按弹簧进度 `t`（支持过冲 `> 1.0`）线性插值控制点并直喂 `vg_lite_draw`，全硬件抗锯齿光栅化。
2. **可打断阻尼弹簧物理（`o65m_spring_t`）**：内置 `SNAPPY / LIQUID / BOUNCY / SMOOTH` 四档预设，动画播到一半被再次点击时保留当前动量平滑反转，无跳变。
3. **与 `frosted-glass-o65m` 无缝联动**：自动通过 `/tmp/frosted_glass.abi` 发现实时模糊引擎，打开「液态玻璃灵动胶囊」时自动捕获当前屏幕做 Q12 模糊底图，再由 VG-Lite 硬件叠加高光描边与形变矢量图标。
4. **PC 端 SVG 编译工具链（`scripts/svg2vmot.py`）**：零外部依赖，把任意两张 SVG `<path d="...">` 自动 De Casteljau 细分对齐并编译为 `.vmot` 二进制或 C 数组。
5. **共享 ABI & 快应用灵动药丸桥接**：
   - Canopus 模块：`#include "o65m_motion_vg.h"` → `o65m_mvg_discover_api(ctx)` 直调 `draw_vmot` / `draw_capsule` / `show_pill`。
   - 快应用：向 `/tmp/motion_req.txt` 写入 `pill ms=2500 text=心率广播已开启` 即可在手表顶层弹出 60 FPS 弹簧灵动药丸通知。
