/*
 * o65m_core.c — REDMI Watch 5 eSIM (o65m, FW 3.110.078)
 * Unified HyperOS 4 Core Engine (Canopus ABI v2)
 *
 * Consolidates three previously separate core Canopus modules into ONE
 * conflict-free module sharing a single 500 ms foreground timer and direct
 * in-process C calls:
 *
 *   1. Liquid Glass Q12 Blur Engine (`frosted_glass` v1.1.1):
 *      - LVGL S: drive whitelist hook (`gaussian_blur_1/2.bin`, `S:/frosted/<preset>.bin`)
 *      - Exports `/tmp/frosted_glass.abi` for backward compatibility (`sleep_h4`,
 *        `pressure_h4`, `breath_h4`)
 *      - QuickApp `/tmp/frosted_req.txt` -> PNG bridge
 *
 *   2. VelaMotion 60 FPS VG-Lite + Dynamic Pill Engine (`motion_vg` v0.5.1):
 *      - Vivante VG-Lite vector morphing + damped spring physics
 *      - Interactive Dynamic Pill (`show_pill` / `show_pill_ex` / `update_pill_text`
 *        / `dismiss_pill`) with zero-overhead direct Liquid Glass backdrop
 *      - Exports `/tmp/motion_vg.abi` for backward compatibility
 *      - System uORB charging/HR events default OFF for deep-sleep hygiene
 *
 *   3. Delegated QuickApp Notification & Dynamic Pill Bridge (`notify_bridge` v0.1.1):
 *      - Watches `/data/quickapp/files/<pkg>/notify_cmd.json` & `/data/canopus/m.o65m_core/notify_cmd.json`
 *      - `CLOCK_REALTIME` persistent scheduled reminders & live countdown pills
 *      - Tap-to-launch QuickApp route handoff (`quickapp_launch_app` @ 0x60A49E85)
 *      - Calls `mvg_api_show_pill_ex` directly in C (zero cross-module ABI file hops)
 *
 *   4. Built-In HRV Read-Only Status Reader:
 *      - Zero background polling (PPG sampling remains in firmware-builtin `hrv_daemon.wasm`)
 *      - Reads `/data/quickapp/files/com.hrv.o65m/hrv_history.jsonl` on demand in UI
 */

#include <stdint.h>
#include <stddef.h>

#include "canopus_module_entry.h"
#include "canopus_ui.h"
#include "canopus_target_config.h"

#define O65M_FG_IMPLEMENTATION
#include "o65m_frosted_glass.h"
#include "o65m_vg_lite.h"
#include "o65m_motion_vg.h"
#include "vmot_demos.h"
#include "motion_backdrop.h"

#define O65M_CORE_MODULE_ID       "o65m_core"
#define O65M_CORE_MODULE_VERSION  "1.4.15"
#define O65M_CORE_TICK_MS         500u

#ifndef CANOPUS_TARGET_ID
#define CANOPUS_TARGET_ID "redmi-watch-5-esim-3.110.078"
#endif

/* --------------------------------------------------------------------------
 * Unified Core State & Single Shared 500 ms Foreground Timer
 * -------------------------------------------------------------------------- */
typedef struct {
    const struct canopus_context_v1 *ctx;
    struct canopus_ui_context_v1    *ui_ctx;
    int32_t  shared_timer_id;
    uint8_t  initialized;
    uint8_t  ui_open;
    uint8_t  conflict_fg;
    uint8_t  conflict_mvg;
} o65m_core_state_t;

static uint8_t core_path_exists(const struct canopus_context_v1 *ctx, const char *path)
{
    int32_t fd;
    if (!ctx || !ctx->fs || !ctx->fs->open || !ctx->fs->close) return 0u;
    fd = ctx->fs->open(ctx, path, CANOPUS_FS_READ);
    if (fd >= 0) {
        (void)ctx->fs->close(ctx, fd);
        return 1u;
    }
    return 0u;
}

static o65m_core_state_t g_core;

/* Embedded subsystems (single translation unit, zero duplicate descriptors/timers) */
#include "core_frosted_glass.inc.c"
#include "core_motion_vg.inc.c"
#include "core_notify_bridge.inc.c"
#include "core_hrv_reader.inc.c"
#include "core_fw_version.inc.c"
#include "core_mass_gc.inc.c"
#include "core_screenshot.inc.c"

static void core_on_shared_tick(const struct canopus_context_v1 *ctx,
                                int32_t timer_id, void *user_data)
{
    (void)timer_id;
    (void)user_data;
    if (!g_core.conflict_fg) fg_subsys_tick(ctx);
    if (!g_core.conflict_mvg) mvg_subsys_tick(ctx);
    nb_subsys_tick(ctx);
    mass_gc_subsys_tick(ctx);
    shot_subsys_tick(ctx);
}

/* --------------------------------------------------------------------------
 * Unified Canopus Manager Native UI ("HyperOS 4 核心引擎")
 * -------------------------------------------------------------------------- */
enum {
    CORE_EV_PREVIEW_GLASS    = 101u,
    CORE_EV_TOGGLE_SYS_HOOK  = 102u,
    CORE_EV_CYCLE_RADIUS     = 103u,
    CORE_EV_TEST_PILL        = 104u,
    CORE_EV_DEMO_MORPH       = 105u,
    CORE_EV_TOGGLE_SYS_EV    = 106u,
    CORE_EV_CLEAR_NOTIFY     = 107u,
    CORE_EV_REFRESH_HRV      = 108u,
    CORE_EV_TOGGLE_SYS_NOTIFY = 109u,
    CORE_EV_TOGGLE_SPRING_ANIM = 110u,
    CORE_EV_TOGGLE_MEDIA_ISLAND = 111u,
    CORE_EV_TEST_MEDIA_ISLAND  = 112u,
    CORE_EV_TOGGLE_STATUS_ISLAND = 113u,
    CORE_EV_TOGGLE_CC_BLUR = 114u,
};

static int32_t core_add_switch(const struct canopus_context_v1 *ctx,
                               struct canopus_ui_tree_v1 *tree,
                               uint32_t key, const char *label, const char *detail,
                               uint32_t event_id, uint8_t checked)
{
    struct canopus_ui_switch_row_props_v1 sw = {
        sizeof(sw),
        label, fg_strlen(label),
        detail, fg_strlen(detail),
        event_id,
        checked ? 1u : 0u,
        1u
    };
    return ctx->ui->switch_row(tree, key, &sw);
}

static int32_t core_add_action(const struct canopus_context_v1 *ctx,
                               struct canopus_ui_tree_v1 *tree,
                               uint32_t key, const char *label, const char *detail,
                               uint32_t event_id)
{
    struct canopus_ui_action_row_props_v1 act = {
        sizeof(act),
        label, fg_strlen(label),
        detail, fg_strlen(detail),
        event_id,
        1u
    };
    return ctx->ui->action_row(tree, key, &act);
}

static int32_t core_render_ui(const struct canopus_context_v1 *ctx,
                              struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = (struct canopus_ui_tree_v1 *)0;
    static char fw_ver_buf[64];
    static char glass_buf[96];
    static char motion_buf[96];
    static char notify_buf[64];
    static char hrv_buf[64];
    const char *radius_detail;
    uint32_t pos = 0u;
    int32_t rc;

    if (!ctx || !ctx->ui || !ui) return -1;
    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || !tree) return rc;

    core_fw_ver_format(fw_ver_buf, (uint32_t)sizeof(fw_ver_buf));

    /* 1) Liquid Glass status */
    if (g_core.conflict_fg) {
        (void)fg_append_str(glass_buf, 0u, sizeof(glass_buf), "已退让 (检测到旧版)");
    } else {
        pos = fg_append_str(glass_buf, 0u, sizeof(glass_buf),
                            g_fg.hook_installed ? "运行中 · r=" : "待挂载 · r=");
        pos = fg_append_u32(glass_buf, pos, sizeof(glass_buf), g_fg.radius);
        pos = fg_append_str(glass_buf, pos, sizeof(glass_buf), " · ");
        pos = fg_append_u32(glass_buf, pos, sizeof(glass_buf), g_fg.last_cost_ms);
        (void)fg_append_str(glass_buf, pos, sizeof(glass_buf), "ms");
    }

    /* 2) VelaMotion / HyperIsland status */
    if (g_core.conflict_mvg) {
        (void)mvg_append_str(motion_buf, 0u, sizeof(motion_buf), "已退让 (检测到旧版)");
    } else {
        pos = mvg_append_str(motion_buf, 0u, sizeof(motion_buf), "通知 ");
        pos = mvg_append_u32(motion_buf, pos, sizeof(motion_buf), g_mvg.sys_notify_intercepted);
        pos = mvg_append_str(motion_buf, pos, sizeof(motion_buf), " · 弹簧 ");
        (void)mvg_append_u32(motion_buf, pos, sizeof(motion_buf), g_mvg.spring_upgraded_count);
    }

    /* 3) NotifyBridge status */
    pos = nb_append_str(notify_buf, 0u, sizeof(notify_buf), "队列 ");
    pos = nb_append_i64(notify_buf, pos, sizeof(notify_buf),
                        (int64_t)nb_count_active_tasks((const char *)0));
    pos = nb_append_str(notify_buf, pos, sizeof(notify_buf), " · 推送 ");
    (void)nb_append_i64(notify_buf, pos, sizeof(notify_buf), (int64_t)g_nb.fired_count);

    /* 4) Built-in HRV status */
    if (g_core_hrv.disabled_by_flag) {
        (void)fg_append_str(hrv_buf, 0u, sizeof(hrv_buf), "已暂停");
    } else if (g_core_hrv.has_record) {
        pos = fg_append_str(hrv_buf, 0u, sizeof(hrv_buf), "RMSSD ");
        pos = fg_append_u32(hrv_buf, pos, sizeof(hrv_buf), g_core_hrv.latest_rmssd);
        pos = fg_append_str(hrv_buf, pos, sizeof(hrv_buf), "ms (");
        pos = fg_append_u32(hrv_buf, pos, sizeof(hrv_buf), g_core_hrv.record_count);
        (void)fg_append_str(hrv_buf, pos, sizeof(hrv_buf), "条)");
    } else {
        (void)fg_append_str(hrv_buf, 0u, sizeof(hrv_buf), "运行中 · 暂无记录");
    }

    if (g_fg.radius <= 3u) radius_detail = "当前: 轻 (r=3)";
    else if (g_fg.radius <= 6u) radius_detail = "当前: 中 (r=6)";
    else radius_detail = "当前: 强 (r=10)";

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "HyperOS 4 核心引擎", fg_strlen("HyperOS 4 核心引擎")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }

    /* Section 1: Core Status */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "运行状态 v1.4.15", fg_strlen("运行状态 v1.4.15")
        };
        rc = ctx->ui->section(tree, 10u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st0 = {
            sizeof(st0), "系统版本", fg_strlen("系统版本"),
            fw_ver_buf, fg_strlen(fw_ver_buf)
        };
        rc = ctx->ui->status_row(tree, 31u, &st0);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st1 = {
            sizeof(st1), "液态玻璃", fg_strlen("液态玻璃"),
            glass_buf, fg_strlen(glass_buf)
        };
        rc = ctx->ui->status_row(tree, 11u, &st1);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st2 = {
            sizeof(st2), "超级岛 2.0", fg_strlen("超级岛 2.0"),
            motion_buf, fg_strlen(motion_buf)
        };
        rc = ctx->ui->status_row(tree, 12u, &st2);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st3 = {
            sizeof(st3), "通知桥", fg_strlen("通知桥"),
            notify_buf, fg_strlen(notify_buf)
        };
        rc = ctx->ui->status_row(tree, 13u, &st3);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st4 = {
            sizeof(st4), "内置 HRV", fg_strlen("内置 HRV"),
            hrv_buf, fg_strlen(hrv_buf)
        };
        rc = ctx->ui->status_row(tree, 14u, &st4);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    /* Section 2: Native Toggle Switches */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "功能开关", fg_strlen("功能开关")
        };
        rc = ctx->ui->section(tree, 15u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 18u,
                             "全局弹簧动效", "HyperOS 4 阻尼手感",
                             CORE_EV_TOGGLE_SPRING_ANIM, g_mvg.spring_anim_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 19u,
                             "媒体常驻岛", "下滑展开 · 双击进音乐",
                             CORE_EV_TOGGLE_MEDIA_ISLAND, g_mvg.media_island_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 30u,
                             "状态变化超级岛", "静音 / 音量 / 亮度弹窗",
                             CORE_EV_TOGGLE_STATUS_ISLAND, g_mvg.status_island_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 20u,
                             "系统通知转超级岛", "摘要截断，点开全文",
                             CORE_EV_TOGGLE_SYS_NOTIFY, g_mvg.sys_notify_island_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 23u,
                             "系统浮层液态玻璃", "实时高斯模糊浮层",
                             CORE_EV_TOGGLE_SYS_HOOK, g_fg.sys_hook_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 32u,
                             "控制中心模糊背景", "表盘预渲染 · 零延迟滑出",
                             CORE_EV_TOGGLE_CC_BLUR, g_fg.cc_blur_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 25u,
                             "充电 / 心率胶囊", "开启增加后台唤醒",
                             CORE_EV_TOGGLE_SYS_EV, g_mvg.sys_events_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 24u,
                             "模糊强度", radius_detail,
                             CORE_EV_CYCLE_RADIUS);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    /* Section 3: Demos & Tools */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "预览与工具", fg_strlen("预览与工具")
        };
        rc = ctx->ui->section(tree, 16u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 29u,
                             "媒体超级岛演示", "上一首 / 暂停 / 下一首",
                             CORE_EV_TEST_MEDIA_ISLAND);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 21u,
                             "长文通知演示", "截断摘要与展开全文",
                             CORE_EV_TEST_PILL);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 22u,
                             "液态玻璃预览", "抓屏实时模糊卡片",
                             CORE_EV_PREVIEW_GLASS);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 26u,
                             "矢量形变演示", "60fps 硬件弹簧动画",
                             CORE_EV_DEMO_MORPH);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 27u,
                             "清空通知队列", "清除待触发提醒",
                             CORE_EV_CLEAR_NOTIFY);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 28u,
                             "刷新 HRV 状态", "读取最近 RMSSD",
                             CORE_EV_REFRESH_HRV);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc == CANOPUS_UI_OK) return ctx->ui->tree_commit(tree);
    ctx->ui->tree_abort(tree);
    return rc;
}

static int32_t core_ui_on_open(const struct canopus_context_v1 *ctx,
                               struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    g_core.ctx     = ctx;
    g_core.ui_ctx  = ui;
    g_core.ui_open = 1u;
    g_fg.ctx       = ctx;
    g_fg.ui_ctx    = ui;
    g_mvg.ctx      = ctx;
    g_mvg.ui_ctx   = ui;
    core_fw_ver_refresh(ctx);
    core_hrv_refresh(ctx);
    return core_render_ui(ctx, ui);
}

static int32_t core_ui_on_event(const struct canopus_context_v1 *ctx,
                                struct canopus_ui_context_v1 *ui,
                                const struct canopus_ui_event_v1 *event, void *user_data)
{
    (void)user_data;
    if (!event) return CANOPUS_UI_OK;
    if (event->type != CANOPUS_UI_EVENT_ACTIVATE &&
        event->type != CANOPUS_UI_EVENT_VALUE_CHANGED) {
        return CANOPUS_UI_OK;
    }

    g_core.ui_ctx = ui;
    if (event->event_id == CORE_EV_TOGGLE_SPRING_ANIM) {
        if (g_mvg.spring_anim_enabled) {
            g_mvg.spring_anim_enabled = 0u;
            mvg_spring_hook_remove();
        } else {
            g_mvg.spring_anim_enabled = 1u;
            g_mvg.spring_retry_ticks = 0u;
            (void)mvg_spring_hook_install();
        }
    } else if (event->event_id == CORE_EV_TOGGLE_MEDIA_ISLAND) {
        if (g_mvg.media_island_enabled) {
            g_mvg.media_island_enabled = 0u;
            if (g_mvg.pill_is_media_mode) mvg_island_set_state(MVG_ISLAND_HIDDEN);
        } else {
            g_mvg.media_island_enabled = 1u;
            g_mvg.media_dismissed = 0u;
        }
    } else if (event->event_id == CORE_EV_TOGGLE_STATUS_ISLAND) {
        g_mvg.status_island_enabled = g_mvg.status_island_enabled ? 0u : 1u;
        g_mvg.status_island_inited = 0u;
    } else if (event->event_id == CORE_EV_TEST_MEDIA_ISLAND) {
        const uint8_t *info = CALL_FW(fn_get_active_music_info_t, FW_GET_ACTIVE_MUSIC_INFO)();
        int has_real = (mvg_ptr_valid(info) && info[1] != '\0');
        const char *st = has_real ? (const char *)(info + 1u) : "晴天 - 周杰伦";
        const char *sa = (has_real && info[0x41u] != '\0') ? (const char *)(info + 0x41u) : "HyperIsland 2.0 媒体播控";
        uint8_t playing = has_real ? ((info[0] == MVG_MEDIA_STATE_PLAYING) ? 1u : 0u) : 1u;
        (void)mvg_show_media_island(st, sa, playing, 1u);
    } else if (event->event_id == CORE_EV_TOGGLE_SYS_NOTIFY) {
        if (g_mvg.sys_notify_island_enabled) {
            g_mvg.sys_notify_island_enabled = 0u;
            mvg_notify_hook_remove();
        } else {
            g_mvg.sys_notify_island_enabled = 1u;
            g_mvg.notify_retry_ticks = 0u;
            (void)mvg_notify_hook_install();
        }
    } else if (event->event_id == CORE_EV_TEST_PILL) {
        (void)mvg_show_island_ex(
            "微信: 晚上七点老地方见面，顺便把方案...",
            "微信 · 产品讨论群",
            "晚上七点老地方见面，顺便把 HyperOS 4 超级岛的方案最终版带过来一起过一下。刚才已经把长文通知自动截断和点击展开滚动阅读都加上了，原通知中心记录也会完整保留，下滑可以继续看后面的完整内容。",
            5000u, 0x34D399u, -1, 0u,
            (o65m_mvg_pill_cb_t)0, (void *)0);
    } else if (event->event_id == CORE_EV_PREVIEW_GLASS) {
        fg_open_preview();
    } else if (event->event_id == CORE_EV_TOGGLE_SYS_HOOK) {
        g_fg.sys_hook_enabled = g_fg.sys_hook_enabled ? 0u : 1u;
        g_fg.last_capture_ms = 0u;
    } else if (event->event_id == CORE_EV_TOGGLE_CC_BLUR) {
        if (g_fg.cc_blur_enabled) {
            g_fg.cc_blur_enabled = 0u;
            fg_cc_bg_detach();
        } else {
            g_fg.cc_blur_enabled = 1u;
            g_fg.cc_bg_last_ms = 0u;
        }
    } else if (event->event_id == CORE_EV_CYCLE_RADIUS) {
        if (g_fg.radius <= 3u) g_fg.radius = 6u;
        else if (g_fg.radius <= 6u) g_fg.radius = 10u;
        else g_fg.radius = 3u;
        g_fg.last_capture_ms = 0u;
        g_fg.cc_bg_last_ms = 0u;
    } else if (event->event_id == CORE_EV_TOGGLE_SYS_EV) {
        if (g_mvg.sys_events_enabled) {
            g_mvg.sys_events_enabled = 0u;
            mvg_uorb_close_all();
        } else {
            g_mvg.sys_events_enabled = 1u;
            mvg_uorb_open_all();
        }
    } else if (event->event_id == CORE_EV_DEMO_MORPH) {
        mvg_open_demo(MVG_MODE_LIQUID_PILL);
    } else if (event->event_id == CORE_EV_CLEAR_NOTIFY) {
        nb_subsys_clear_all();
    } else if (event->event_id == CORE_EV_REFRESH_HRV) {
        core_hrv_refresh(ctx);
    }
    return core_render_ui(ctx, ui);
}

static int32_t core_ui_on_back(const struct canopus_context_v1 *ctx,
                               struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)ctx; (void)ui; (void)user_data;
    fg_close_preview();
    mvg_close_demo();
    return 1;
}

static void core_ui_on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)ctx; (void)user_data;
    fg_close_preview();
    mvg_close_demo();
    g_core.ui_open = 0u;
    g_core.ui_ctx  = (struct canopus_ui_context_v1 *)0;
}

static const struct canopus_ui_entry_v1 s_core_ui_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "HyperOS 4 核心引擎",
    core_ui_on_open,
    core_ui_on_event,
    core_ui_on_back,
    core_ui_on_close,
    0,
    0u,
    0,
    0,
};

/* --------------------------------------------------------------------------
 * Canopus Module Lifecycle
 * -------------------------------------------------------------------------- */
static void core_ensure_init(const struct canopus_context_v1 *ctx)
{
    if (!g_core.initialized) {
        g_core.shared_timer_id = -1;
        g_core.ui_open = 0u;
        g_core.initialized = 1u;
    }
    g_core.ctx = ctx;
    fg_subsys_ensure_init(ctx);
    mvg_subsys_ensure_init(ctx);
    nb_subsys_ensure_init(ctx);
}

static int32_t core_prepare(const struct canopus_context_v1 *ctx)
{
    core_ensure_init(ctx);
    return 0;
}

static int32_t core_activate(const struct canopus_context_v1 *ctx)
{
    core_ensure_init(ctx);
    if (ctx && ctx->ui && ctx->ui->set_entry) {
        (void)ctx->ui->set_entry(ctx, &s_core_ui_entry);
    }
    /* Runtime conflict-yield guard: never double-hook S: or clobber legacy ABI if standalone module is active */
    g_core.conflict_fg  = core_path_exists(ctx, O65M_FG_ABI_PATH);
    g_core.conflict_mvg = core_path_exists(ctx, O65M_MVG_ABI_PATH);

    core_fw_ver_refresh(ctx);

    /* Activate subsystems in dependency order: Glass -> Motion -> NotifyBridge */
    if (!g_core.conflict_fg) fg_subsys_activate(ctx);
    if (!g_core.conflict_mvg) mvg_subsys_activate(ctx);
    nb_subsys_activate(ctx);
    mass_gc_subsys_activate(ctx);
    shot_subsys_activate(ctx);

    /* Single shared 500 ms foreground timer for all three subsystems */
    if (ctx && ctx->time && ctx->time->timer_create && ctx->time->timer_start) {
        if (g_core.shared_timer_id < 0) {
            g_core.shared_timer_id = ctx->time->timer_create(
                ctx, O65M_CORE_TICK_MS, 1, core_on_shared_tick, (void *)0);
            if (g_core.shared_timer_id >= 0) {
                (void)ctx->time->timer_start(ctx, g_core.shared_timer_id);
            }
        }
    }
    return 0;
}

static int32_t core_deactivate(const struct canopus_context_v1 *ctx)
{
    if (g_core.shared_timer_id >= 0 && ctx && ctx->time) {
        if (ctx->time->timer_stop) (void)ctx->time->timer_stop(ctx, g_core.shared_timer_id);
        if (ctx->time->timer_destroy) (void)ctx->time->timer_destroy(ctx, g_core.shared_timer_id);
        g_core.shared_timer_id = -1;
    }
    shot_subsys_deactivate(ctx);
    mass_gc_subsys_deactivate(ctx);
    nb_subsys_deactivate(ctx);
    if (!g_core.conflict_mvg) mvg_subsys_deactivate(ctx);
    if (!g_core.conflict_fg) fg_subsys_deactivate(ctx);
    g_core.conflict_fg = 0u;
    g_core.conflict_mvg = 0u;
    if (ctx && ctx->ui && ctx->ui->set_entry) {
        (void)ctx->ui->set_entry(ctx, (const struct canopus_ui_entry_v1 *)0);
    }
    return 0;
}

static int32_t core_stop(const struct canopus_context_v1 *ctx)
{
    return core_deactivate(ctx);
}

static int32_t core_query(struct canopus_status_writer_v1 *writer)
{
    (void)writer;
    return 0;
}

static struct canopus_module_descriptor_v1 s_core_descriptor = {
    sizeof(struct canopus_module_descriptor_v1),
    CANOPUS_ABI_MAJOR,
    CANOPUS_ABI_MINOR,
    0u,
    O65M_CORE_MODULE_ID,
    O65M_CORE_MODULE_VERSION,
    "o65m-core-o65m",
    "",
    core_prepare,
    core_activate,
    core_deactivate,
    core_stop,
    core_query,
    0,
    0,
};

static int core_register_self(const struct canopus_context_v1 *ctx)
{
    const char *tid = CANOPUS_TARGET_ID;
    uint32_t i = 0u;
    while (tid[i] != '\0' && i + 1u < (uint32_t)sizeof(s_core_descriptor.target_id)) {
        s_core_descriptor.target_id[i] = (uint8_t)tid[i];
        i++;
    }
    s_core_descriptor.target_id[i] = 0u;
    return canopus_module_register(ctx, &s_core_descriptor);
}

__attribute__((constructor)) static void canopus_module_entry(
    const struct canopus_context_v1 *ctx)
{
    (void)core_register_self(ctx);
}

#ifdef CANOPUS_SUP_ET_REL_ENTRY
int module_initialize(void *modinfo);
int __attribute__((used)) module_initialize(void *modinfo)
{
    (void)modinfo;
    return core_register_self((const struct canopus_context_v1 *)0);
}
#endif
