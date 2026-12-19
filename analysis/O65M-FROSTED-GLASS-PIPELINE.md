# REDMI Watch 5 eSIM (`o65m`) 实时 Q12 液态玻璃 / 高斯模糊管线分析与三端接入规范

## 一、背景与逆向结论（`q65` HyperOS 4 vs `o65m` HyperOS 3）

对 REDMI Watch 7（`q65`，固件 `4.100.125`）与 REDMI Watch 5 eSIM（`o65m`，固件 `3.110.078`，`vela_ap.bin` 基址 `0x605C0000`）的二进制对比确认：

1. **Rive 引擎与液态玻璃无关**：`q65` 虽然内置 C++ `rive-runtime`，但 10 个 `.riv` 文件仅用于控制中心 7 枚矢量开关与设置引导动效；真正的毛玻璃/液态玻璃背景由 `vendor/xiaomi/miwear/apps/frameworks/graphics/image_gaussian/lvx_image_gaussian.c` 实现。
2. **`q65` 实时模糊核心原理**：
   - 依赖两张预计算 Q12 线性色彩空间查找表（位于 `vela_resource.bin`）：
     - `misc/gaussian/frosted_srgb_to_linear_q12.bin`（`512 B`，`256 × uint16_t`，范围 `0..4095`，`fwd[128]=899`、`fwd[255]=4095`）
     - `misc/gaussian/frosted_q12_to_srgb_lut.bin`（`4,096 B`，`4096 × uint8_t`，范围 `4..255`，内置 OLED 暗部托底 `rev[0]=4` 防模糊后灰脏）
   - 先将 sRGB 经查表转换到 Q12 线性光空间做纯整数分离模糊，再查表转回 sRGB，最后叠加轻微白色半透明雾面与液态玻璃高光描边。
3. **`o65m` 现状与零刷机实现条件**：
   - `o65m` 固件不含 `lvx_image_gaussian` 符号，系统浮层仅静态读取 `S:/resource/app/common/bg/gaussian_blur_1.bin`（`0x612d3570`，引用 `0x60b376f8`）与 `gaussian_blur_2.bin`（`0x61295b5c`，引用 `0x60a759e4`）。
   - 但 `o65m` 的 LVGL 9.1 `S:` 虚拟文件系统驱动位于可写 RAM（`FW_IMG_FS_DRV @ 0x61ba5650`），且可通过 `_lv_global` 零拷贝读取当前活跃帧缓冲，因此完全可以以**零刷机 Canopus 模块**实现完整管线并向三大生态开放。

## 二、已验证的 `o65m` (`3.110.078`) 底层符号与结构布局

| 符号 / 结构 | 地址 / 偏移 | 反汇编验证依据 |
| :--- | :--- | :--- |
| `_lv_global` / `disp_default` | `0x61b8d9b8` / `+0x14` (`0x61b8d9cc`) | `lv_display_get_screen_active @ 0x609b916c`: `ldr r4, [r3, #0x14]` |
| `lv_display_t.buf_1` / `buf_2` / `buf_act` | `+0x1c` / `+0x20` / `+0x24` | `lv_display_is_double_buffered @ 0x609b9146`: `ldr r0, [r0, #0x20]` |
| `lv_draw_buf_t.header` / `data_size` / `data` | `+0x00` (12 B) / `+0x0c` / `+0x10` | `lv_draw_buf_reshape @ 0x609ba724`、`lv_draw_buf_clear @ 0x609ba2a2: ldr.w r4, [sb, #0x10]` |
| `FW_IMG_FS_DRV` (`S:` 盘驱动) | `0x61ba5650` | `open_cb +0x0c` / `close_cb +0x10` / `read_cb +0x14` / `seek_cb +0x1c` / `tell_cb +0x20` |

## 三、实时管线设计与性能预算

- **零拷贝截帧 + 1/4 降采样**：直接读取 `disp->buf_act->data`（自动兼容 `ARGB8888`/`XRGB8888`/`RGB565`/`RGB888`），2×2 区域均值降采样至 `108×128`（`55,296 B`，占满屏像素的 1/16）。
- **$O(W \cdot H)$ 滑动窗口 3-Pass Q12 分离盒式模糊**：耗时与半径无关（`r=3..10` 均恒定），3 遍水平 + 垂直盒式模糊逼近真高斯核，使用 `q65` 原版 Q12 LUT。
- **静态 BSS 零 `malloc` 复用**：总静态内存约 `218 KB`（`54 KB` LVGL `.bin` 缓冲 + `2 × 81 KB` Q12 ping-pong 缓冲，PNG 编码缓冲与 `lin_b` 联合体复用，额外开销为 `0`）。
- **150 ms 帧缓存与链式 Hook**：LVGL 解码图片会先打开文件探头再重开读像素，150 ms 同变体缓存避免重复模糊；`S:` 驱动 Hook 仅拦截自身虚拟句柄与目标路径，其余路径透明透传给原回调（与 `ext-res-o65m` 无缝共存）。

## 四、三大生态接入总览

1. **系统浮层 & 原生应用（LVGL `S:` 虚拟路径）**：
   - 开启系统拦截后自动替换 `S:/resource/app/common/bg/gaussian_blur_1.bin` 与 `gaussian_blur_2.bin`。
   - 任意原生应用可直接加载 `S:/frosted/screen.bin`、`S:/frosted/card.bin`（带液态玻璃折射高光边）、`S:/frosted/light.bin`（`r=3`）、`S:/frosted/heavy.bin`（`r=10`）。
2. **Canopus 模块（共享内存 ABI v1）**：
   - 引入 [`canopus/templates/o65m_frosted_glass.h`](../canopus/templates/o65m_frosted_glass.h)，调用 `o65m_fg_discover_api(ctx)` 读取 `/tmp/frosted_glass.abi`（magic `"OFG1"` + XOR 校验）获取常驻 `o65m_fg_api_v1_t` 函数表，零重复 LUT。
3. **快应用 QuickApp（无依赖文件桥 + 内置纯 C PNG 编码器）**：
   - 快应用向 `/tmp/frosted_req.txt` 写入一行键值请求（如 `seq=1 fmt=png out=/tmp/frosted_out.png w=108 h=128 r=6 rim=1 tint=18FFFFFF`）。
   - `frosted-glass-o65m` 每 `150 ms` 轮询消费请求，利用内置零 `zlib` 依赖的 stored-DEFLATE 24-bit RGB PNG 编码器写出标准 PNG，并回写 `/tmp/frosted_status.json` 供 `<image src="...">` 直接渲染。
