# `frosted-glass-o65m` — HyperOS 4 实时 Q12 液态玻璃引擎

零刷机、零 `libc`、零 `libm`、零 `malloc` 的 REDMI Watch 5 eSIM（`o65m`，固件 `3.110.078`）实时高斯模糊与液态玻璃引擎。直接移植自 REDMI Watch 7（`q65`，HyperOS 4 `4.100.125`）的 `lvx_image_gaussian` Q12 线性色彩空间查找表（`frosted_srgb_to_linear_q12.bin` + `frosted_q12_to_srgb_lut.bin`），并一次向三大生态暴露能力：

1. **系统浮层 & 原生应用（LVGL `S:` 虚拟文件系统 Hook）**
2. **Canopus 原生模块（共享内存 ABI `/tmp/frosted_glass.abi`）**
3. **快应用 QuickApp（零依赖文件桥 `/tmp/frosted_req.txt` → 标准 PNG）**

---

## 1. 系统浮层与原生应用调用方式

模块激活后挂载到 LVGL `S:` 驱动（`0x61ba5650`）。与其他文件系统扩展共同使用时，卸载顺序和兼容性仍需实机验证。

- **系统浮层实时拦截（默认开启，可在 Canopus 管理器 → 液态玻璃引擎中随时开关）**：自动拦截系统读取静态预烘焙图 `S:/resource/app/common/bg/gaussian_blur_1.bin` 与 `gaussian_blur_2.bin`，实时抓取当前活跃帧缓冲（`disp->buf_act`）做 1/4 降采样（`432×514 → 108×128`）+ 3-Pass Q12 线性空间模糊后直接以 LVGL v9 `.bin` 格式返回。
- **任意原生应用可直接加载虚拟路径**：
  - `S:/frosted/screen.bin`：当前屏幕实时模糊（跟随设置半径，默认 `r=6`）
  - `S:/frosted/card.bin`：实时模糊 + 液态玻璃顶左/底右折射高光描边
  - `S:/frosted/light.bin`：轻度磨砂（`r=3`）
  - `S:/frosted/heavy.bin`：重度磨砂（`r=10`）

```c
lv_obj_t *bg = lv_image_create(parent);
lv_image_set_src(bg, "S:/frosted/card.bin");
lv_obj_set_size(bg, 324, 384);
```

---

## 2. Canopus 模块调用方式（零重复 LUT）

其他 Canopus 模块只需 `#include "o65m_frosted_glass.h"`（位于 `canopus/templates/o65m_frosted_glass.h`），通过 `/tmp/frosted_glass.abi` 发现常驻引擎 vtable，无需重复打包 4.5 KB LUT 或模糊代码：

```c
#include "o65m_frosted_glass.h"

const o65m_fg_api_v1_t *fg = o65m_fg_discover_api(ctx);
if (fg) {
    o65m_fg_params_t p;
    o65m_fg_params_default(&p);
    p.radius = 6;
    p.rim_highlight = 1;
    fg->capture_and_blur(dst_bgra_108x128, 108, 128, &p);
}
```

---

## 3. 快应用（QuickApp / JS）调用方式

快应用无需 C++ 插件，直接通过 `@system.file` 写一行请求到 `/tmp/frosted_req.txt`，引擎在 150ms 内完成实时截帧 + Q12 模糊 + 无压缩 24-bit RGB PNG 编码，并写入 `/tmp/frosted_status.json`：

```js
import file from '@system.file'

let seq = 0
export function captureFrostedGlass(onReady, opts = {}) {
  seq += 1
  const out = opts.out || '/tmp/frosted_out.png'
  const req = `seq=${seq} fmt=png out=${out} w=${opts.w || 108} h=${opts.h || 128} r=${opts.r || 6} rim=${opts.rim ? 1 : 0} tint=${opts.tint || '18FFFFFF'}`
  file.writeText({
    uri: 'internal://tmp/frosted_req.txt', // 若沙箱限制 internal://，可直接用绝对路径或配合桥接目录
    text: req,
    success() {
      setTimeout(() => {
        onReady(`${out}?v=${seq}`)
      }, 180)
    }
  })
}
```

模板中直接渲染（配合 `border-radius` 与半透明边框实现液态玻璃卡片）：

```html
<image src="{{ frostedSrc }}" style="width: 324px; height: 384px; border-radius: 36px; object-fit: cover; border: 2px solid rgba(255,255,255,0.45);" />
```

## 1.0.2 候选版

只在尺寸为 432×514、格式受支持、行跨度和数据长度足够时读取屏幕。预览显示 `Fallback` 或成功导出的状态中 `fallback=1` 表示使用了备用渐变。预览和虚拟文件读取期间保留共享像素缓冲，导出接口遇到占用返回 `-3`，待关闭后可重试。导出小图会使原有整屏缓存失效。快应用请求解析与响应复用缓冲，缩小定时器回调的栈空间。
