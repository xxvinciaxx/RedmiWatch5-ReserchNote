# Canopus 模块开发指南（REDMI Watch 5 eSIM / o65m 平台）

> 适用目标：`redmi-watch-5-esim-3.110.078`（`miwear.watch.o65m`，固件 `3.110.078`）
> 参考基线：`xxvinciaxx/Canopus`（`feat/o65m`）与 `xxvinciaxx/RedmiWatch5-ReserchNote`

---

## 1. 平台与运行时架构总览

### 1.1 硬件与固件画像

REDMI Watch 5 eSIM（代号 `o65m`）采用小米玄戒 **XRING T1** 平台，运行基于 **NuttX** 的 Xiaomi Vela 系统与 **LVGL v9** 图形栈：

| 项目 | 参数 / 事实 |
|---|---|
| 处理器核心 | ARM Cortex-M55 r1p1（`CPUID = 0x411fd221`，ARMv8.1-M，支持 Helium MVE SIMD） |
| 指令集与浮点 ABI | Thumb-2，小端，硬浮点（`-mcpu=cortex-m55 -mthumb -mfloat-abi=hard`） |
| 图形与多媒体加速 | Vivante VG-Lite 2.5D GPU（LVGL 渲染后端，原生模块可直调）；Hantro G1 VPU（`/dev/hx170dec` + `/dev/venc`，H.264/JPEG，最高 250 MHz） |
| 无线与网络 | 无独立 WLAN 硬件；IP 网络通过蓝牙 `bt-net`（`tun0`）或内置 eSIM Modem 提供；Classic BT 支持 RFCOMM SPP |
| AP 固件映像 | `vela_ap.bin`，大小 `21,979,136` 字节（`0x014F6000`），加载基址 `0x605C0000`，地址区间 `[0x605C0000, 0x61AB6000)` |
| AP 固件 SHA-256 | `5854008a0df5e2d2a04e0dc1187403bcbf56c7b0254d6c5d589cbb311457f400` |
| 模块加载器 | NuttX 原生 `modlib`（`ET_REL` 32 位 ARM 可重定位目标文件，`insmod <path> <name>` / `rmmod <name>`） |

### 1.2 Canopus 在 o65m 上的启动与运行机制

在预置 Canopus 的修改版固件（如 `3.110.078_o65m_hrv_debloat_canopus_mod.zip`）中，系统开机通过 `/quickapp/u.sh` 完成自动拉起：

1. **防重入与防变砖守卫**：检查 `/tmp/.canopus_started` 避免重复启动；检查人工熔断开关 `/data/no_canopus` 与启动锁 `/data/canopus/.loading` 防止启动循环。
2. **加载 Supervisor**：优先加载用户覆盖路径 `/data/canopus/supervisor.elf`，否则回退到 ROMFS 内置的 `/quickapp/canopus_supervisor.elf`（`ET_REL`，入口 `module_initialize | 1`）。固件补丁已预先在 `xr_mpu_init` 中清除 MPU Region 1 的 `XN/PXN` 位，允许内核从堆中动态加载并执行 ELF 模块。
3. **初始化与注册**：运行 `cpc_boot_init.wasm`（通过 WAMR `iwasm --interp --heap-size=16384`，避开 `/bin/sh` 仅 4 KB 的栈深限制），通过 `/dev/canopus` 完成原生 Manager 应用注册与开机模块激活。
4. **对外接口**：Supervisor 暴露字符设备 `/dev/canopus`、安装目录 `/canopus/install`、注册表 `/canopus/registry`，以及蓝牙 L2 `0x43` 通道（可被 AstroBox 与 `canopus-push` 直接识别并无线安装/卸载 `.canopus` 包）。

---

## 2. 开发环境与工具链搭建

### 2.1 系统与依赖要求

仅支持 **macOS** 与 **Linux**（Windows 请在 WSL2 内开发）：

- **macOS**：`brew install llvm lld`（并确保 LLVM 的 `clang`、`ld.lld`、`llvm-ar` 在 `PATH` 中，或通过 `CC`/`LD`/`AR` 指定）
- **Debian / Ubuntu**：`apt install clang lld llvm`
- **Rust 工具链**（构建 `canopus` CLI 及 Rust 模块）：安装 `rustup`，若编写 Rust 模块另需执行 `rustup target add thumbv8m.main-none-eabi`

### 2.2 构建并配置 `canopus` CLI

由于 `o65m` 目标包维护在 `xxvinciaxx/Canopus` 的 `feat/o65m` 分支，建议直接从本地仓库编译 CLI 并设置 `CANOPUS_ROOT`：

```bash
git clone -b feat/o65m https://github.com/xxvinciaxx/Canopus.git ~/redmiwatch5esim/Canopus
cd ~/redmiwatch5esim/Canopus
cargo build --release -p canopus-cli

export CANOPUS_ROOT="$HOME/redmiwatch5esim/Canopus"
export CANOPUS_BIN="$CANOPUS_ROOT/target/release/canopus"

"$CANOPUS_BIN" doctor
"$CANOPUS_BIN" target info redmi-watch-5-esim-3.110.078
```

`canopus` 查找 SDK、模板与目标包的优先级为：`$CANOPUS_ROOT` → 当前目录及祖先 → CLI 可执行文件所在祖先 → `~/.canopus/sdk/current`。只要显式导出 `CANOPUS_ROOT`，就可以在任意工作目录编译模块。

---

## 3. 工程结构与 `Canopus.toml` 规范

一个典型的 o65m C 语言模块目录结构如下：

```text
my-module-o65m/
├── Canopus.toml          # 模块清单（必填）
├── my_module.c           # 模块源码（或放在 src/my_module.c）
├── symbols/              # 可选：尚未合入主目标包的扩展固件符号 JSON
└── README.md
```

### 3.1 `Canopus.toml` 标准模板

```toml
schema = 1

[module]
id = "my_module"
version = "1.0.0"
version_code = 1
kind = "target"
language = "c"
lifecycle = "removable"
canopus_abi = "2"
description = "Concise module description for REDMI Watch 5 eSIM (o65m 3.110.078)"

[build]
sources = ["my_module.c"]
# 仅在确实需要放行特定静态常量或未建档固件地址时填写：
# allowed_constants = ["0x60aae679"]

[targets]
include = ["redmi-watch-5-esim-3.110.078"]
```

### 3.2 核心字段约束

| 字段 | 约束说明 |
|---|---|
| `module.id` | 必须匹配 `^[a-z][a-z0-9_]{0,15}$`（**最长 16 字符**，小写字母开头，仅含小写字母/数字/下划线）。它同时用作商店 ID、回执 ID、`insmod` 模块名与收件箱 token。例如 `scrollbar_enhancer`（18 字符）会直接报 schema 校验失败，应缩为 `scrollbar`。 |
| `module.version` | 严格三段语义版本号 `^[0-9]+\.[0-9]+\.[0-9]+$`，仅用于展示。 |
| `module.version_code` | 单调递增的 `uint32`（`>= 1`），设备端升级比较只看 `version_code`，每次发新版必须加 1。 |
| `module.kind` | o65m 模块通常设为 `"target"`（绑定精确固件 `redmi-watch-5-esim-3.110.078`，允许使用目标包符号与头文件）；纯调用 Canopus Service ABI、不含任何固件地址的模块可设为 `"portable"`。 |
| `module.lifecycle` | 可选 `removable`（推荐，可在 Manager 里随时启停卸载）、`resident-after-activation`、`always-resident`、`patch-reboot-required`。 |
| `module.canopus_abi` | 固定为 `"2"`。 |
| `build.allowed_constants` | 静态校验器 `CAN-P1-011` 的白名单（十六进制字符串数组）。详见第 6 节。 |

---

## 4. 三类模块开发范式

在 o65m 上，模块按交互形态可分为三类。无论哪一类，都通过包含 `canopus_module_entry.h` 并在文件末尾调用 `CANOPUS_MODULE_ENTRY(s_descriptor)`（或手动导出 `module_initialize` + `__attribute__((constructor))`）向 Supervisor 注册。

### 4.1 模块生命周期回调

每个模块提供一个 `struct canopus_module_descriptor_v1`，实现 5 个核心回调：

- `prepare(ctx)`：模块加载后、激活前的一次性初始化检查。返回 `0` 表示就绪。
- `activate(ctx)`：模块启用时调用。在此注册 UI 入口、创建 `lv_timer` 或初始化业务状态。
- `deactivate(ctx)`：模块停用时调用。**必须**清理所有 `lv_timer`、附加的 LVGL 对象/事件回调、文件描述符与动态内存。
- `stop(ctx)`：模块卸载前调用。确保与 `deactivate` 幂等，彻底释放所有资源，防止 `rmmod` 后产生悬空回调导致 HardFault。
- `query(writer)`：向 Supervisor 上报当前运行状态（可返回 `0` 空实现）。

### 4.2 范式 A：带 Canopus Manager 页面的配置类模块（参考 `cpu_freq`）

如果模块需要向用户提供开关、单选档位、状态展示或触发按钮，**优先使用 Canopus 声明式 UI 服务**（`canopus_ui.h`），不要自己手写复杂的原生 App 页面：

```c
#include "canopus_module_entry.h"
#include "canopus_ui.h"
#include "canopus_target_config.h"

static int32_t on_open(const struct canopus_context_v1 *ctx,
                       struct canopus_ui_context_v1 *ui, void *user_data) {
    (void)user_data;
    return render_page(ctx, ui);
}

static int32_t on_event(const struct canopus_context_v1 *ctx,
                        struct canopus_ui_context_v1 *ui,
                        const struct canopus_ui_event_v1 *event, void *user_data) {
    (void)user_data;
    /* 根据 event->component_id 处理点击/开关切换，再重绘 */
    return render_page(ctx, ui);
}

static int32_t on_back(const struct canopus_context_v1 *ctx,
                       struct canopus_ui_context_v1 *ui, void *user_data) {
    (void)ctx; (void)ui; (void)user_data;
    return 0;
}

static const struct canopus_ui_entry_v1 s_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "My Module", /* 注意：严禁超过 CANOPUS_UI_ENTRY_LABEL_MAX (24 字节) */
    on_open,
    on_event,
    on_back,
    0,
};
```

在 `activate(ctx)` 中调用 `ctx->ui->set_entry(ctx, &s_entry)` 后，Canopus Manager 的模块详情页会自动出现「打开界面」入口，并兼容 o65m 的 V8/V9 混合页面回调与三连击去重。

#### 4.2.1 直接注册到手表主屏幕（桌面启动器图标，参考 `breath_h4` / `pressure_h4` / `sleep_h4`）

若希望模块像原厂应用一样**直接出现在手表主屏幕（应用列表）**，无需自己碰底层 `app_install` / `app_launcher_add`，只需在 `ctx->ui->set_entry()` 之后调用 Supervisor 提供的 `CANOPUS_SVC_LAUNCHER` 服务（`ADR-CAN-011`）：

```c
static const struct canopus_app_entry_v1 s_launcher_entry = {
    sizeof(struct canopus_app_entry_v1),
    "我的应用",                                    /* UTF-8，1~23 字节 */
    "/data/canopus/m.my_module/app_icon.bin",     /* 绝对路径 <= 95 字节；传 0 则用默认图标 */
    0,                                            /* pages = NULL：托管 UI 模式 */
    0u,                                           /* page_count = 0 */
};

static int32_t mod_activate(const struct canopus_context_v1 *ctx) {
    int32_t rc = ctx->ui->set_entry(ctx, &s_entry);
    if (rc == 0 && canopus_services_has(ctx, CANOPUS_SVC_LAUNCHER, 1) &&
        ctx->launcher != 0 && ctx->launcher->register_app != 0) {
        (void)ctx->launcher->register_app(ctx, &s_launcher_entry);
    }
    return rc;
}
```

关键注意事项：
- **自定义图标打包**：在 `Canopus.toml` 中添加 `[resources]` → `files = ["resources/app_icon.bin"]`（LVGL v9 二进制图像），安装后 Supervisor 会自动解包到 `/data/canopus/m.<module_id>/app_icon.bin`。不想做图可直接传 `0`（`NULL`）使用默认 Canopus 图标。
- **两种页面模式**：
  - **托管 UI 模式（推荐，`pages = NULL, page_count = 0`）**：点击桌面图标直接打开 `ui->set_entry` 注册的页面，完全兼容 `lifecycle = "removable"`，模块停用后点击不会崩溃。
  - **原生页模式（进阶，`pages != NULL, page_count = 1..16`）**：可注册自定义精确目标固件页面描述符（不依赖 `ui->set_entry`），但描述符与回调必须存活到重启（模块需常驻）。
- **分配与生命周期**：Supervisor 统一在 `0xCC..0xDB` 区间为 `module_id` 分配持久化 8 位 app ID（包名 `com.canopus.module.<module_id>`），系统共 8 个启动器槽位（`CANOPUS_LAUNCHER_ENTRIES = 8`）；注册在 UI 心跳中分两个 tick 异步完成（先 `app_install` 再 `launcher_add`）。**没有同步注销**：同一定义重复注册幂等返回同一 ID，修改定义返回 `ERR_BUSY`（需重启后生效）。Rust 模块同样支持（`canopus_runtime::launcher::register_app`）。
- **完整参考工程**：见 `$CANOPUS_ROOT/modules/breath-h4-o65m/`、`pressure-h4-o65m/` 与 `sleep-h4-o65m/`。

### 4.3 范式 B：轻量后台 Hook / LVGL 巡检模块（参考 `scrollbar`）

不需要独立 UI 页面、只需对系统现有界面或状态进行增强的模块（例如全局滚动条增强），可以在 `activate` 中创建一个低频 `lv_timer`（如 100–250 ms），在 UI 线程上下文里安全遍历 `lv_screen_active()` 与 `lv_layer_top()` 并动态调整对象样式：

- **优势**：不需要写固件 patch，不需要重刷系统，用户随时可在 Manager 中开关或卸载。
- **关键规范**：所有对 `lv_obj_*` 的操作都在 `lv_timer` 回调（主 UI 线程）中完成，避免跨线程竞态；在 `deactivate` / `stop` 中调用 `lv_timer_del` 并恢复或释放模块注入的样式/对象。

### 4.4 范式 C：直接驱动硬件子系统的重型模块（参考 `video_player`）

需要调用固件专有子系统（如 `lvx_video_*`、Hantro VPU、VG-Lite GPU、BSD socket、`uORB` 传感器主题）的模块，需要：

1. 将不在默认 105 个符号中的固件函数按目标包格式写成 `symbols/redmi-watch-5-esim-3.110.078.<ns>.<name>.json`。
2. 在构建前将其复制到 `$CANOPUS_ROOT/targets/redmi-watch-5-esim-3.110.078/symbols/`（或通过 `allowed_constants` 临时放行少量已验证地址）。
3. 通过带 Thumb 位的函数指针宏调用固件函数：

```c
#define CALL_FW(fn_type, addr) ((fn_type)(uintptr_t)(addr))
```

---

## 5. o65m 固件符号与调用约定

### 5.1 内置目标包符号速查（共 105 个）

目标包 `targets/redmi-watch-5-esim-3.110.078/symbols/` 已内置 105 个静态核验符号，构建时会自动生成 `canopus_target_config.h` 与 `canopus_veneer.h`：

| 命名空间 | 数量 | 代表性符号 |
|---|---:|---|
| `ui` | 54 | `lv_obj_create/delete/set_size/align_to/add_event_cb/add_flag/clear_flag/scroll_to*`、`lv_label_*`、`lv_bar_*`、`lv_image_*`、`lv_timer_create/del`、`lv_tick_get`、`lvx_list_item_*`、`lvx_page_title_create`、`lvx_msgbox_*`、`lvx_font_create`、`native_font_*`、`style_misans_*` |
| `nuttx` | 20 | `open`、`read`、`write`、`close`、`lseek`、`stat`、`fsync`、`unlink`、`rename`、`mkdir`、`rmdir`、`opendir/readdir/closedir`、`heap_malloc`、`heap_free`、`clock_gettime`、`errno_location`、`register_driver/unregister_driver` |
| `ppg` / `uorb` | 9 | `orb_subscribe_multi`、`orb_copy`、`orb_sensor_ppgq_meta`、`orb_sensor_hbeat_meta`、`orb_sensor_hrate_meta`、`handle_ppg_topic0`、`algo_heartrate_cb` |
| `l2` | 4 | `miwear_transport_send`、`miwear_transport_l2_rx`、`miwear_session_lookup`、`miwear_session_crypto_ctr` |
| `modlib` | 3 | `insmod`、`rmmod`、`modhandle` |
| `power` | 3 | `wakelock_create`、`wakelock_acquire`、`wakelock_release` |
| `activity` / `app_registry` / `launcher` | 5 | `page_goto`、`page_finish`、`app_install`、`app_lookup`（`0x60F02C49`）、`app_launcher_add` |
| 其他 | 7 | `screen_turn_on`、`vibrator_run`、`lvx_notification_insert_message`、`system_state`、`firmware_version_string`、`firmware_build_string`、`watchface_manager_delete_watchface` |

此外，`RedmiWatch5-ReserchNote/canopus/modules/video-player-o65m/symbols/` 还额外维护了 15 个已验证的 BSD socket（`socket`/`connect`/`send`/`recv`/`setsockopt`）与 `lvx_video_*`、`lv_layer_top`、`lv_obj_align` 符号 JSON。

### 5.2 头文件包含与防宏重定义

`canopus_module_entry.h` 会自动引入生成的 `canopus_target_config.h`（里面已定义 `FW_NUTTX_OPEN`、`FW_LV_TIMER_CREATE` 等宏）。**如果源码里也手写了 `FW_*` 地址宏，务必包裹 `#ifndef`**：

```c
#include "canopus_module_entry.h"

#ifndef FW_NUTTX_OPEN
#define FW_NUTTX_OPEN UINT32_C(0x60B75FFD)
#endif
```

否则编译期会产生 `-Wmacro-redefined` 警告（开启 `CANOPUS_WERROR=1` 时直接报错）。

### 5.3 Thumb-2 地址规则与独立环境约束

- **Thumb 位（bit 0）**：所有函数调用地址必须为奇数（`entry_address | 1`），数据/结构体地址保持偶数对齐。
- **Freestanding 编译环境**：`canopus build` 使用 `-ffreestanding -Os`，模块内不可依赖宿主 libc（如 `printf`/`malloc`/`memcpy`）；内存拷贝由 SDK 自动链接 `canopus_aeabi_mem.c`，动态内存与文件 IO 统一通过 `ctx->services` 或 `FW_NUTTX_*` 完成。

---

## 6. 理解 `elf-verifier` 与 `CAN-P1-011` 校验

每次执行 `canopus build` 都会自动运行 `elf-verifier`，验证：

1. ELF 类型必须为 32 位小端 `EM_ARM` `ET_REL`，且重定位类型在 `target.toml` 白名单内（`R_ARM_ABS32`、`R_ARM_REL32`、`R_ARM_THM_CALL`、`R_ARM_THM_JUMP24`、`R_ARM_THM_MOVW_ABS_NC`、`R_ARM_THM_MOVT_ABS` 等）。
2. 无未定义外部符号（`0 undefined`）。
3. **`CAN-P1-011` 绝对地址扫描**：扫描所有可执行段（解析 Thumb-2 `MOVW/MOVT` 立即数）以及**所有带 `SHF_ALLOC` 且不带 `SHF_STRINGS` 的数据段**（如 `.data`、结构体 `.rodata`）。任何落入固件区间 `[0x605C0000, 0x61AB6000)` 的 32 位值，只要不在目标包符号表或 `Canopus.toml` 的 `allowed_constants` 中，就会直接 `FAIL`。

### 常见坑：`.data` 中的 ASCII 字符串误报

编译器会把普通字符串字面量放进带 `SHF_STRINGS` 标志的 `.rodata.str1.1`（校验器会跳过），但**结构体中的定长 `uint8_t[]` / `char[]` 初始化字段**（例如 `canopus_module_descriptor_v1` 里的 `module_id[32]` 和 `build_id[32]`）位于 `.data`，**不带 `SHF_STRINGS`**，会被按 4 字节对齐切片逐字扫描！

- 典型案例：当 `module_id = "scrollbar"` 时，它在结构体偏移 `0x0c` 处按 4 字节切分为 `"scro"`、`"llba"`、`"r\0\0\0"`。小端下 `"llba"` = `0x61626c6c`，恰好落在 `[0x605C0000, 0x61AB6000)` 内，触发 `ERROR: embedded absolute address .data+0x10 0x61626c6c not in target pack allowlist`。
- 解决方法：确认该值确为良性 ASCII 字符串片段后，将其十六进制值加入 `Canopus.toml` 的 `[build]` → `allowed_constants = ["0x61626c6c"]`；或者在运行时（如 `vp_register_self`）再填充该字段。

---

## 7. o65m 硬件与固件实战红线

以下是经过真机崩溃日志与反汇编验证的 o65m 专属避坑指南：

1. **严格的线程栈限制**：NuttX `/bin/sh` 默认栈仅 4 KB，LVGL 回调栈同样紧张。严禁在栈上分配大缓冲区（如 `char buf[2048]`），请改为 `static` 变量或 `heap_malloc`。命令行触发 `/dev/canopus` 控制命令应走 `iwasm`（65 KB 栈）。
2. **UI 标签长度上限**：`canopus_ui_entry_v1.label` 不得超过 `CANOPUS_UI_ENTRY_LABEL_MAX`（24 字节），超长会导致 `set_entry` 返回 `-20`。
3. **UI 线程亲和性**：所有 LVGL 对象创建、属性修改与销毁必须在 `miwear` 主 UI 线程执行（例如通过 `lv_timer` 或 `canopus_ui` 回调），禁止从后台线程或蓝牙 worker 回调直接触碰 LVGL。
4. **DVFS 调频与 eSIM Modem 保护**：
   - `marconi_modem_rptun_start`（`0x60F3F410`）启动 eSIM Modem 时，会通过 `dvfs_freq_update(500000)` 申请 500 MHz（`clk_com_main = 200 MHz` + `dvfs_phy_bus_div(1)`）。
   - `cpufreq_verify_policy`（`0x605CFA60`）强制 `eff_min = min(eff_min, eff_max)`。因此**绝对不要**注册 `max < 500000` 的 `xr_dvfs_qos` 请求（例如 `250000 250000`），否则会静默把 Modem 的 500 MHz 需求钳位在 250 MHz 导致 eSIM 无法打开；同时在 eSIM 启用期间禁止直写 `/proc/dvfs/clk_ap_main` 降压。
5. **媒体管线与 MPU 切分**：若模块使用 `lvx_video_*` / Hantro VPU，需按需切分 Non-Cacheable MPU 堆并在退出时延迟恢复；停止播放前须先调用 `media_graph_send_command("devsink@display", "flush", "eos", NULL, 0)`（`0x60d8f39d`），避免单线程 `mediad` 自死锁和退场爆音。
6. **NSH 脚本嵌套限制**：若模块配套 `/quickapp/u.sh` 或 `boot.sh` 脚本，注意 NuttX NSH `CONFIG_NSH_NESTDEPTH=3`，`if` 嵌套深度必须 `<= 2` 层。
7. **`prepare()` 不会被 Supervisor 调用**：Canopus 运行时（`runtime/module/canopus_module.c:137`）仅校验 `d->prepare != NULL`，实际只调用 `activate()`。所有默认状态初始化与配置读取必须放在 `activate()` 中执行。
8. **NuttX `open()` 标志位与 `on_back()` 约定**：`o65m` NuttX VFS 的 `O_CREAT` 是 **`0x0004`**（不是 `0x0008`，后者为 `O_EXCL`）；`canopus_ui_entry_v1.on_back()` 返回 `1` 表示交由 Manager 关闭页面（返回 `0` 表示模块自己消费返回事件）。
9. **`o65m` 的 `LV_EVENT_VALUE_CHANGED` 为 `29u`**：与 Band 11（`30u` / `DELETE=36u`）相比，`o65m` 整体偏移 1 位（`VALUE_CHANGED=29u` / `DELETE=35u`）；新版 `canopus_supervisor.elf` 已同步修正，如需兼容旧版 Supervisor 可改用 `action_row`（`LV_EVENT_CLICKED=7u`）。

---

## 8. 构建、打包、推送与 CI 集成

### 8.1 本地构建与打包

```bash
export CANOPUS_ROOT="$HOME/redmiwatch5esim/Canopus"
CANOPUS_BIN="$CANOPUS_ROOT/target/release/canopus"

# 1. 编译并通过 elf-verifier 校验
"$CANOPUS_BIN" build --manifest Canopus.toml

# 2. 打包为 .canopus（自动校验 ELF 不落后于源码）
"$CANOPUS_BIN" package --manifest Canopus.toml --output my_module-1.0.0.canopus

# 3. 校验包哈希与清单完整性
"$CANOPUS_BIN" package verify my_module-1.0.0.canopus
```

### 8.2 无线推送到手表真机

使用本地 `canopus-push`（通过 BLE L2 `0x43` 通道推送）：

```bash
export CANOPUS_DEVICE="REDMI Watch 5 eSIM 64B1"   # 蓝牙名称子串或 CoreBluetooth UUID
export CANOPUS_AUTHKEY="<32位十六进制小米AuthKey>"

~/Downloads/canopus-push install my_module-1.0.0.canopus
```

也可以将 `.canopus` 文件导入 **AstroBox** 进行图形化安装。安装后若启动异常，优先排查手表上的 `/data/canopus/boot.log`；若触发异常重启，可写入 `/data/no_canopus` 触发安全熔断。

### 8.3 GitHub Actions CI 注意事项

在 `RedmiWatch5-ReserchNote/.github/workflows/build-release.yml` 中新增模块构建时：

1. 若模块目录内带有额外 `symbols/*.json`，必须在 `canopus build` **之前**复制到 `_canopus/targets/redmi-watch-5-esim-3.110.078/symbols/`。
2. 每次修改 `Canopus.toml` 或源码后，先推送到 `main`，再在最新 commit 上打 Release Tag（避免 tag 指向未包含修复的旧 commit）。
---

## 9. Rust（`#![no_std]`）模块开发要点与模板

Canopus CLI 原生支持 Rust 模块（通过 `cargo build --release --target thumbv8m.main-none-eabi` 生成 `staticlib`，再与 `sdk/rust/c_shim/canopus_ctor.c`、`module.ld` 经 `ld.lld -r --gc-sections` 链接为 `ET_REL`）。仓库在 `canopus/templates/rust-o65m/` 提供了开箱即用的 `o65m` Rust 模板。

### 9.1 环境准备

```bash
rustup target add thumbv8m.main-none-eabi
```

### 9.2 o65m 平台专属注意事项

1. **`CAN-P1-011` 误报（`0x61772d69`）**：Rust 模板默认通过 `target_id: pack(env!("CANOPUS_TARGET_ID").as_bytes())` 在编译期将 `"redmi-watch-5-esim-3.110.078"` 静态写入 `.data` 结构体（偏移 `0x5c`），其中 `"i-wa"` 恰好等于 `0x61772d69`（落入 `[0x605C0000, 0x61AB6000)`）。因此 `Canopus.toml` 的 `[build]` 下需预置 `allowed_constants = ["0x61772d69"]`。
2. **浮点 ABI 边界**：当前 `canopus` CLI 对 Rust crate 使用 `thumbv8m.main-none-eabi`（soft-float）与 `-C target-cpu=cortex-m33`，而 `o65m` 固件与 C shim 为硬浮点（`-mfloat-abi=hard`）。只要通过 Canopus Service ABI（全为整型/指针参数）通信即可安全工作；**切勿**在 `extern "C"` 边界向固件函数直接传递 `f32`/`f64` 参数或返回值。
3. **符号导出要求**：`canopus_ctor.c` 与 `ld.lld -u` 依赖两个 `#[no_mangle]` 符号：`pub static canopus_module_descriptor: ModuleDescriptorV1` 与 `pub extern "C" fn canopus_mod_stop(ctx: *const ContextV1) -> i32`，二者不可改名或省略。
4. **独立工作区**：`Cargo.toml` 末尾务必保留空的 `[workspace]`，防止放在其他 Rust 仓库内部时被误识别为 workspace 成员。
