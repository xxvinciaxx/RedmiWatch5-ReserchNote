/*
 * motion_vg.c — REDMI Watch 5 eSIM (o65m, FW 3.110.078)
 * VelaMotion v0.2.0: Interruptible Spring Physics + Vivante VG-Lite Hardware
 * Vector Morphing (.vmot) + Liquid Glass Motion Engine (Canopus ABI v2)
 *
 * Zero firmware binary patch, zero libc, zero libm, zero malloc.
 * Built to outperform Rive on MCU + VG-Lite wearables:
 *   - Hardware antialiased cubic-Bezier vector morphing on Vivante VG-Lite GPU
 *   - Interruptible damped spring physics (60 FPS / 16ms LVGL timer)
 *   - Seamless fusion with `frosted-glass-o65m` (/tmp/frosted_glass.abi)
 *   - Shared runtime ABI at /tmp/motion_vg.abi for other Canopus modules
 *   - QuickApp file bridge at /tmp/motion_req.txt for Liquid Glass Dynamic Pills
 */

#include <stdint.h>
#include <stddef.h>

#include "canopus_module_entry.h"
#include "canopus_ui.h"
#include "canopus_target_config.h"
#include "o65m_vg_lite.h"
#include "o65m_frosted_glass.h"
#include "o65m_motion_vg.h"
#include "vmot_demos.h"
#include "motion_backdrop.h"

#define MVG_MODULE_ID               "motion_vg"
#define MVG_MODULE_VERSION          "0.4.0"
#define MVG_NUTTX_O_RDONLY_NONBLOCK 0x0041
#define MVG_NO_EVENTS_PATH          "/data/no_motion_events"
#define MVG_HR_ALERT_BPM            150u
#define MVG_HR_ALERT_COOLDOWN_MS    120000u

#ifndef CANOPUS_TARGET_ID
#define CANOPUS_TARGET_ID "redmi-watch-5-esim-3.110.078"
#endif

/* --------------------------------------------------------------------------
 * Verified o65m 3.110.078 LVGL v9 Thumb-2 Addresses (base 0x605C0000)
 * -------------------------------------------------------------------------- */
#ifndef FW_LV_LAYER_TOP
#define FW_LV_LAYER_TOP                0x609b91d9u
#endif
#ifndef FW_LV_OBJ_CREATE
#define FW_LV_OBJ_CREATE               0x609ae2b9u
#endif
#ifndef FW_LV_OBJ_DELETE
#define FW_LV_OBJ_DELETE               0x609b6d41u
#endif
#ifndef FW_LV_OBJ_SET_SIZE
#define FW_LV_OBJ_SET_SIZE             0x609af875u
#endif
#ifndef FW_LV_OBJ_ALIGN
#define FW_LV_OBJ_ALIGN                0x609afaadu
#endif
#ifndef FW_LV_OBJ_ADD_FLAG
#define FW_LV_OBJ_ADD_FLAG             0x609ae2d9u
#endif
#ifndef FW_LV_OBJ_CLEAR_FLAG
#define FW_LV_OBJ_CLEAR_FLAG           0x609ae385u
#endif
#ifndef FW_LV_OBJ_ADD_EVENT_CB
#define FW_LV_OBJ_ADD_EVENT_CB         0x609af391u
#endif
#ifndef FW_LV_OBJ_SET_LOCAL_STYLE_PROP
#define FW_LV_OBJ_SET_LOCAL_STYLE_PROP 0x609b53b1u
#endif
#ifndef FW_LV_OBJ_REMOVE_STYLE_ALL
#define FW_LV_OBJ_REMOVE_STYLE_ALL     0x609b50d1u
#endif
#ifndef FW_LV_OBJ_INVALIDATE
#define FW_LV_OBJ_INVALIDATE           0x609b07f1u
#endif
#ifndef FW_LV_IMAGE_CREATE
#define FW_LV_IMAGE_CREATE             0x60aa214du
#endif
#ifndef FW_LV_IMAGE_SET_SRC
#define FW_LV_IMAGE_SET_SRC            0x60aa2655u
#endif
#ifndef FW_LV_LABEL_CREATE
#define FW_LV_LABEL_CREATE             0x60aa3509u
#endif
#ifndef FW_LV_LABEL_SET_TEXT
#define FW_LV_LABEL_SET_TEXT           0x60aa40b5u
#endif
#ifndef FW_LV_EVENT_GET_CODE
#define FW_LV_EVENT_GET_CODE           0x60a5d931u
#endif
#ifndef FW_LV_TIMER_CREATE
#define FW_LV_TIMER_CREATE             0x60a616f5u
#endif
#ifndef FW_LV_TIMER_DEL
#define FW_LV_TIMER_DEL                0x60a61769u
#endif
#ifndef FW_LVX_STYLE_APPLY
#define FW_LVX_STYLE_APPLY             0x60b4a5bdu
#endif
#ifndef FW_STYLE_MISANS_MEDIUM_24
#define FW_STYLE_MISANS_MEDIUM_24      0x61ba5290u /* MiSans-Demibold 24px full CJK (font_idx=0) */
#endif

#define MVG_FRAME_MS                   16u   /* 60 FPS target */
#define MVG_IPC_POLL_MS                500u

#define MVG_ALIGN_TOP_MID              2u
#define MVG_ALIGN_BOTTOM_MID           5u
#define MVG_ALIGN_CENTER               9u
#define MVG_FLAG_CLICKABLE             (1u << 1)
#define MVG_FLAG_SCROLLABLE            (1u << 4)
#define MVG_EVENT_CLICKED              7u
#define MVG_STYLE_RADIUS               12u
#define MVG_STYLE_BG_COLOR             28u
#define MVG_STYLE_BG_OPA               29u
#define MVG_STYLE_TEXT_COLOR           88u
#define MVG_MAX_DRAW_SLOTS             16u

#define MVG_LV_IMG_MAGIC               0x19u
#define MVG_LV_CF_ARGB8888             0x10u
#define MVG_LV_IMG_FLAGS_ZERO_COPY     (0x0001u | 0x0002u) /* PREMULTIPLIED | MODIFIABLE */

/* Canopus Manager UI Event IDs */
#define EV_DEMO_LIQUID_PILL            501u
#define EV_DEMO_MORPH_TOGGLES          502u
#define EV_DEMO_DYNAMIC_TOAST          503u
#define EV_DEMO_BREATH_VIZ             504u
#define EV_TOGGLE_SYS_EVENTS           505u

#define MVG_MODE_NONE                  0u
#define MVG_MODE_LIQUID_PILL           1u
#define MVG_MODE_MORPH_TOGGLES         2u
#define MVG_MODE_BREATH_VIZ            3u
#define MVG_MODE_GAUGE_VIZ             4u

#define MVG_RGBA(r, g, b, a) \
    (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(r))
#define MVG_RGB_TO_BGRA(rgb, a) \
    MVG_RGBA(((rgb) >> 16) & 0xFFu, ((rgb) >> 8) & 0xFFu, (rgb) & 0xFFu, (a))

#define CALL_FW(type, addr) ((type)(uintptr_t)(addr))

typedef void *(*fn_lv_layer_top_t)(void *);
typedef void *(*fn_lv_obj_create_t)(void *, const void *);
typedef void  (*fn_lv_obj_delete_t)(void *);
typedef void  (*fn_lv_obj_set_size_t)(void *, int32_t, int32_t);
typedef void  (*fn_lv_obj_align_t)(void *, uint32_t, int32_t, int32_t);
typedef void  (*fn_lv_obj_flag_t)(void *, uint32_t);
typedef void *(*fn_lv_obj_add_event_cb_t)(void *, void *, uint32_t, void *);
typedef void  (*fn_lv_obj_set_local_style_prop_t)(void *, uint32_t, uint32_t, uint32_t);
typedef void  (*fn_lv_obj_remove_style_all_t)(void *);
typedef void  (*fn_lv_obj_invalidate_t)(void *);
typedef void *(*fn_lv_image_create_t)(void *, const void *);
typedef void  (*fn_lv_image_set_src_t)(void *, const void *);
typedef void *(*fn_lv_label_create_t)(void *, const void *);
typedef void  (*fn_lv_label_set_text_t)(void *, const char *);
typedef uint32_t (*fn_lv_event_get_code_t)(void *);
typedef void *(*fn_lv_timer_create_t)(void (*)(void *), uint32_t, void *);
typedef void  (*fn_lv_timer_del_t)(void *);
typedef void  (*fn_lvx_style_apply_t)(void *, const void *);

typedef struct {
    uint32_t magic : 8;
    uint32_t cf    : 8;
    uint32_t flags : 16;
    uint32_t w     : 16;
    uint32_t h     : 16;
    uint32_t stride: 16;
    uint32_t rsv2  : 16;
    uint32_t data_size;
    const uint8_t *data;
    const void *reserved;
    const void *reserved_2;
} mvg_lv_image_dsc_t;

typedef struct {
    const struct canopus_context_v1 *ctx;
    struct canopus_ui_context_v1    *ui_ctx;
    uint32_t                         initialized;
    uint32_t                         ui_open;

    /* Telemetry */
    uint32_t                         last_frame_ms;
    uint32_t                         peak_frame_ms;
    uint32_t                         over_budget;
    uint32_t                         draw_errors;
    int32_t                          last_rc_clear;
    int32_t                          last_rc_draw;
    int32_t                          last_rc_finish;
    uint32_t                         frame_count;
    uint32_t                         ipc_count;
    uint32_t                         has_frosted;

    /* Active interactive GPU overlay */
    uint32_t                         demo_mode;
    uint32_t                         toggled;
    void                            *overlay_root;
    void                            *backdrop_img;
    void                            *overlay_img;
    void                            *overlay_lbl;
    void                            *anim_timer;
    uint32_t                         last_tick_ms;

    /* Dynamic Pill toast overlay */
    void                            *pill_root;
    void                            *pill_box;
    void                            *pill_inner;
    void                            *pill_timer;
    o65m_spring_t                    pill_spring;
    uint32_t                         pill_last_ms;
    uint32_t                         pill_remaining_ms;
    uint32_t                         pill_closing;
    uint32_t                         pill_id_seq;
    uint32_t                         pill_active_id;
    uint8_t                          pill_persistent;
    void                            *pill_label;
    o65m_mvg_pill_cb_t               pill_cb;
    void                            *pill_cb_ud;

    /* VG-Lite hardware buffers & per-draw static path/matrix slots */
    vg_lite_buffer_t                 gpu_buf;
    uint32_t                         gpu_allocated;
    mvg_lv_image_dsc_t               img_dsc;
    vg_lite_buffer_t                 backdrop_buf;
    uint32_t                         backdrop_buf_allocated;
    mvg_lv_image_dsc_t               backdrop_dsc;
    uint32_t                         path_slots[MVG_MAX_DRAW_SLOTS][O65M_VMOT_SLOT_WORDS];
    vg_lite_path_t                   path_objs[MVG_MAX_DRAW_SLOTS];
    vg_lite_matrix_t                 mat_slots[MVG_MAX_DRAW_SLOTS];
    uint32_t                         draw_slot;

    /* Springs for demos */
    o65m_spring_t                    sp_expand;
    o65m_spring_t                    sp_morph0;
    o65m_spring_t                    sp_morph1;
    o65m_spring_t                    sp_morph2;

    /* Optional 108x128 frosted backdrop cache (55 KB) */
    uint8_t                          backdrop_bgra[O65M_FG_DEFAULT_W * O65M_FG_DEFAULT_H * 4u];
    uint32_t                         backdrop_valid;

    /* HyperOS 4 Breath Visualizer state */
    uint32_t                         br_inhale_ms;
    uint32_t                         br_hold_ms;
    uint32_t                         br_exhale_ms;
    uint32_t                         br_total_ms;
    uint32_t                         br_elapsed_ms;
    uint32_t                         br_phase;        /* 0:inhale 1:hold 2:exhale 3:done */
    uint32_t                         br_phase_ms;
    uint32_t                         br_paused;
    uint32_t                         br_last_sec_lbl;

    /* HyperOS 4 Gauge / Telemetry Card state */
    char                             gz_title[36];
    uint32_t                         gz_hero_pct;
    uint32_t                         gz_accent_bgra;
    uint8_t                          gz_bars[4];
    uint32_t                         gz_colors[4];

    /* System-event Dynamic Pill (uORB: battery_state0 / algo_heartrate5 / screen_status0) */
    uint32_t                         sys_events_enabled;
    uint32_t                         sys_pill_count;
    int32_t                          fd_screen;
    int32_t                          fd_battery;
    int32_t                          fd_hr;
    int32_t                          prev_charging;
    uint32_t                         chg_pill_due_ms;
    uint32_t                         chg_pill_state;
    uint32_t                         screen_on;
    uint32_t                         last_hr_bpm;
    uint32_t                         last_hr_pill_ms;
    uint32_t                         uorb_retry_ticks;

    /* QuickApp IPC timer */
    int32_t                          ipc_timer_id;
} mvg_state_t;

typedef char mvg_assert_path_size_t[(sizeof(vg_lite_path_t) == 0x48u) ? 1 : -1];
static mvg_state_t g_mvg;

/* --------------------------------------------------------------------------
 * Zero-libc helpers
 * -------------------------------------------------------------------------- */
static void mvg_dcache_clean_invalidate(const void *addr, uint32_t len)
{
#if defined(__arm__) || defined(__thumb__)
    volatile uint32_t *dccimvac = (volatile uint32_t *)(uintptr_t)0xE000EF70u;
    uint32_t a, end;
    if (!addr || len == 0u) return;
    a   = (uint32_t)(uintptr_t)addr & ~31u;
    end = ((uint32_t)(uintptr_t)addr + len + 31u) & ~31u;
    __asm__ volatile ("dsb sy" ::: "memory");
    for (; a < end; a += 32u) {
        *dccimvac = a;
    }
    __asm__ volatile ("dsb sy\n\tisb" ::: "memory");
#else
    (void)addr;
    (void)len;
#endif
}

static void mvg_zero(void *dst, uint32_t n)
{
    uint8_t *p = (uint8_t *)dst;
    uint32_t i;
    for (i = 0u; i < n; i++) p[i] = 0u;
}

static uint32_t mvg_strlen(const char *s)
{
    uint32_t n = 0u;
    if (!s) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

static uint32_t mvg_append_str(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (!dst || cap == 0u || !src) return pos;
    while (src[i] != '\0' && pos + 1u < cap) dst[pos++] = src[i++];
    dst[pos] = '\0';
    return pos;
}

static uint32_t mvg_append_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
{
    char tmp[16];
    uint32_t n = 0u;
    if (val == 0u) tmp[n++] = '0';
    else {
        while (val > 0u && n < sizeof(tmp)) {
            tmp[n++] = (char)('0' + (val % 10u));
            val /= 10u;
        }
    }
    while (n > 0u && pos + 1u < cap) dst[pos++] = tmp[--n];
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static uint32_t mvg_now_ms(void)
{
    if (g_mvg.ctx && g_mvg.ctx->time && g_mvg.ctx->time->monotonic_ms) {
        return g_mvg.ctx->time->monotonic_ms(g_mvg.ctx);
    }
    return 0u;
}

static void mvg_mat_identity(vg_lite_matrix_t *m)
{
    mvg_zero(m, (uint32_t)sizeof(*m));
    m->m[0][0] = 1.0f;
    m->m[1][1] = 1.0f;
    m->m[2][2] = 1.0f;
}

static void mvg_mat_translate_scale(vg_lite_matrix_t *m, float tx, float ty, float sx, float sy)
{
    mvg_zero(m, (uint32_t)sizeof(*m));
    m->m[0][0] = sx;
    m->m[1][1] = sy;
    m->m[0][2] = tx;
    m->m[1][2] = ty;
    m->m[2][2] = 1.0f;
}

static int32_t mvg_write_file_all(const char *path, const void *data, uint32_t len)
{
    int32_t fd;
    if (!g_mvg.ctx || !g_mvg.ctx->fs || !g_mvg.ctx->fs->open ||
        !g_mvg.ctx->fs->write || !g_mvg.ctx->fs->close || !path || !data) return -1;
    fd = g_mvg.ctx->fs->open(
        g_mvg.ctx, path,
        CANOPUS_FS_WRITE | CANOPUS_FS_CREATE | CANOPUS_FS_TRUNC);
    if (fd < 0) return -2;
    uint32_t off = 0u;
    while (off < len) {
        int32_t written = g_mvg.ctx->fs->write(g_mvg.ctx, fd, (const uint8_t *)data + off, len - off);
        if (written <= 0 || (uint32_t)written > len - off) break;
        off += (uint32_t)written;
    }
    (void)g_mvg.ctx->fs->close(g_mvg.ctx, fd);
    return off == len ? 0 : -3;
}

/* --------------------------------------------------------------------------
 * Core Shared ABI v1 Implementations (VG-Lite Hardware Primitives)
 * -------------------------------------------------------------------------- */
static int32_t mvg_api_draw_vmot(vg_lite_buffer_t *target,
                                 const uint8_t *vmot_data, uint32_t vmot_len,
                                 float t, vg_lite_matrix_t *matrix,
                                 vg_lite_color_t color, vg_lite_blend_t blend)
{
    uint32_t slot;
    vg_lite_path_t *path;
    vg_lite_matrix_t *mat;
    uint32_t plen;

    if (!target || !vmot_data) return -1;
    slot = g_mvg.draw_slot % MVG_MAX_DRAW_SLOTS;
    path = &g_mvg.path_objs[slot];
    mat  = &g_mvg.mat_slots[slot];

    plen = o65m_vmot_eval_to_vg_path(vmot_data, vmot_len, t,
                                     g_mvg.path_slots[slot],
                                     (uint32_t)sizeof(g_mvg.path_slots[slot]));
    if (plen == 0u) return -2;
    g_mvg.draw_slot++;

    mvg_zero(path, (uint32_t)sizeof(*path));
    path->bounding_box[0] = -128.0f;
    path->bounding_box[1] = -128.0f;
    path->bounding_box[2] = 256.0f;
    path->bounding_box[3] = 256.0f;
    path->quality         = VG_LITE_HIGH;
    path->format          = VG_LITE_FP32;
    path->path_length     = plen;
    path->path            = g_mvg.path_slots[slot];
    path->path_changed    = 1;
    path->pdata_internal  = 0;
    path->path_type       = VG_LITE_DRAW_FILL_PATH;
    path->add_end         = 0u;

    if (matrix) {
        *mat = *matrix;
    } else {
        mvg_mat_identity(mat);
    }
    const o65m_vmot_header_t *hdr = (const o65m_vmot_header_t *)vmot_data;
    vg_lite_fill_t fill = (hdr->flags & 1u) ? VG_LITE_FILL_EVEN_ODD : VG_LITE_FILL_NON_ZERO;
    mvg_dcache_clean_invalidate(g_mvg.path_slots[slot], plen);
    mvg_dcache_clean_invalidate(path, (uint32_t)sizeof(*path));
    mvg_dcache_clean_invalidate(mat, (uint32_t)sizeof(*mat));
    (void)o65m_vg_lite_set_scissor(0, 0, target->width, target->height);
    return (int32_t)o65m_vg_lite_draw(target, path, fill, mat, blend, color);
}

static int32_t mvg_api_draw_capsule(vg_lite_buffer_t *target,
                                    float x, float y, float w, float h, float r,
                                    vg_lite_color_t fill_color, vg_lite_blend_t blend)
{
    uint32_t slot;
    vg_lite_path_t *path;
    vg_lite_matrix_t *mat;
    uint32_t plen;

    if (!target || w <= 0.0f || h <= 0.0f) return -1;
    slot = g_mvg.draw_slot % MVG_MAX_DRAW_SLOTS;
    path = &g_mvg.path_objs[slot];
    mat  = &g_mvg.mat_slots[slot];

    plen = o65m_vg_build_capsule(g_mvg.path_slots[slot],
                                 (uint32_t)sizeof(g_mvg.path_slots[slot]),
                                 x, y, w, h, r);
    if (plen == 0u) return -2;
    g_mvg.draw_slot++;

    mvg_zero(path, (uint32_t)sizeof(*path));
    path->bounding_box[0] = x - 2.0f;
    path->bounding_box[1] = y - 2.0f;
    path->bounding_box[2] = x + w + 2.0f;
    path->bounding_box[3] = y + h + 2.0f;
    path->quality         = VG_LITE_HIGH;
    path->format          = VG_LITE_FP32;
    path->path_length     = plen;
    path->path            = g_mvg.path_slots[slot];
    path->path_changed    = 1;
    path->pdata_internal  = 0;
    path->path_type       = VG_LITE_DRAW_FILL_PATH;
    path->add_end         = 0u;

    mvg_mat_identity(mat);
    mvg_dcache_clean_invalidate(g_mvg.path_slots[slot], plen);
    mvg_dcache_clean_invalidate(path, (uint32_t)sizeof(*path));
    mvg_dcache_clean_invalidate(mat, (uint32_t)sizeof(*mat));
    (void)o65m_vg_lite_set_scissor(0, 0, target->width, target->height);
    return (int32_t)o65m_vg_lite_draw(target, path, VG_LITE_FILL_NON_ZERO, mat, blend, fill_color);
}

/* --------------------------------------------------------------------------
 * Dynamic Liquid-Glass Pill Toast (lv_layer_top + Interruptible Spring)
 * -------------------------------------------------------------------------- */
static void mvg_close_pill(void)
{
    if (g_mvg.pill_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_mvg.pill_timer);
        g_mvg.pill_timer = (void *)0;
    }
    if (g_mvg.pill_root) {
        CALL_FW(fn_lv_obj_delete_t, FW_LV_OBJ_DELETE)(g_mvg.pill_root);
        g_mvg.pill_root  = (void *)0;
        g_mvg.pill_box   = (void *)0;
        g_mvg.pill_inner = (void *)0;
        g_mvg.pill_label = (void *)0;
    }
    g_mvg.pill_persistent = 0u;
}

static void mvg_pill_tick(void *timer)
{
    uint32_t now = mvg_now_ms();
    int active;
    float p;
    int32_t w, h, y;

    (void)timer;
    if (!g_mvg.pill_box) {
        mvg_close_pill();
        return;
    }
    uint32_t elapsed = now - g_mvg.pill_last_ms;
    g_mvg.pill_last_ms = now;
    if (!elapsed) elapsed = MVG_FRAME_MS;
    if (!g_mvg.pill_closing && !g_mvg.pill_persistent && elapsed >= g_mvg.pill_remaining_ms) {
        g_mvg.pill_closing = 1u;
        o65m_spring_retarget(&g_mvg.pill_spring, 0.0f);
    } else if (!g_mvg.pill_closing) {
        if (!g_mvg.pill_persistent) g_mvg.pill_remaining_ms -= elapsed;
        if (g_mvg.pill_spring.value == 1.0f && g_mvg.pill_spring.velocity == 0.0f) return;
    }

    active = o65m_spring_step(&g_mvg.pill_spring, (float)elapsed * 0.001f);
    p = g_mvg.pill_spring.value;
    if (p < 0.0f) p = 0.0f;

    w = (int32_t)(90.0f + p * 230.0f);
    h = (int32_t)(32.0f + p * 34.0f);
    y = (int32_t)(-48.0f + p * 74.0f);
    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_mvg.pill_box, w, h);
    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_mvg.pill_box, MVG_ALIGN_TOP_MID, 0, y);
    if (g_mvg.pill_inner) {
        int32_t iw = (w > 4) ? (w - 4) : w;
        int32_t ih = (h > 4) ? (h - 4) : h;
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_mvg.pill_inner, iw, ih);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_mvg.pill_inner, MVG_ALIGN_CENTER, 0, 0);
    }

    if (g_mvg.pill_closing && !active) {
        mvg_close_pill();
    }
}

static int32_t mvg_api_show_pill(const char *text, uint32_t duration_ms)
{
    void *top;
    void *box;
    void *inner;
    void *lbl;

    if (!text) text = "VelaMotion";
    if (duration_ms < 600u) duration_ms = 2200u;
    if (duration_ms > 10000u) duration_ms = 10000u;

    mvg_close_pill();
    top = CALL_FW(fn_lv_layer_top_t, FW_LV_LAYER_TOP)((void *)0);
    if (!top) return -1;

    /* Outer specular rim pill (uses ONLY hardware-verified LVGL style prop IDs) */
    box = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(top, (const void *)0);
    if (!box) return -2;
    g_mvg.pill_root = box;
    g_mvg.pill_box  = box;

    CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(box);
    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(box, 90, 32);
    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(box, MVG_ALIGN_TOP_MID, 0, -48);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(box, MVG_STYLE_RADIUS, 34u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(box, MVG_STYLE_BG_COLOR, 0x58C8FFu, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(box, MVG_STYLE_BG_OPA, 185u, 0u);

    /* Inner dark translucent glass pill */
    inner = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(box, (const void *)0);
    if (inner) {
        g_mvg.pill_inner = inner;
        CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(inner);
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(inner, 86, 28);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(inner, MVG_ALIGN_CENTER, 0, 0);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(inner, MVG_STYLE_RADIUS, 32u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(inner, MVG_STYLE_BG_COLOR, 0x162030u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(inner, MVG_STYLE_BG_OPA, 235u, 0u);
    }

    lbl = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(inner ? inner : box, (const void *)0);
    if (!lbl) { mvg_close_pill(); return -4; }
    g_mvg.pill_label = lbl;
    {
        CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(
            lbl, (const void *)(uintptr_t)FW_STYLE_MISANS_MEDIUM_24);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            lbl, MVG_STYLE_TEXT_COLOR, 0xFFFFFFu, 0u);
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(lbl, text);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(lbl, MVG_ALIGN_CENTER, 0, 0);
    }

    o65m_spring_init(&g_mvg.pill_spring, 0.0f, O65M_SPRING_LIQUID);
    o65m_spring_retarget(&g_mvg.pill_spring, 1.0f);
    o65m_spring_impulse(&g_mvg.pill_spring, 2.5f);
    g_mvg.pill_closing   = 0u;
    g_mvg.pill_last_ms = mvg_now_ms();
    g_mvg.pill_remaining_ms = duration_ms;
    g_mvg.pill_timer = CALL_FW(fn_lv_timer_create_t, FW_LV_TIMER_CREATE)(
        mvg_pill_tick, MVG_FRAME_MS, (void *)0);
    if (!g_mvg.pill_timer) {
        mvg_close_pill();
        return -3;
    }
    return 0;
}


#define MVG_PILL_LV_EVENT_CLICKED 7u

static void mvg_pill_format_text(char *dst, uint32_t cap,
                                 const char *title, const char *subtitle)
{
    uint32_t pos = 0u;
    if (!title) title = "通知";
    pos = mvg_append_str(dst, pos, cap, title);
    if (subtitle && subtitle[0] != '\0') {
        pos = mvg_append_str(dst, pos, cap, " · ");
        (void)mvg_append_str(dst, pos, cap, subtitle);
    }
}

static void mvg_pill_on_click(void *lv_event)
{
    o65m_mvg_pill_cb_t cb = g_mvg.pill_cb;
    void *ud = g_mvg.pill_cb_ud;
    uint32_t pid = g_mvg.pill_active_id;
    (void)lv_event;

    g_mvg.pill_cb = 0;
    g_mvg.pill_cb_ud = 0;
    mvg_close_pill();
    if (cb) {
        cb(pid, O65M_MVG_PILL_EV_TAP, ud);
    }
}

static int32_t mvg_api_show_pill_ex(const o65m_mvg_pill_opts_t *opts)
{
    static char s_pill_buf[128];
    uint32_t dur;
    int32_t rc;

    if (!opts || !opts->title) return -1;
    mvg_pill_format_text(s_pill_buf, sizeof(s_pill_buf), opts->title, opts->subtitle);
    dur = (opts->duration_ms == 0u) ? 10000u : opts->duration_ms;
    rc = mvg_api_show_pill(s_pill_buf, dur);
    if (rc != 0) return rc;

    g_mvg.pill_id_seq++;
    if (g_mvg.pill_id_seq == 0u) g_mvg.pill_id_seq = 1u;
    g_mvg.pill_active_id  = g_mvg.pill_id_seq;
    g_mvg.pill_persistent = (opts->duration_ms == 0u) ? 1u : 0u;
    g_mvg.pill_cb         = opts->cb;
    g_mvg.pill_cb_ud      = opts->user_data;

    if (opts->accent_rgb != 0u && g_mvg.pill_box) {
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            g_mvg.pill_box, MVG_STYLE_BG_COLOR, opts->accent_rgb & 0xFFFFFFu, 0u);
    }
    if (g_mvg.pill_box && opts->cb) {
        CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            g_mvg.pill_box, mvg_pill_on_click, MVG_PILL_LV_EVENT_CLICKED, (void *)0);
    }
    return (int32_t)g_mvg.pill_active_id;
}

static int32_t mvg_api_update_pill_text(uint32_t pill_id,
                                        const char *title, const char *subtitle)
{
    static char s_upd_buf[128];
    if (pill_id == 0u || pill_id != g_mvg.pill_active_id || !g_mvg.pill_label) {
        return -1;
    }
    mvg_pill_format_text(s_upd_buf, sizeof(s_upd_buf), title, subtitle);
    CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.pill_label, s_upd_buf);
    return 0;
}

static int32_t mvg_api_dismiss_pill(uint32_t pill_id)
{
    if (pill_id != 0u && pill_id != g_mvg.pill_active_id) return -1;
    g_mvg.pill_cb = 0;
    g_mvg.pill_cb_ud = 0;
    mvg_close_pill();
    return 0;
}

static uint32_t mvg_api_get_last_frame_us(void) { return g_mvg.last_frame_ms * 1000u; }
static uint32_t mvg_api_has_frosted_glass(void)
{
    g_mvg.has_frosted = (o65m_fg_discover_api(g_mvg.ctx) != (const o65m_fg_api_v1_t *)0) ? 1u : 0u;
    return g_mvg.has_frosted;
}

static int32_t mvg_api_show_breath_viz(uint32_t inhale_ms, uint32_t hold_ms,
                                       uint32_t exhale_ms, uint32_t total_sec);
static int32_t mvg_api_show_gauge_viz(const char *title, uint32_t hero_pct, uint32_t accent_rgb,
                                      const uint8_t bars_4[4], const uint32_t colors_rgb_4[4]);

static const o65m_mvg_api_v1_t s_mvg_api_v1 = {
    O65M_MVG_ABI_MAGIC,
    O65M_MVG_ABI_VERSION,
    (uint32_t)sizeof(o65m_mvg_api_v1_t),
    mvg_api_draw_vmot,
    mvg_api_draw_capsule,
    mvg_api_show_pill,
    mvg_api_get_last_frame_us,
    mvg_api_has_frosted_glass,
    mvg_api_show_breath_viz,
    mvg_api_show_gauge_viz,
    mvg_api_show_pill_ex,
    mvg_api_update_pill_text,
    mvg_api_dismiss_pill,
};

static void mvg_publish_abi(void)
{
    o65m_mvg_abi_desc_t d;
    d.magic    = O65M_MVG_ABI_MAGIC;
    d.version  = O65M_MVG_ABI_VERSION;
    d.api_ptr  = (uint32_t)(uintptr_t)&s_mvg_api_v1;
    d.checksum = d.magic ^ d.version ^ d.api_ptr;
    (void)mvg_write_file_all(O65M_MVG_ABI_PATH, &d, (uint32_t)sizeof(d));
}

static void mvg_unpublish_abi(void)
{
    if (g_mvg.ctx && g_mvg.ctx->fs && g_mvg.ctx->fs->remove) {
        (void)g_mvg.ctx->fs->remove(g_mvg.ctx, O65M_MVG_ABI_PATH);
    }
}

/* The GPU owns the vector buffer. CPU writes only to the separate backdrop. */
static int mvg_buffer_valid(const vg_lite_buffer_t *buf)
{
    return buf->memory && buf->width >= MVG_CANVAS_W && buf->height >= MVG_CANVAS_H &&
           buf->stride >= MVG_CANVAS_W * 4 && buf->stride <= 65535;
}

static void mvg_render_frame(void)
{
    uint32_t t0 = mvg_now_ms();
    uint32_t t1;
    vg_lite_matrix_t m;
    vg_lite_color_t clear_col;
    int32_t failed = 0;

    if (!g_mvg.gpu_allocated || !g_mvg.gpu_buf.memory) return;

    g_mvg.draw_slot = 0u;
    /* Override LVGL's stale partial-refresh scissor rect (s_context+0x738/0x744) */
    (void)o65m_vg_lite_set_scissor(0, 0, MVG_CANVAS_W, MVG_CANVAS_H);
    /* 100% GPU clear: transparent when frosted backdrop_img is layered below */
    clear_col = g_mvg.backdrop_img ? 0x00000000u : 0xFF140E0Au;
    g_mvg.last_rc_clear = (int32_t)o65m_vg_lite_clear(&g_mvg.gpu_buf, (vg_lite_rectangle_t *)0, clear_col);
    g_mvg.last_rc_draw = 0;
    g_mvg.last_rc_finish = 0;
    failed = g_mvg.last_rc_clear;

    if (failed) goto finish;
    if (g_mvg.demo_mode == MVG_MODE_LIQUID_PILL) {
        /* Spring-driven Liquid Glass capsule morphing: compact pill <-> expanded card */
        float e = g_mvg.sp_expand.value;
        float w = 136.0f + e * 124.0f;
        float h = 64.0f  + e * 136.0f;
        float r = 32.0f  + e * 14.0f;
        float x = ((float)MVG_CANVAS_W - w) * 0.5f;
        float y = ((float)MVG_CANVAS_H - h) * 0.5f;
        float mt = g_mvg.sp_morph0.value;

        /* A traveling reflection follows the spring, including reversals. */
        float travel = e < 0.0f ? 0.0f : (e > 1.0f ? 1.0f : e);
        float rail = w - 1.2f * r;
        float glint = rail * (0.32f + 0.12f * travel);
        /* Outer liquid-glass specular rim */
        failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, x - 2.0f, y - 2.0f, w + 4.0f, h + 4.0f, r + 2.0f,
                                   o65m_mvg_lerp_color(0x58FFE8D0u, 0x80FFF2DDu, travel), VG_LITE_BLEND_SRC_OVER);
        /* Inner translucent glass body */
        failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, x, y, w, h, r,
                                   g_mvg.backdrop_img ? 0x78302218u : 0xCC302218u, VG_LITE_BLEND_SRC_OVER);
        /* Top specular catchlight bar */
        failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, x + r * 0.6f + (rail - glint) * travel,
                                   y + 3.0f, glint, 3.0f, 1.5f,
                                   0x66FFFFFFu, VG_LITE_BLEND_SRC_OVER);

        /* Centered morphing Play <-> Stop vector icon with spring overshoot */
        {
            float scale = 0.44f + e * 0.46f;
            float icon_x = ((float)MVG_CANVAS_W - 100.0f * scale) * 0.5f;
            float icon_y = ((float)MVG_CANVAS_H - 100.0f * scale) * 0.5f;
            uint32_t col = o65m_mvg_lerp_color(0xFFFFFFFFu, 0xFF38BDF8u, mt);
            mvg_mat_translate_scale(&m, icon_x, icon_y, scale, scale);
            failed |= mvg_api_draw_vmot(&g_mvg.gpu_buf, s_vmot_play_stop,
                                    (uint32_t)sizeof(s_vmot_play_stop), mt,
                                    &m, col, VG_LITE_BLEND_SRC_OVER);
        }
    } else if (g_mvg.demo_mode == MVG_MODE_MORPH_TOGGLES) {
        /* 3 HyperOS 4 style morphing vector toggles with independent bouncy springs */
        float t0v = g_mvg.sp_morph0.value;
        float t1v = g_mvg.sp_morph1.value;
        float t2v = g_mvg.sp_morph2.value;

        /* Tile 1 (top-left): Play <-> Stop */
        failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, 20.0f, 24.0f, 112.0f, 112.0f, 56.0f,
                                   o65m_mvg_lerp_color(0xCC2C241Eu, 0xE6F8BD38u, t0v),
                                   VG_LITE_BLEND_SRC_OVER);
        mvg_mat_translate_scale(&m, 41.0f, 45.0f, 0.70f, 0.70f);
        failed |= mvg_api_draw_vmot(&g_mvg.gpu_buf, s_vmot_play_stop,
                                (uint32_t)sizeof(s_vmot_play_stop), t0v,
                                &m, 0xFFFFFFFFu, VG_LITE_BLEND_SRC_OVER);

        /* Tile 2 (top-right): Sun <-> Moon */
        failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, 156.0f, 24.0f, 112.0f, 112.0f, 56.0f,
                                   o65m_mvg_lerp_color(0xCC2C241Eu, 0xE6D87040u, t1v),
                                   VG_LITE_BLEND_SRC_OVER);
        mvg_mat_translate_scale(&m, 177.0f, 45.0f, 0.70f, 0.70f);
        failed |= mvg_api_draw_vmot(&g_mvg.gpu_buf, s_vmot_sun_moon,
                                (uint32_t)sizeof(s_vmot_sun_moon), t1v,
                                &m, o65m_mvg_lerp_color(0xFF4DD8FFu, 0xFFFCD37Du, t1v),
                                VG_LITE_BLEND_SRC_OVER);

        /* Tile 3 (bottom-center wide pill): Sparkle Star <-> Badge */
        failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, 44.0f, 158.0f, 200.0f, 104.0f, 52.0f,
                                   o65m_mvg_lerp_color(0xCC2C241Eu, 0xE6FA8BA7u, t2v),
                                   VG_LITE_BLEND_SRC_OVER);
        mvg_mat_translate_scale(&m, 108.0f, 174.0f, 0.72f, 0.72f);
        failed |= mvg_api_draw_vmot(&g_mvg.gpu_buf, s_vmot_star_badge,
                                (uint32_t)sizeof(s_vmot_star_badge), t2v,
                                &m, 0xFFFFFFFFu, VG_LITE_BLEND_SRC_OVER);
    } else if (g_mvg.demo_mode == MVG_MODE_BREATH_VIZ) {
        /* HyperOS 4 Liquid Breathing Lotus: 3 concentric breathing halos + glowing core + .vmot star */
        float e = g_mvg.sp_expand.value;
        float shimmer = g_mvg.sp_morph0.value;
        float e_clamped = e < 0.0f ? 0.0f : (e > 1.0f ? 1.0f : e);
        uint32_t c_outer, c_mid, c_inner, c_core;
        float d1, d2, d3, dc, cx, cy, sc;

        if (g_mvg.br_phase == 1u) {
            c_outer = o65m_mvg_lerp_color(MVG_RGBA(0x2C, 0xE6, 0xD2, 0x38), MVG_RGBA(0x52, 0xB6, 0xFF, 0x48), shimmer);
            c_mid   = MVG_RGBA(0x52, 0xB6, 0xFF, 0x62);
            c_inner = MVG_RGBA(0x74, 0xCC, 0xFF, 0x92);
            c_core  = MVG_RGBA(0xB8, 0xEA, 0xFF, 0xDC);
        } else if (g_mvg.br_phase == 2u) {
            c_outer = MVG_RGBA(0x32, 0xD5, 0x83, 0x3A);
            c_mid   = MVG_RGBA(0x2C, 0xE6, 0xD2, 0x58);
            c_inner = MVG_RGBA(0x52, 0xE8, 0xB0, 0x88);
            c_core  = MVG_RGBA(0xC2, 0xFF, 0xE4, 0xD4);
        } else {
            c_outer = MVG_RGBA(0x2C, 0xE6, 0xD2, 0x40);
            c_mid   = MVG_RGBA(0x38, 0xD4, 0xEC, 0x60);
            c_inner = MVG_RGBA(0x5A, 0xE4, 0xFF, 0x90);
            c_core  = MVG_RGBA(0xD4, 0xFF, 0xFA, 0xDC);
        }

        d1 = 104.0f + e_clamped * 156.0f;
        d2 = 82.0f  + e_clamped * 116.0f;
        d3 = 60.0f  + e_clamped * 78.0f;
        dc = 42.0f  + e_clamped * 36.0f;
        cx = (float)MVG_CANVAS_W * 0.5f;
        cy = (float)MVG_CANVAS_H * 0.5f;

        /* Outer liquid halo */
        failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, cx - d1 * 0.5f, cy - d1 * 0.5f,
                                       d1, d1, d1 * 0.5f, c_outer, VG_LITE_BLEND_SRC_OVER);
        /* Mid breathing ring */
        failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, cx - d2 * 0.5f, cy - d2 * 0.5f,
                                       d2, d2, d2 * 0.5f, c_mid, VG_LITE_BLEND_SRC_OVER);
        /* Inner glass petal */
        failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, cx - d3 * 0.5f, cy - d3 * 0.5f,
                                       d3, d3, d3 * 0.5f, c_inner, VG_LITE_BLEND_SRC_OVER);
        /* Luminous core */
        failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, cx - dc * 0.5f, cy - dc * 0.5f,
                                       dc, dc, dc * 0.5f, c_core, VG_LITE_BLEND_SRC_OVER);
        /* Center morphing .vmot star emblem */
        sc = 0.34f + e_clamped * 0.34f;
        mvg_mat_translate_scale(&m, cx - 50.0f * sc, cy - 50.0f * sc, sc, sc);
        failed |= mvg_api_draw_vmot(&g_mvg.gpu_buf, s_vmot_star_badge,
                                    (uint32_t)sizeof(s_vmot_star_badge), e_clamped,
                                    &m, 0xFFFFFFFFu, VG_LITE_BLEND_SRC_OVER);
    } else if (g_mvg.demo_mode == MVG_MODE_GAUGE_VIZ) {
        /* HyperOS 4 Liquid Glass Telemetry Card: hero bar + 4 spring-staggered distribution bars */
        float e = g_mvg.sp_expand.value;
        float e0 = e < 0.0f ? 0.0f : (e > 1.15f ? 1.15f : e);
        float b_anim[4];
        float card_w = 248.0f + (e0 - 1.0f) * 16.0f;
        float card_h = 248.0f + (e0 - 1.0f) * 16.0f;
        float card_x = ((float)MVG_CANVAS_W - card_w) * 0.5f;
        float card_y = ((float)MVG_CANVAS_H - card_h) * 0.5f;
        float track_x = card_x + 22.0f;
        float track_w = card_w - 44.0f;
        float hero_fill;
        uint32_t i;

        b_anim[0] = g_mvg.sp_morph0.value;
        b_anim[1] = g_mvg.sp_morph1.value;
        b_anim[2] = g_mvg.sp_morph2.value;
        b_anim[3] = g_mvg.sp_expand.value;

        /* Outer specular rim & translucent glass card */
        failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, card_x - 2.0f, card_y - 2.0f,
                                       card_w + 4.0f, card_h + 4.0f, 38.0f,
                                       MVG_RGBA(0xD8, 0xEC, 0xFF, 0x60), VG_LITE_BLEND_SRC_OVER);
        failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, card_x, card_y,
                                       card_w, card_h, 36.0f,
                                       g_mvg.backdrop_img ? MVG_RGBA(0x14, 0x1E, 0x2E, 0x90)
                                                          : MVG_RGBA(0x14, 0x1E, 0x2E, 0xD8),
                                       VG_LITE_BLEND_SRC_OVER);
        /* Top specular catchlight */
        failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, card_x + 48.0f, card_y + 4.0f,
                                       card_w - 96.0f, 3.0f, 1.5f,
                                       MVG_RGBA(0xFF, 0xFF, 0xFF, 0x6A), VG_LITE_BLEND_SRC_OVER);

        /* Hero gauge capsule (top) */
        failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, track_x, card_y + 28.0f,
                                       track_w, 34.0f, 17.0f,
                                       MVG_RGBA(0xFF, 0xFF, 0xFF, 0x24), VG_LITE_BLEND_SRC_OVER);
        hero_fill = track_w * ((float)g_mvg.gz_hero_pct * 0.01f) * (e0 > 1.0f ? 1.0f : e0);
        if (hero_fill < 20.0f && g_mvg.gz_hero_pct > 0u) hero_fill = 20.0f;
        if (hero_fill > track_w) hero_fill = track_w;
        if (hero_fill >= 6.0f) {
            failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, track_x, card_y + 28.0f,
                                           hero_fill, 34.0f, 17.0f,
                                           g_mvg.gz_accent_bgra, VG_LITE_BLEND_SRC_OVER);
        }

        /* 4 distribution bars */
        for (i = 0u; i < 4u; i++) {
            float by = card_y + 84.0f + (float)i * 36.0f;
            float a = b_anim[i] < 0.0f ? 0.0f : (b_anim[i] > 1.05f ? 1.05f : b_anim[i]);
            float bw = track_w * ((float)g_mvg.gz_bars[i] * 0.01f) * a;
            if (bw < 14.0f && g_mvg.gz_bars[i] > 0u) bw = 14.0f;
            if (bw > track_w) bw = track_w;

            failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, track_x, by,
                                           track_w, 20.0f, 10.0f,
                                           MVG_RGBA(0xFF, 0xFF, 0xFF, 0x1C), VG_LITE_BLEND_SRC_OVER);
            if (bw >= 6.0f) {
                failed |= mvg_api_draw_capsule(&g_mvg.gpu_buf, track_x, by,
                                               bw, 20.0f, 10.0f,
                                               g_mvg.gz_colors[i], VG_LITE_BLEND_SRC_OVER);
            }
        }
    }

finish:
    if (failed && g_mvg.last_rc_clear == 0) g_mvg.last_rc_draw = failed;
    g_mvg.last_rc_finish = (int32_t)o65m_vg_lite_finish();
    (void)o65m_vg_lite_set_scissor(0, 0, MVG_SCREEN_W, MVG_SCREEN_H);
    mvg_dcache_clean_invalidate(g_mvg.gpu_buf.memory,
                                (uint32_t)g_mvg.gpu_buf.stride * MVG_CANVAS_H);
    failed |= g_mvg.last_rc_finish;
    if (failed) {
        g_mvg.draw_errors++;
        return;
    }
    t1 = mvg_now_ms();
    g_mvg.last_frame_ms = t1 - t0;
    if (g_mvg.last_frame_ms > g_mvg.peak_frame_ms) g_mvg.peak_frame_ms = g_mvg.last_frame_ms;
    if (g_mvg.last_frame_ms > MVG_FRAME_MS) g_mvg.over_budget++;
    g_mvg.frame_count++;
    if (g_mvg.overlay_img) {
        CALL_FW(fn_lv_obj_invalidate_t, FW_LV_OBJ_INVALIDATE)(g_mvg.overlay_img);
    }
}

static void mvg_close_demo(void)
{
    if (g_mvg.anim_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_mvg.anim_timer);
        g_mvg.anim_timer = (void *)0;
    }
    if (g_mvg.overlay_root) {
        CALL_FW(fn_lv_obj_delete_t, FW_LV_OBJ_DELETE)(g_mvg.overlay_root);
        g_mvg.overlay_root = (void *)0;
        g_mvg.backdrop_img = (void *)0;
        g_mvg.overlay_img  = (void *)0;
        g_mvg.overlay_lbl  = (void *)0;
    }
    if (g_mvg.gpu_allocated) {
        (void)o65m_vg_lite_free(&g_mvg.gpu_buf);
        g_mvg.gpu_allocated = 0u;
    }
    if (g_mvg.backdrop_buf_allocated) {
        (void)o65m_vg_lite_free(&g_mvg.backdrop_buf);
        g_mvg.backdrop_buf_allocated = 0u;
    }
    g_mvg.demo_mode = MVG_MODE_NONE;
}

static void mvg_breath_update_label(void)
{
    static char b_lbl[56];
    uint32_t rem_s, pos;
    const char *ph_str;
    if (!g_mvg.overlay_lbl) return;
    if (g_mvg.br_phase == 3u) {
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.overlay_lbl, "呼吸完成 | 关闭");
        return;
    }
    if (g_mvg.br_paused) {
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.overlay_lbl, "已暂停 · 点击继续 | 关闭");
        return;
    }
    rem_s = (g_mvg.br_elapsed_ms < g_mvg.br_total_ms)
          ? ((g_mvg.br_total_ms - g_mvg.br_elapsed_ms + 999u) / 1000u) : 0u;
    ph_str = (g_mvg.br_phase == 0u) ? "慢慢吸气 " :
             (g_mvg.br_phase == 1u) ? "轻柔屏息 " : "缓缓呼气 ";
    pos = mvg_append_str(b_lbl, 0u, sizeof(b_lbl), ph_str);
    pos = mvg_append_u32(b_lbl, pos, sizeof(b_lbl), rem_s);
    (void)mvg_append_str(b_lbl, pos, sizeof(b_lbl), "s | 关闭");
    CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.overlay_lbl, b_lbl);
}

static void mvg_fire_haptic(uint32_t preset)
{
    if (g_mvg.ctx && g_mvg.ctx->haptics && g_mvg.ctx->haptics->vibrate_preset) {
        (void)g_mvg.ctx->haptics->vibrate_preset(g_mvg.ctx, preset);
    }
}

static void mvg_demo_tick(void *timer)
{
    uint32_t now = mvg_now_ms();
    uint32_t dt_ms = 16u;
    float dt = 0.016f;
    int busy = 0;

    (void)timer;
    if (now != g_mvg.last_tick_ms) {
        dt_ms = now - g_mvg.last_tick_ms;
        if (dt_ms > 100u) dt_ms = 100u;
        dt = (float)dt_ms * 0.001f;
    }
    g_mvg.last_tick_ms = now;

    if (g_mvg.demo_mode == MVG_MODE_BREATH_VIZ && !g_mvg.br_paused && g_mvg.br_phase < 3u) {
        uint32_t ph_dur = (g_mvg.br_phase == 0u) ? g_mvg.br_inhale_ms :
                          (g_mvg.br_phase == 1u) ? g_mvg.br_hold_ms : g_mvg.br_exhale_ms;
        uint32_t rem_s;
        float target_e = 0.0f;

        g_mvg.br_elapsed_ms += dt_ms;
        g_mvg.br_phase_ms   += dt_ms;

        if (g_mvg.br_elapsed_ms >= g_mvg.br_total_ms) {
            g_mvg.br_phase = 3u;
            o65m_spring_retarget(&g_mvg.sp_expand, 0.5f);
            mvg_fire_haptic(CANOPUS_HAPTIC_DOUBLE_CLICK);
            mvg_breath_update_label();
        } else {
            if (ph_dur > 0u && g_mvg.br_phase_ms >= ph_dur) {
                g_mvg.br_phase_ms -= ph_dur;
                if (g_mvg.br_phase == 0u) {
                    g_mvg.br_phase = (g_mvg.br_hold_ms > 0u) ? 1u : 2u;
                    mvg_fire_haptic(CANOPUS_HAPTIC_TICK);
                } else if (g_mvg.br_phase == 1u) {
                    g_mvg.br_phase = 2u;
                    mvg_fire_haptic(CANOPUS_HAPTIC_TICK);
                } else {
                    g_mvg.br_phase = 0u;
                    mvg_fire_haptic(CANOPUS_HAPTIC_CLICK);
                }
                g_mvg.br_last_sec_lbl = 0xFFFFFFFFu;
                ph_dur = (g_mvg.br_phase == 0u) ? g_mvg.br_inhale_ms :
                         (g_mvg.br_phase == 1u) ? g_mvg.br_hold_ms : g_mvg.br_exhale_ms;
            }
            if (g_mvg.br_phase == 0u && ph_dur > 0u) {
                target_e = (float)g_mvg.br_phase_ms / (float)ph_dur;
                o65m_spring_retarget(&g_mvg.sp_morph0, 0.0f);
            } else if (g_mvg.br_phase == 1u) {
                target_e = 1.0f;
                o65m_spring_retarget(&g_mvg.sp_morph0, 1.0f);
            } else if (ph_dur > 0u) {
                target_e = 1.0f - (float)g_mvg.br_phase_ms / (float)ph_dur;
                o65m_spring_retarget(&g_mvg.sp_morph0, 0.0f);
            }
            if (target_e < 0.0f) target_e = 0.0f;
            if (target_e > 1.0f) target_e = 1.0f;
            o65m_spring_retarget(&g_mvg.sp_expand, target_e);

            rem_s = (g_mvg.br_total_ms - g_mvg.br_elapsed_ms + 999u) / 1000u;
            if (rem_s != g_mvg.br_last_sec_lbl) {
                g_mvg.br_last_sec_lbl = rem_s;
                mvg_breath_update_label();
            }
            busy = 1;
        }
    }

    busy |= o65m_spring_step(&g_mvg.sp_expand, dt);
    busy |= o65m_spring_step(&g_mvg.sp_morph0, dt);
    busy |= o65m_spring_step(&g_mvg.sp_morph1, dt);
    busy |= o65m_spring_step(&g_mvg.sp_morph2, dt);

    /* Render the exact settled pose once, then stop waking LVGL every 16 ms. */
    mvg_render_frame();
    if ((!busy || g_mvg.draw_errors) && g_mvg.anim_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_mvg.anim_timer);
        g_mvg.anim_timer = (void *)0;
    }
}

static int mvg_wake_demo(void)
{
    if (g_mvg.anim_timer) return 1;
    g_mvg.last_tick_ms = mvg_now_ms();
    g_mvg.anim_timer = CALL_FW(fn_lv_timer_create_t, FW_LV_TIMER_CREATE)(
        mvg_demo_tick, MVG_FRAME_MS, (void *)0);
    return g_mvg.anim_timer != (void *)0;
}

static void mvg_on_canvas_tap(void *event)
{
    float target;
    if (CALL_FW(fn_lv_event_get_code_t, FW_LV_EVENT_GET_CODE)(event) != MVG_EVENT_CLICKED) return;

    if (g_mvg.draw_errors) { mvg_close_demo(); return; }

    if (g_mvg.demo_mode == MVG_MODE_BREATH_VIZ) {
        if (g_mvg.br_phase == 3u) {
            g_mvg.br_elapsed_ms = 0u;
            g_mvg.br_phase      = 0u;
            g_mvg.br_phase_ms   = 0u;
            g_mvg.br_paused     = 0u;
        } else {
            g_mvg.br_paused = g_mvg.br_paused ? 0u : 1u;
        }
        g_mvg.br_last_sec_lbl = 0xFFFFFFFFu;
        mvg_breath_update_label();
        if (!mvg_wake_demo()) mvg_close_demo();
        return;
    }
    if (g_mvg.demo_mode == MVG_MODE_GAUGE_VIZ) {
        /* Replay spring bloom with interruptible impulse velocity */
        g_mvg.sp_expand.value = 0.08f;
        g_mvg.sp_morph0.value = 0.0f;
        g_mvg.sp_morph1.value = 0.0f;
        g_mvg.sp_morph2.value = 0.0f;
        o65m_spring_retarget(&g_mvg.sp_expand, 1.0f);
        o65m_spring_retarget(&g_mvg.sp_morph0, 1.0f);
        o65m_spring_retarget(&g_mvg.sp_morph1, 1.0f);
        o65m_spring_retarget(&g_mvg.sp_morph2, 1.0f);
        o65m_spring_impulse(&g_mvg.sp_morph0, 2.0f);
        o65m_spring_impulse(&g_mvg.sp_morph1, 1.4f);
        o65m_spring_impulse(&g_mvg.sp_morph2, 0.8f);
        if (!mvg_wake_demo()) mvg_close_demo();
        return;
    }

    /* Interruptible spring retarget: preserves current velocity with zero jump! */
    g_mvg.toggled = g_mvg.toggled ? 0u : 1u;
    target = g_mvg.toggled ? 1.0f : 0.0f;
    o65m_spring_retarget(&g_mvg.sp_expand, target);
    o65m_spring_retarget(&g_mvg.sp_morph0, target);
    o65m_spring_retarget(&g_mvg.sp_morph1, target);
    o65m_spring_retarget(&g_mvg.sp_morph2, target);
    o65m_spring_impulse(&g_mvg.sp_morph1, g_mvg.toggled ? 2.2f : -2.2f);
    o65m_spring_impulse(&g_mvg.sp_morph2, g_mvg.toggled ? 3.0f : -3.0f);
    if (!mvg_wake_demo()) mvg_close_demo();
}

static int32_t render_ui(const struct canopus_context_v1 *, struct canopus_ui_context_v1 *);

static void mvg_on_close_tap(void *event)
{
    if (CALL_FW(fn_lv_event_get_code_t, FW_LV_EVENT_GET_CODE)(event) == MVG_EVENT_CLICKED) {
        mvg_close_demo();
        if (g_mvg.ui_open && g_mvg.ui_ctx) (void)render_ui(g_mvg.ctx, g_mvg.ui_ctx);
    }
}

static void mvg_open_demo(uint32_t mode)
{
    void *top;
    void *root;
    void *img;
    void *btn;
    void *lbl;
    const o65m_fg_api_v1_t *fg;

    mvg_close_demo();

    /* Capture live frosted glass backdrop if frosted-glass-o65m is active */
    g_mvg.backdrop_valid = 0u;
    fg = o65m_fg_discover_api(g_mvg.ctx);
    g_mvg.has_frosted = (fg != (const o65m_fg_api_v1_t *)0) ? 1u : 0u;
    if (fg && fg->capture_and_blur) {
        o65m_fg_params_t p;
        o65m_fg_params_default(&p);
        p.radius = 6u;
        p.rim_highlight = 0u;
        if (fg->capture_and_blur(g_mvg.backdrop_bgra, O65M_FG_DEFAULT_W, O65M_FG_DEFAULT_H, &p) == 0) {
            g_mvg.backdrop_valid = 1u;
        }
    }

    mvg_zero(&g_mvg.gpu_buf, (uint32_t)sizeof(g_mvg.gpu_buf));
    g_mvg.gpu_buf.width    = MVG_CANVAS_W;
    g_mvg.gpu_buf.height   = MVG_CANVAS_H;
    g_mvg.gpu_buf.format   = VG_LITE_BGRA8888;
    g_mvg.gpu_buf.mem_mode = VG_LITE_LINEAR;
    if (o65m_vg_lite_allocate(&g_mvg.gpu_buf) != VG_LITE_SUCCESS) {
        return;
    }
    g_mvg.gpu_allocated = 1u;
    if (!mvg_buffer_valid(&g_mvg.gpu_buf)) { mvg_close_demo(); return; }
    mvg_dcache_clean_invalidate(g_mvg.gpu_buf.memory,
                                (uint32_t)g_mvg.gpu_buf.stride * MVG_CANVAS_H);
    g_mvg.frame_count = g_mvg.last_frame_ms = g_mvg.peak_frame_ms = 0u;
    g_mvg.over_budget = g_mvg.draw_errors = 0u;
    g_mvg.last_rc_clear = g_mvg.last_rc_draw = g_mvg.last_rc_finish = 0;
    g_mvg.demo_mode     = mode;
    g_mvg.toggled       = 0u;

    o65m_spring_init(&g_mvg.sp_expand, 0.0f, O65M_SPRING_LIQUID);
    o65m_spring_init(&g_mvg.sp_morph0, 0.0f, O65M_SPRING_BOUNCY);
    o65m_spring_init(&g_mvg.sp_morph1, 0.0f, O65M_SPRING_BOUNCY);
    o65m_spring_init(&g_mvg.sp_morph2, 0.0f, O65M_SPRING_SNAPPY);

    mvg_zero(&g_mvg.img_dsc, (uint32_t)sizeof(g_mvg.img_dsc));
    g_mvg.img_dsc.magic     = MVG_LV_IMG_MAGIC;
    g_mvg.img_dsc.cf        = MVG_LV_CF_ARGB8888;
    g_mvg.img_dsc.flags     = MVG_LV_IMG_FLAGS_ZERO_COPY;
    g_mvg.img_dsc.w         = MVG_CANVAS_W;
    g_mvg.img_dsc.h         = MVG_CANVAS_H;
    g_mvg.img_dsc.stride    = (uint16_t)g_mvg.gpu_buf.stride;
    g_mvg.img_dsc.data_size = (uint32_t)g_mvg.gpu_buf.stride * MVG_CANVAS_H;
    g_mvg.img_dsc.data      = (const uint8_t *)g_mvg.gpu_buf.memory;

    top = CALL_FW(fn_lv_layer_top_t, FW_LV_LAYER_TOP)((void *)0);
    if (!top) { mvg_close_demo(); return; }

    root = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(top, (const void *)0);
    if (!root) { mvg_close_demo(); return; }
    g_mvg.overlay_root = root;

    CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(root);
    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(root, MVG_SCREEN_W, MVG_SCREEN_H);
    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(root, MVG_ALIGN_CENTER, 0, 0);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(root, MVG_STYLE_BG_COLOR, 0x060A10u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(root, MVG_STYLE_BG_OPA, 204u, 0u);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(root, MVG_FLAG_SCROLLABLE);

    if (g_mvg.backdrop_valid) {
        mvg_zero(&g_mvg.backdrop_buf, (uint32_t)sizeof(g_mvg.backdrop_buf));
        g_mvg.backdrop_buf.width    = MVG_SCREEN_W;
        g_mvg.backdrop_buf.height   = MVG_SCREEN_H;
        g_mvg.backdrop_buf.format   = VG_LITE_BGRA8888;
        g_mvg.backdrop_buf.mem_mode = VG_LITE_LINEAR;
        if (o65m_vg_lite_allocate(&g_mvg.backdrop_buf) == VG_LITE_SUCCESS) {
            g_mvg.backdrop_buf_allocated = 1u;
        }
        if (g_mvg.backdrop_buf_allocated && mvg_buffer_valid(&g_mvg.backdrop_buf) &&
            mvg_prepare_fullscreen((uint8_t *)g_mvg.backdrop_buf.memory, g_mvg.backdrop_buf.stride,
                                   g_mvg.backdrop_bgra) == 0) {
            void *bimg;
            mvg_dcache_clean_invalidate(g_mvg.backdrop_buf.memory,
                                        (uint32_t)g_mvg.backdrop_buf.stride * MVG_SCREEN_H);
            mvg_zero(&g_mvg.backdrop_dsc, (uint32_t)sizeof(g_mvg.backdrop_dsc));
            g_mvg.backdrop_dsc.magic     = MVG_LV_IMG_MAGIC;
            g_mvg.backdrop_dsc.cf        = MVG_LV_CF_ARGB8888;
            g_mvg.backdrop_dsc.flags     = MVG_LV_IMG_FLAGS_ZERO_COPY;
            g_mvg.backdrop_dsc.w         = MVG_SCREEN_W;
            g_mvg.backdrop_dsc.h         = MVG_SCREEN_H;
            g_mvg.backdrop_dsc.stride    = (uint16_t)g_mvg.backdrop_buf.stride;
            g_mvg.backdrop_dsc.data_size = (uint32_t)g_mvg.backdrop_buf.stride * MVG_SCREEN_H;
            g_mvg.backdrop_dsc.data      = (const uint8_t *)g_mvg.backdrop_buf.memory;
            bimg = CALL_FW(fn_lv_image_create_t, FW_LV_IMAGE_CREATE)(root, (const void *)0);
            if (bimg) {
                g_mvg.backdrop_img = bimg;
                CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(bimg, &g_mvg.backdrop_dsc);
                CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(bimg, MVG_ALIGN_CENTER, 0, 0);
            }
        }
    }

    img = CALL_FW(fn_lv_image_create_t, FW_LV_IMAGE_CREATE)(root, (const void *)0);
    if (!img) { mvg_close_demo(); return; }
    {
        g_mvg.overlay_img = img;
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(img, MVG_ALIGN_CENTER, 0, MVG_CANVAS_DY);
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(img, MVG_FLAG_CLICKABLE);
        CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            img, (void *)mvg_on_canvas_tap, MVG_EVENT_CLICKED, (void *)0);
    }

    /* Bottom close pill */
    btn = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(root, (const void *)0);
    if (!btn) { mvg_close_demo(); return; }
    {
        CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(btn);
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(btn, 260, 56);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(btn, MVG_ALIGN_BOTTOM_MID, 0, -24);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(btn, MVG_STYLE_RADIUS, 28u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(btn, MVG_STYLE_BG_COLOR, 0x243044u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(btn, MVG_STYLE_BG_OPA, 230u, 0u);
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(btn, MVG_FLAG_CLICKABLE);
        CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            btn, (void *)mvg_on_close_tap, MVG_EVENT_CLICKED, (void *)0);

        lbl = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(btn, (const void *)0);
        if (lbl) {
            g_mvg.overlay_lbl = lbl;
            CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(
                lbl, (const void *)(uintptr_t)FW_STYLE_MISANS_MEDIUM_24);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                lbl, MVG_STYLE_TEXT_COLOR, 0xFFFFFFu, 0u);
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(lbl, "Tap shape | Close");
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(lbl, MVG_ALIGN_CENTER, 0, 0);
        }
    }

    /* Kick off opening spring animation immediately: render BEFORE binding src */
    g_mvg.toggled = 1u;
    o65m_spring_retarget(&g_mvg.sp_expand, 1.0f);
    o65m_spring_retarget(&g_mvg.sp_morph0, 1.0f);
    o65m_spring_retarget(&g_mvg.sp_morph1, 1.0f);
    o65m_spring_retarget(&g_mvg.sp_morph2, 1.0f);
    mvg_render_frame();
    if (g_mvg.draw_errors == 0u) {
        CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(img, &g_mvg.img_dsc);
        if (!mvg_wake_demo()) mvg_close_demo();
    } else if (g_mvg.overlay_lbl) {
        static char err_txt[48];
        uint32_t epos = mvg_append_str(err_txt, 0u, sizeof(err_txt), "VG err ");
        epos = mvg_append_u32(err_txt, epos, sizeof(err_txt), (uint32_t)g_mvg.last_rc_clear);
        epos = mvg_append_str(err_txt, epos, sizeof(err_txt), "/");
        epos = mvg_append_u32(err_txt, epos, sizeof(err_txt), (uint32_t)g_mvg.last_rc_draw);
        epos = mvg_append_str(err_txt, epos, sizeof(err_txt), "/");
        epos = mvg_append_u32(err_txt, epos, sizeof(err_txt), (uint32_t)g_mvg.last_rc_finish);
        (void)mvg_append_str(err_txt, epos, sizeof(err_txt), " | Close");
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.overlay_lbl, err_txt);
    }
}

static int32_t mvg_api_show_breath_viz(uint32_t inhale_ms, uint32_t hold_ms,
                                       uint32_t exhale_ms, uint32_t total_sec)
{
    if (inhale_ms < 1000u) inhale_ms = 4000u;
    if (exhale_ms < 1000u) exhale_ms = 4000u;
    if (total_sec < 10u)   total_sec = 60u;

    g_mvg.br_inhale_ms    = inhale_ms;
    g_mvg.br_hold_ms      = hold_ms;
    g_mvg.br_exhale_ms    = exhale_ms;
    g_mvg.br_total_ms     = total_sec * 1000u;
    g_mvg.br_elapsed_ms   = 0u;
    g_mvg.br_phase        = 0u;
    g_mvg.br_phase_ms     = 0u;
    g_mvg.br_paused       = 0u;
    g_mvg.br_last_sec_lbl = 0xFFFFFFFFu;

    mvg_open_demo(MVG_MODE_BREATH_VIZ);
    if (!g_mvg.overlay_root || g_mvg.draw_errors) return -1;

    o65m_spring_init(&g_mvg.sp_expand, 0.0f, O65M_SPRING_SMOOTH);
    o65m_spring_init(&g_mvg.sp_morph0, 0.0f, O65M_SPRING_SMOOTH);
    mvg_fire_haptic(CANOPUS_HAPTIC_CLICK);
    mvg_breath_update_label();
    return 0;
}

static int32_t mvg_api_show_gauge_viz(const char *title, uint32_t hero_pct, uint32_t accent_rgb,
                                      const uint8_t bars_4[4], const uint32_t colors_rgb_4[4])
{
    uint32_t i, pos;
    static char g_lbl[48];

    if (hero_pct > 100u) hero_pct = 100u;
    g_mvg.gz_hero_pct    = hero_pct;
    g_mvg.gz_accent_bgra = MVG_RGB_TO_BGRA(accent_rgb, 0xECu);
    (void)mvg_append_str(g_mvg.gz_title, 0u, sizeof(g_mvg.gz_title),
                         (title && title[0]) ? title : "HyperOS 4");
    for (i = 0u; i < 4u; i++) {
        uint8_t v = bars_4 ? bars_4[i] : 0u;
        uint32_t rgb = colors_rgb_4 ? colors_rgb_4[i] : accent_rgb;
        if (v > 100u) v = 100u;
        g_mvg.gz_bars[i]   = v;
        g_mvg.gz_colors[i] = MVG_RGB_TO_BGRA(rgb, 0xE6u);
    }

    mvg_open_demo(MVG_MODE_GAUGE_VIZ);
    if (!g_mvg.overlay_root || g_mvg.draw_errors) return -1;

    o65m_spring_impulse(&g_mvg.sp_morph0, 2.2f);
    o65m_spring_impulse(&g_mvg.sp_morph1, 1.5f);
    o65m_spring_impulse(&g_mvg.sp_morph2, 0.9f);
    if (g_mvg.overlay_lbl) {
        pos = mvg_append_str(g_lbl, 0u, sizeof(g_lbl), g_mvg.gz_title);
        (void)mvg_append_str(g_lbl, pos, sizeof(g_lbl), " | 关闭");
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.overlay_lbl, g_lbl);
    }
    return 0;
}

/* --------------------------------------------------------------------------
 * QuickApp File IPC Bridge (/tmp/motion_req.txt -> /tmp/motion_status.json)
 * Syntax: pill ms=2500 text=心率广播已开启
 * -------------------------------------------------------------------------- */
static uint32_t mvg_parse_u32(const char *s)
{
    uint32_t v = 0u;
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (uint32_t)(*s - '0');
        s++;
    }
    return v;
}

/* --------------------------------------------------------------------------
 * System-Event Dynamic Pill Listener (/dev/uorb/ topics, non-blocking)
 *   - /dev/uorb/screen_status0  (16B: u64 ts, u32 val, u32 pad)
 *   - /dev/uorb/battery_state0  (32B: online = u32le[12..15])
 *   - /dev/uorb/algo_heartrate5 (16B: u64 ts, u32 bpm, u32 pad)
 * -------------------------------------------------------------------------- */
typedef int (*mvg_nuttx_open_fn)(const char *, int, ...);

static uint32_t mvg_read_u32le(const uint8_t *b)
{
    return (uint32_t)b[0] |
           ((uint32_t)b[1] << 8) |
           ((uint32_t)b[2] << 16) |
           ((uint32_t)b[3] << 24);
}

static void mvg_uorb_open_all(void)
{
#ifdef CANOPUS_SUP_NUTTX_OPEN
    mvg_nuttx_open_fn open_fn = (mvg_nuttx_open_fn)(uintptr_t)CANOPUS_SUP_NUTTX_OPEN;
    if (g_mvg.fd_screen < 0) {
        g_mvg.fd_screen = open_fn("/dev/uorb/screen_status0", MVG_NUTTX_O_RDONLY_NONBLOCK, 0);
    }
    if (g_mvg.fd_battery < 0) {
        g_mvg.fd_battery = open_fn("/dev/uorb/battery_state0", MVG_NUTTX_O_RDONLY_NONBLOCK, 0);
    }
    if (g_mvg.fd_hr < 0) {
        g_mvg.fd_hr = open_fn("/dev/uorb/algo_heartrate5", MVG_NUTTX_O_RDONLY_NONBLOCK, 0);
    }
#endif
}

static void mvg_uorb_close_all(void)
{
#ifdef CANOPUS_SUP_NUTTX_OPEN
    if (g_mvg.fd_screen >= 0) {
        (void)canopus_fw_close(g_mvg.fd_screen);
        g_mvg.fd_screen = -1;
    }
    if (g_mvg.fd_battery >= 0) {
        (void)canopus_fw_close(g_mvg.fd_battery);
        g_mvg.fd_battery = -1;
    }
    if (g_mvg.fd_hr >= 0) {
        (void)canopus_fw_close(g_mvg.fd_hr);
        g_mvg.fd_hr = -1;
    }
#endif
}

static void mvg_poll_sys_events(void)
{
#ifdef CANOPUS_SUP_NUTTX_OPEN
    uint8_t sbuf[16];
    uint8_t bbuf[32];
    uint8_t hbuf[16];
    int n, iter;

    if (!g_mvg.sys_events_enabled) return;

    if (g_mvg.fd_screen < 0 || g_mvg.fd_battery < 0 || g_mvg.fd_hr < 0) {
        if ((g_mvg.uorb_retry_ticks & 31u) == 0u) {
            mvg_uorb_open_all();
        }
        g_mvg.uorb_retry_ticks++;
    }

    /* 1. Screen status (gate HR alerts when screen is off) */
    if (g_mvg.fd_screen >= 0) {
        for (iter = 0; iter < 4; iter++) {
            n = canopus_fw_read(g_mvg.fd_screen, sbuf, sizeof(sbuf));
            if (n < 12) break;
            g_mvg.screen_on = (mvg_read_u32le(sbuf + 8) != 0u) ? 1u : 0u;
        }
    }

    /* 2. Charging state edge detection */
    if (g_mvg.fd_battery >= 0) {
        int32_t latest_chg = -1;
        for (iter = 0; iter < 4; iter++) {
            n = canopus_fw_read(g_mvg.fd_battery, bbuf, sizeof(bbuf));
            if (n < 16) break;
            latest_chg = (mvg_read_u32le(bbuf + 12) != 0u) ? 1 : 0;
        }
        if (latest_chg >= 0) {
            if (g_mvg.prev_charging < 0) {
                /* Baseline on first read: never false-fire on boot/activate */
                g_mvg.prev_charging = latest_chg;
            } else if (latest_chg != g_mvg.prev_charging) {
                g_mvg.prev_charging = latest_chg;
                if (latest_chg) {
                    /* Defer 1400ms so the stock plug-in screen settles before the pill pops on layer_top */
                    g_mvg.chg_pill_due_ms = mvg_now_ms() + 1400u;
                    if (g_mvg.chg_pill_due_ms == 0u) g_mvg.chg_pill_due_ms = 1u;
                    g_mvg.chg_pill_state = 1u;
                } else {
                    g_mvg.chg_pill_due_ms = 0u;
                    if (!g_mvg.overlay_root) {
                        if (mvg_api_show_pill("充电已断开", 1800u) == 0) {
                            g_mvg.sys_pill_count++;
                        }
                    }
                }
            }
        }
    }
    if (g_mvg.chg_pill_due_ms != 0u &&
        (int32_t)(mvg_now_ms() - g_mvg.chg_pill_due_ms) >= 0) {
        g_mvg.chg_pill_due_ms = 0u;
        if (!g_mvg.overlay_root) {
            if (mvg_api_show_pill(g_mvg.chg_pill_state ? "充电已连接" : "充电已断开",
                                  2400u) == 0) {
                g_mvg.sys_pill_count++;
            }
        }
    }

    /* 3. High heart-rate alert (>= 150 bpm while screen is ON, 120s cooldown) */
    if (g_mvg.fd_hr >= 0) {
        uint32_t latest_bpm = 0u;
        for (iter = 0; iter < 4; iter++) {
            n = canopus_fw_read(g_mvg.fd_hr, hbuf, sizeof(hbuf));
            if (n < 12) break;
            {
                uint32_t v = mvg_read_u32le(hbuf + 8);
                if (v >= 35u && v <= 220u) latest_bpm = v;
            }
        }
        if (latest_bpm > 0u) {
            g_mvg.last_hr_bpm = latest_bpm;
            if (latest_bpm >= MVG_HR_ALERT_BPM && g_mvg.screen_on && !g_mvg.overlay_root) {
                uint32_t now = mvg_now_ms();
                if (g_mvg.last_hr_pill_ms == 0u ||
                    (now - g_mvg.last_hr_pill_ms) >= MVG_HR_ALERT_COOLDOWN_MS) {
                    static char hr_msg[40];
                    uint32_t hpos = mvg_append_str(hr_msg, 0u, sizeof(hr_msg), "心率偏高 ");
                    hpos = mvg_append_u32(hr_msg, hpos, sizeof(hr_msg), latest_bpm);
                    (void)mvg_append_str(hr_msg, hpos, sizeof(hr_msg), " bpm");
                    if (mvg_api_show_pill(hr_msg, 2600u) == 0) {
                        g_mvg.last_hr_pill_ms = now;
                        g_mvg.sys_pill_count++;
                    }
                }
            }
        }
    }
#endif
}

static void mvg_poll_ipc(const struct canopus_context_v1 *ctx, int32_t timer_id, void *user_data)
{
    int32_t fd;
    char req[192];
    int32_t n;
    uint32_t ms = 2200u;
    const char *text = "VelaMotion";
    char *p;
    char st[128];
    uint32_t pos = 0u;

    (void)ctx; (void)timer_id; (void)user_data;
    mvg_poll_sys_events();
    if (!g_mvg.ctx || !g_mvg.ctx->fs) return;
    fd = g_mvg.ctx->fs->open(g_mvg.ctx, O65M_MVG_REQ_PATH, CANOPUS_FS_READ);
    if (fd < 0) return;

    n = g_mvg.ctx->fs->read(g_mvg.ctx, fd, req, (uint32_t)(sizeof(req) - 1u));
    (void)g_mvg.ctx->fs->close(g_mvg.ctx, fd);
    (void)g_mvg.ctx->fs->remove(g_mvg.ctx, O65M_MVG_REQ_PATH);
    if (n <= 0) return;
    req[n] = '\0';

    p = req;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (!*p) break;
        if (p[0] == 'm' && p[1] == 's' && p[2] == '=') {
            ms = mvg_parse_u32(p + 3);
            while (*p && *p != ' ' && *p != '\n' && *p != '\r') p++;
        } else if (p[0] == 't' && p[1] == 'e' && p[2] == 'x' && p[3] == 't' && p[4] == '=') {
            text = p + 5;
            /* Rest of line is pill text */
            while (*p && *p != '\n' && *p != '\r') p++;
            if (*p) *p = '\0';
            break;
        } else {
            while (*p && *p != ' ' && *p != '\n' && *p != '\r') p++;
        }
    }

    int32_t pill_rc = mvg_api_show_pill(text, ms);
    g_mvg.ipc_count++;
    pos = mvg_append_str(st, 0u, sizeof(st), pill_rc == 0 ?
                         "{\"ok\":1,\"ipc\":" : "{\"ok\":0,\"ipc\":");
    pos = mvg_append_u32(st, pos, sizeof(st), g_mvg.ipc_count);
    pos = mvg_append_str(st, pos, sizeof(st), ",\"frosted\":");
    pos = mvg_append_u32(st, pos, sizeof(st), mvg_api_has_frosted_glass());
    pos = mvg_append_str(st, pos, sizeof(st), "}");
    (void)mvg_write_file_all(O65M_MVG_STATUS_PATH, st, pos);
}

/* --------------------------------------------------------------------------
 * Canopus Manager Native UI ("VelaMotion 动效引擎")
 * -------------------------------------------------------------------------- */
static int32_t render_ui(const struct canopus_context_v1 *ctx,
                         struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = (struct canopus_ui_tree_v1 *)0;
    static char stat_buf[80];
    static char timing[80];
    uint32_t pos = 0u;
    int32_t rc;
    uint32_t has_fg = mvg_api_has_frosted_glass();

    if (!ctx || !ctx->ui || !ui) return -1;
    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || !tree) return rc;

    pos = mvg_append_str(stat_buf, 0u, sizeof(stat_buf),
                         has_fg ? "VG-Lite + Q12液态玻璃 · " : "VG-Lite 独立模式 · ");
    pos = mvg_append_u32(stat_buf, pos, sizeof(stat_buf), g_mvg.last_frame_ms);
    pos = mvg_append_str(stat_buf, pos, sizeof(stat_buf), " ms/帧 (");
    pos = mvg_append_u32(stat_buf, pos, sizeof(stat_buf), g_mvg.frame_count);
    (void)mvg_append_str(stat_buf, pos, sizeof(stat_buf), " 帧)");
    pos = mvg_append_str(timing, 0u, sizeof(timing), "峰值 ");
    pos = mvg_append_u32(timing, pos, sizeof(timing), g_mvg.peak_frame_ms);
    pos = mvg_append_str(timing, pos, sizeof(timing), " ms 超时 ");
    pos = mvg_append_u32(timing, pos, sizeof(timing), g_mvg.over_budget);
    pos = mvg_append_str(timing, pos, sizeof(timing), " 失败 ");
    pos = mvg_append_u32(timing, pos, sizeof(timing), g_mvg.draw_errors);
    if (g_mvg.draw_errors > 0u) {
        pos = mvg_append_str(timing, pos, sizeof(timing), " (");
        pos = mvg_append_u32(timing, pos, sizeof(timing), (uint32_t)g_mvg.last_rc_clear);
        pos = mvg_append_str(timing, pos, sizeof(timing), "/");
        pos = mvg_append_u32(timing, pos, sizeof(timing), (uint32_t)g_mvg.last_rc_draw);
        pos = mvg_append_str(timing, pos, sizeof(timing), "/");
        pos = mvg_append_u32(timing, pos, sizeof(timing), (uint32_t)g_mvg.last_rc_finish);
        (void)mvg_append_str(timing, pos, sizeof(timing), ")");
    }

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "VelaMotion", mvg_strlen("VelaMotion")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "硬件矢量 + 弹簧物理 v0.4", mvg_strlen("硬件矢量 + 弹簧物理 v0.4")
        };
        rc = ctx->ui->section(tree, 10u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st = {
            sizeof(st), "引擎状态", mvg_strlen("引擎状态"),
            stat_buf, mvg_strlen(stat_buf)
        };
        rc = ctx->ui->status_row(tree, 11u, &st);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 perf = {
            sizeof(perf), "绘制统计", mvg_strlen("绘制统计"), timing, mvg_strlen(timing)
        };
        rc = ctx->ui->status_row(tree, 15u, &perf);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 a1 = {
            sizeof(a1),
            "液态玻璃灵动胶囊演示", mvg_strlen("液态玻璃灵动胶囊演示"),
            "弹簧形变 · 随动高光 · 可选毛玻璃底图", mvg_strlen("弹簧形变 · 随动高光 · 可选毛玻璃底图"),
            EV_DEMO_LIQUID_PILL, 1u
        };
        rc = ctx->ui->action_row(tree, 12u, &a1);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 a2 = {
            sizeof(a2),
            "HyperOS 4 矢量形变开关", mvg_strlen("HyperOS 4 矢量形变开关"),
            ".vmot 三次贝塞尔实时插值 + 可打断弹簧", mvg_strlen(".vmot 三次贝塞尔实时插值 + 可打断弹簧"),
            EV_DEMO_MORPH_TOGGLES, 1u
        };
        rc = ctx->ui->action_row(tree, 13u, &a2);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 a3 = {
            sizeof(a3),
            "触发顶部灵动药丸通知", mvg_strlen("触发顶部灵动药丸通知"),
            "验证快应用/模块共享灵动药丸接口", mvg_strlen("验证快应用/模块共享灵动药丸接口"),
            EV_DEMO_DYNAMIC_TOAST, 1u
        };
        rc = ctx->ui->action_row(tree, 14u, &a3);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 a4 = {
            sizeof(a4),
            "HyperOS 4 液态呼吸光环", mvg_strlen("HyperOS 4 液态呼吸光环"),
            "60fps 硬件光环 + 呼吸H4/压力H4/睡眠H4共享引擎", mvg_strlen("60fps 硬件光环 + 呼吸H4/压力H4/睡眠H4共享引擎"),
            EV_DEMO_BREATH_VIZ, 1u
        };
        rc = ctx->ui->action_row(tree, 16u, &a4);
    }
    if (rc == CANOPUS_UI_OK) {
        static char ev_sub[80];
        uint32_t epos = mvg_append_str(ev_sub, 0u, sizeof(ev_sub),
                                       "监听充电/高心率 · 已触发 ");
        epos = mvg_append_u32(ev_sub, epos, sizeof(ev_sub), g_mvg.sys_pill_count);
        (void)mvg_append_str(ev_sub, epos, sizeof(ev_sub), " 次");
        const char *ev_title = g_mvg.sys_events_enabled
            ? "系统事件灵动药丸: 已开启"
            : "系统事件灵动药丸: 已关闭";
        struct canopus_ui_action_row_props_v1 a5 = {
            sizeof(a5),
            ev_title, mvg_strlen(ev_title),
            ev_sub, mvg_strlen(ev_sub),
            EV_TOGGLE_SYS_EVENTS, 1u
        };
        rc = ctx->ui->action_row(tree, 17u, &a5);
    }

    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) return ctx->ui->tree_commit(tree);
    ctx->ui->tree_abort(tree);
    return rc;
}

static int32_t ui_on_open(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    g_mvg.ctx     = ctx;
    g_mvg.ui_ctx  = ui;
    g_mvg.ui_open = 1u;
    return render_ui(ctx, ui);
}

static int32_t ui_on_event(const struct canopus_context_v1 *ctx,
                           struct canopus_ui_context_v1 *ui,
                           const struct canopus_ui_event_v1 *event, void *user_data)
{
    (void)user_data;
    if (!event) return CANOPUS_UI_OK;
    if (event->type != CANOPUS_UI_EVENT_ACTIVATE &&
        event->type != CANOPUS_UI_EVENT_VALUE_CHANGED) {
        return CANOPUS_UI_OK;
    }
    g_mvg.ui_ctx = ui;
    if (event->event_id == EV_DEMO_LIQUID_PILL) {
        mvg_open_demo(MVG_MODE_LIQUID_PILL);
    } else if (event->event_id == EV_DEMO_MORPH_TOGGLES) {
        mvg_open_demo(MVG_MODE_MORPH_TOGGLES);
    } else if (event->event_id == EV_DEMO_DYNAMIC_TOAST) {
        (void)mvg_api_show_pill("VelaMotion", 2400u);
    } else if (event->event_id == EV_DEMO_BREATH_VIZ) {
        (void)mvg_api_show_breath_viz(4000u, 0u, 4000u, 60u);
    } else if (event->event_id == EV_TOGGLE_SYS_EVENTS) {
        g_mvg.sys_events_enabled = g_mvg.sys_events_enabled ? 0u : 1u;
        if (g_mvg.sys_events_enabled) {
            g_mvg.prev_charging = -1;
            mvg_uorb_open_all();
        } else {
            mvg_uorb_close_all();
        }
    }
    return render_ui(ctx, ui);
}

static int32_t ui_on_back(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)ctx; (void)ui; (void)user_data;
    mvg_close_demo();
    return 1;
}

static void ui_on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)ctx; (void)user_data;
    mvg_close_demo();
    g_mvg.ui_open = 0u;
    g_mvg.ui_ctx  = (struct canopus_ui_context_v1 *)0;
}

static const struct canopus_ui_entry_v1 s_ui_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "VelaMotion",
    ui_on_open,
    ui_on_event,
    ui_on_back,
    ui_on_close,
    0,
    0u,
    0,
    0,
};

/* --------------------------------------------------------------------------
 * Canopus Module Lifecycle
 * -------------------------------------------------------------------------- */
static void mvg_ensure_init(const struct canopus_context_v1 *ctx)
{
    if (!g_mvg.initialized) {
        mvg_zero(&g_mvg, (uint32_t)sizeof(g_mvg));
        g_mvg.ipc_timer_id       = -1;
        g_mvg.fd_screen          = -1;
        g_mvg.fd_battery         = -1;
        g_mvg.fd_hr              = -1;
        g_mvg.prev_charging      = -1;
        g_mvg.screen_on          = 1u;
        /* Default OFF for power & uORB sleep hygiene; user can toggle ON in panel */
        g_mvg.sys_events_enabled = 0u;
        if (ctx && ctx->fs && ctx->fs->open && ctx->fs->close) {
            int32_t kfd = ctx->fs->open(ctx, MVG_NO_EVENTS_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_mvg.sys_events_enabled = 0u;
            }
        }
        g_mvg.initialized        = 1u;
    }
    g_mvg.ctx = ctx;
}

static int32_t mvg_prepare(const struct canopus_context_v1 *ctx)
{
    mvg_ensure_init(ctx);
    return 0;
}

static int32_t mvg_activate(const struct canopus_context_v1 *ctx)
{
    mvg_ensure_init(ctx);
    if (ctx && ctx->ui && ctx->ui->set_entry) {
        (void)ctx->ui->set_entry(ctx, &s_ui_entry);
    }
    mvg_publish_abi();
    if (g_mvg.sys_events_enabled) {
        mvg_uorb_open_all();
    }

    if (ctx && ctx->time && ctx->time->timer_create && ctx->time->timer_start) {
        if (g_mvg.ipc_timer_id < 0) {
            g_mvg.ipc_timer_id = ctx->time->timer_create(
                ctx, MVG_IPC_POLL_MS, 1, mvg_poll_ipc, (void *)0);
            if (g_mvg.ipc_timer_id >= 0) {
                (void)ctx->time->timer_start(ctx, g_mvg.ipc_timer_id);
            }
        }
    }
    return 0;
}

static int32_t mvg_deactivate(const struct canopus_context_v1 *ctx)
{
    mvg_close_demo();
    mvg_close_pill();
    mvg_uorb_close_all();
    if (g_mvg.ipc_timer_id >= 0 && ctx && ctx->time) {
        if (ctx->time->timer_stop) (void)ctx->time->timer_stop(ctx, g_mvg.ipc_timer_id);
        if (ctx->time->timer_destroy) (void)ctx->time->timer_destroy(ctx, g_mvg.ipc_timer_id);
        g_mvg.ipc_timer_id = -1;
    }
    mvg_unpublish_abi();
    if (ctx && ctx->ui && ctx->ui->set_entry) {
        (void)ctx->ui->set_entry(ctx, (const struct canopus_ui_entry_v1 *)0);
    }
    return 0;
}

static int32_t mvg_stop(const struct canopus_context_v1 *ctx)
{
    return mvg_deactivate(ctx);
}

static int32_t mvg_query(struct canopus_status_writer_v1 *writer)
{
    (void)writer;
    return 0;
}

static struct canopus_module_descriptor_v1 s_descriptor = {
    sizeof(struct canopus_module_descriptor_v1),
    CANOPUS_ABI_MAJOR,
    CANOPUS_ABI_MINOR,
    0u,
    MVG_MODULE_ID,
    MVG_MODULE_VERSION,
    "motion-vg-o65m",
    "",
    mvg_prepare,
    mvg_activate,
    mvg_deactivate,
    mvg_stop,
    mvg_query,
    0,
    0,
};

static int mvg_register_self(const struct canopus_context_v1 *ctx)
{
    const char *tid = CANOPUS_TARGET_ID;
    uint32_t i = 0u;
    while (tid[i] != '\0' && i + 1u < (uint32_t)sizeof(s_descriptor.target_id)) {
        s_descriptor.target_id[i] = (uint8_t)tid[i];
        i++;
    }
    s_descriptor.target_id[i] = 0u;
    return canopus_module_register(ctx, &s_descriptor);
}

__attribute__((constructor)) static void canopus_module_entry(
    const struct canopus_context_v1 *ctx)
{
    (void)mvg_register_self(ctx);
}

#ifdef CANOPUS_SUP_ET_REL_ENTRY
int module_initialize(void *modinfo);
int __attribute__((used)) module_initialize(void *modinfo)
{
    (void)modinfo;
    return mvg_register_self((const struct canopus_context_v1 *)0);
}
#endif
