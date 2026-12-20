/*
 * vglite_demo.c — REDMI Watch 5 eSIM (o65m, FW 3.110.078)
 * Vivante VG-Lite 2.5D Hardware Vector GPU Verification & Live Demo (Canopus ABI v2)
 *
 * Zero firmware binary patch, zero libc, zero libm, zero malloc.
 * Provides two on-watch tests inside Canopus Manager -> "VG-Lite GPU 测试":
 *   1. One-tap hardware self-test: allocates a 128x128 BGRA8888 GPU buffer via
 *      `vg_lite_allocate`, queries hardware features, runs `vg_lite_clear`,
 *      linear-gradient antialiased cubic-Bezier `vg_lite_draw_grad`, solid
 *      `vg_lite_draw`, and `vg_lite_finish`, then verifies non-background pixel
 *      rasterization + FNV-1a checksum and frees all GPU memory.
 *   2. Live 30 FPS fullscreen demo: creates a centered 240x240 `lv_image` on
 *      `lv_layer_top()` backed zero-copy by `vg_lite_buffer_t.memory` and
 *      animates a rotating gradient Bezier star + pulsing core directly on the
 *      Vivante GPU. Tap anywhere on screen to close and free GPU memory.
 */

#include <stdint.h>
#include <stddef.h>

#include "canopus_module_entry.h"
#include "canopus_ui.h"
#include "o65m_vg_lite.h"

#define VG_MODULE_ID      "vglite_demo"
#define VG_MODULE_VERSION "1.0.1"

#ifndef CANOPUS_TARGET_ID
#define CANOPUS_TARGET_ID "redmi-watch-5-esim-3.110.078"
#endif

/* --------------------------------------------------------------------------
 * Verified o65m 3.110.078 LVGL v9 Thumb-2 Addresses (base 0x605C0000)
 * -------------------------------------------------------------------------- */
#define FW_LV_LAYER_TOP                0x609b91d9u
#define FW_LV_OBJ_CREATE               0x609ae2b9u
#define FW_LV_OBJ_DELETE               0x609b6d41u
#define FW_LV_OBJ_SET_SIZE             0x609af875u
#define FW_LV_OBJ_ALIGN                0x609afaadu
#define FW_LV_OBJ_ADD_FLAG             0x609ae2d9u
#define FW_LV_OBJ_CLEAR_FLAG           0x609ae385u
#define FW_LV_OBJ_ADD_EVENT_CB         0x609af391u
#define FW_LV_OBJ_SET_LOCAL_STYLE_PROP 0x609b53b1u
#define FW_LV_OBJ_REMOVE_STYLE_ALL     0x609b50d1u
#define FW_LV_OBJ_INVALIDATE           0x609b07f1u
#define FW_LV_IMAGE_CREATE             0x60aa214du
#define FW_LV_IMAGE_SET_SRC            0x60aa2655u
#define FW_LV_LABEL_CREATE             0x60aa3509u
#define FW_LV_LABEL_SET_TEXT           0x60aa40b5u
#define FW_LV_EVENT_GET_CODE           0x60a5d931u
#define FW_LV_TIMER_CREATE             0x60a616f5u
#define FW_LV_TIMER_DEL                0x60a61769u
#define FW_LVX_STYLE_APPLY             0x60b4a5bdu
#define FW_STYLE_MISANS_MEDIUM_24      0x61ba53ecu

#define VG_SCREEN_W                    432
#define VG_SCREEN_H                    514
#define VG_DEMO_W                      240
#define VG_DEMO_H                      240
#define VG_TEST_W                      128
#define VG_TEST_H                      128
#define VG_FRAME_PERIOD_MS             33u

#define VG_ALIGN_TOP_LEFT              1u
#define VG_ALIGN_BOTTOM_MID            5u
#define VG_ALIGN_CENTER                9u
#define VG_FLAG_CLICKABLE              (1u << 1)
#define VG_FLAG_SCROLLABLE             (1u << 4)
#define VG_EVENT_CLICKED               7u
#define VG_STYLE_RADIUS                12u
#define VG_STYLE_BG_COLOR              28u
#define VG_STYLE_BG_OPA                29u
#define VG_STYLE_TEXT_COLOR            88u

#define VG_LV_IMG_MAGIC                0x19u
#define VG_LV_CF_ARGB8888              0x10u

/* UI event IDs */
#define EV_RUN_SELFTEST                201u
#define EV_TOGGLE_OVERLAY              202u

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

/* LVGL v9 image descriptor (28 bytes, verified against manager_icon.bin) */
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
} vg_lv_image_dsc_t;

/* --------------------------------------------------------------------------
 * Tiny zero-libc helpers & 64-step sin/cos LUT
 * -------------------------------------------------------------------------- */
static void vg_zero(void *dst, uint32_t n)
{
    uint8_t *p = (uint8_t *)dst;
    uint32_t i;
    for (i = 0u; i < n; i++) p[i] = 0u;
}

static uint32_t vg_strlen(const char *s)
{
    uint32_t n = 0u;
    if (!s) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

static uint32_t vg_append_str(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (!dst || cap == 0u || !src) return pos;
    while (src[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = src[i++];
    }
    dst[pos] = '\0';
    return pos;
}

static uint32_t vg_append_i32(char *dst, uint32_t pos, uint32_t cap, int32_t val)
{
    char tmp[16];
    uint32_t n = 0u;
    uint32_t u;
    if (val < 0) {
        if (pos + 1u < cap) dst[pos++] = '-';
        u = (uint32_t)(-(val + 1)) + 1u;
    } else {
        u = (uint32_t)val;
    }
    if (u == 0u) {
        tmp[n++] = '0';
    } else {
        while (u > 0u && n < sizeof(tmp)) {
            tmp[n++] = (char)('0' + (u % 10u));
            u /= 10u;
        }
    }
    while (n > 0u && pos + 1u < cap) {
        dst[pos++] = tmp[--n];
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static uint32_t vg_append_hex8(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
{
    static const char hex[] = "0123456789ABCDEF";
    int i;
    for (i = 7; i >= 0; i--) {
        if (pos + 1u >= cap) break;
        dst[pos++] = hex[(val >> (uint32_t)(i * 4)) & 0xFu];
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

/* Quarter-wave sine LUT (17 entries for 0..90 deg in 5.625 deg steps) */
static const float s_qsin[17] = {
    0.000000f, 0.098017f, 0.195090f, 0.290285f,
    0.382683f, 0.471397f, 0.555570f, 0.634393f,
    0.707107f, 0.773010f, 0.831470f, 0.881921f,
    0.923880f, 0.956940f, 0.980785f, 0.995185f,
    1.000000f
};

static float vg_sin64(uint32_t step)
{
    uint32_t idx = step & 63u;
    if (idx <= 16u) return  s_qsin[idx];
    if (idx <= 32u) return  s_qsin[32u - idx];
    if (idx <= 48u) return -s_qsin[idx - 32u];
    return -s_qsin[64u - idx];
}

static float vg_cos64(uint32_t step)
{
    return vg_sin64(step + 16u);
}

/* --------------------------------------------------------------------------
 * Static FP32 Cubic-Bezier Vector Paths (4-point curved star + smooth diamond)
 * Encoded as Vivante VLE FP32 command stream: 32-bit opcode + float coords.
 * -------------------------------------------------------------------------- */
typedef union {
    uint32_t u;
    float    f;
} vg_vle_word_t;

/* 4-petal smooth cubic-Bezier star centered at (0, 0), radius ~88 px */
static const vg_vle_word_t s_star_vle[] = {
    { .u = VLC_OP_MOVE  }, { .f =   0.0f }, { .f = -88.0f },
    { .u = VLC_OP_CUBIC }, { .f =  18.0f }, { .f = -26.0f },
                           { .f =  26.0f }, { .f = -18.0f },
                           { .f =  88.0f }, { .f =   0.0f },
    { .u = VLC_OP_CUBIC }, { .f =  26.0f }, { .f =  18.0f },
                           { .f =  18.0f }, { .f =  26.0f },
                           { .f =   0.0f }, { .f =  88.0f },
    { .u = VLC_OP_CUBIC }, { .f = -18.0f }, { .f =  26.0f },
                           { .f = -26.0f }, { .f =  18.0f },
                           { .f = -88.0f }, { .f =   0.0f },
    { .u = VLC_OP_CUBIC }, { .f = -26.0f }, { .f = -18.0f },
                           { .f = -18.0f }, { .f = -26.0f },
                           { .f =   0.0f }, { .f = -88.0f },
    { .u = VLC_OP_CLOSE },
    { .u = VLC_OP_END   },
};

/* Smooth cubic-Bezier circle centered at (0, 0), radius 28 px (k = 0.5523 * 28 = 15.46) */
static const vg_vle_word_t s_orb_vle[] = {
    { .u = VLC_OP_MOVE  }, { .f =   0.0f }, { .f = -28.0f },
    { .u = VLC_OP_CUBIC }, { .f =  15.5f }, { .f = -28.0f },
                           { .f =  28.0f }, { .f = -15.5f },
                           { .f =  28.0f }, { .f =   0.0f },
    { .u = VLC_OP_CUBIC }, { .f =  28.0f }, { .f =  15.5f },
                           { .f =  15.5f }, { .f =  28.0f },
                           { .f =   0.0f }, { .f =  28.0f },
    { .u = VLC_OP_CUBIC }, { .f = -15.5f }, { .f =  28.0f },
                           { .f = -28.0f }, { .f =  15.5f },
                           { .f = -28.0f }, { .f =   0.0f },
    { .u = VLC_OP_CUBIC }, { .f = -28.0f }, { .f = -15.5f },
                           { .f = -15.5f }, { .f = -28.0f },
                           { .f =   0.0f }, { .f = -28.0f },
    { .u = VLC_OP_CLOSE },
    { .u = VLC_OP_END   },
};

static void vg_init_static_path(vg_lite_path_t *p, const vg_vle_word_t *vle,
                                uint32_t byte_len, float half_extent)
{
    vg_zero(p, (uint32_t)sizeof(*p));
    p->bounding_box[0] = -half_extent;
    p->bounding_box[1] = -half_extent;
    p->bounding_box[2] =  half_extent;
    p->bounding_box[3] =  half_extent;
    p->quality         = VG_LITE_HIGH;
    p->format          = VG_LITE_FP32;
    p->path_length     = byte_len;
    p->path            = (void *)(uintptr_t)vle;
    p->path_changed    = 1;
    p->pdata_internal  = 0;
    p->path_type       = VG_LITE_DRAW_FILL_PATH;
    p->add_end         = 0u;
}

/* --------------------------------------------------------------------------
 * Module State
 * -------------------------------------------------------------------------- */
typedef struct {
    const struct canopus_context_v1 *ctx;
    struct canopus_ui_context_v1 *ui_ctx;
    uint32_t initialized;
    uint32_t ui_open;

    /* Self-test results */
    uint32_t test_ran;
    int32_t  rc_alloc;
    int32_t  rc_clear;
    int32_t  rc_grad;
    int32_t  rc_draw_grad;
    int32_t  rc_draw;
    int32_t  rc_finish;
    uint32_t changed_pixels;
    uint32_t checksum;
    uint32_t feature_mask;

    /* Live overlay state */
    uint32_t overlay_active;
    uint32_t frame_step;
    uint32_t frame_count;
    void    *overlay_obj;
    void    *img_obj;
    void    *timer_obj;
    vg_lite_buffer_t          fb;
    vg_lite_linear_gradient_t grad;
    uint32_t                  grad_ready;
    vg_lite_path_t            star_path;
    vg_lite_path_t            orb_path;
    vg_lv_image_dsc_t         img_dsc;
} vg_demo_state_t;

static vg_demo_state_t g_vg;

static int32_t render_ui(const struct canopus_context_v1 *ctx,
                         struct canopus_ui_context_v1 *ui);

/* --------------------------------------------------------------------------
 * GPU Rendering Core (shared by self-test & live 30 FPS demo)
 * -------------------------------------------------------------------------- */
static int32_t vg_setup_gradient(vg_lite_linear_gradient_t *g, float span_px)
{
    static uint32_t colors[3] = { 0xFF00F0FFu, 0xFF3B82F6u, 0xFFFF2E93u };
    static uint32_t stops[3]  = { 0u, 128u, 255u };
    vg_lite_error_t rc;
    vg_lite_matrix_t *gm;

    vg_zero(g, (uint32_t)sizeof(*g));
    rc = o65m_vg_lite_init_grad(g);
    if (rc != VG_LITE_SUCCESS) return rc;

    rc = o65m_vg_lite_set_grad(g, 3u, colors, stops);
    if (rc != VG_LITE_SUCCESS) {
        (void)o65m_vg_lite_clear_grad(g);
        return rc;
    }

    rc = o65m_vg_lite_update_grad(g);
    if (rc != VG_LITE_SUCCESS) {
        (void)o65m_vg_lite_clear_grad(g);
        return rc;
    }

    gm = o65m_vg_lite_get_grad_matrix(g);
    if (gm) {
        /* Map 0..256 gradient ramp across [-span/2 .. +span/2] */
        o65m_vg_mat_set_trs(gm, 0.0f, 0.0f, 1.0f, 0.0f, span_px / 256.0f, 1.0f);
    }
    return VG_LITE_SUCCESS;
}

static vg_lite_buffer_t s_st_buf;
static vg_lite_linear_gradient_t s_st_grad;
static vg_lite_path_t s_st_star_p;
static vg_lite_path_t s_st_orb_p;
static vg_lite_matrix_t s_st_mat;

static void vg_run_selftest(void)
{
    #define buf s_st_buf
    #define grad s_st_grad
    #define star_p s_st_star_p
    #define orb_p s_st_orb_p
    #define mat s_st_mat
    const uint32_t bg_color = 0xFF10141Au;
    uint32_t f, mask = 0u;

    g_vg.test_ran = 1u;
    g_vg.rc_alloc = -1;
    g_vg.rc_clear = -1;
    g_vg.rc_grad = -1;
    g_vg.rc_draw_grad = -1;
    g_vg.rc_draw = -1;
    g_vg.rc_finish = -1;
    g_vg.changed_pixels = 0u;
    g_vg.checksum = 0u;

    for (f = 0u; f < 16u; f++) {
        if (o65m_vg_lite_query_feature(f)) mask |= (1u << f);
    }
    g_vg.feature_mask = mask;

    vg_zero(&buf, (uint32_t)sizeof(buf));
    buf.width    = VG_TEST_W;
    buf.height   = VG_TEST_H;
    buf.format   = VG_LITE_BGRA8888;
    buf.mem_mode = VG_LITE_LINEAR;

    g_vg.rc_alloc = o65m_vg_lite_allocate(&buf);
    if (g_vg.rc_alloc != VG_LITE_SUCCESS || !buf.memory) return;

    (void)o65m_vg_lite_set_scissor(0, 0, VG_TEST_W, VG_TEST_H);
    g_vg.rc_clear = o65m_vg_lite_clear(&buf, 0, bg_color);
    g_vg.rc_grad  = vg_setup_gradient(&grad, (float)VG_TEST_W);

    vg_init_static_path(&star_p, s_star_vle, (uint32_t)sizeof(s_star_vle), 90.0f);
    vg_init_static_path(&orb_p,  s_orb_vle,  (uint32_t)sizeof(s_orb_vle),  30.0f);

    o65m_vg_mat_set_trs(&mat,
                        (float)VG_TEST_W * 0.5f, (float)VG_TEST_H * 0.5f,
                        vg_cos64(4u), vg_sin64(4u), 0.62f, 0.62f);

    if (g_vg.rc_grad == VG_LITE_SUCCESS) {
        g_vg.rc_draw_grad = o65m_vg_lite_draw_grad(
            &buf, &star_p, VG_LITE_FILL_EVEN_ODD, &mat, &grad, VG_LITE_BLEND_SRC_OVER);
    }

    o65m_vg_mat_set_trs(&mat,
                        (float)VG_TEST_W * 0.5f, (float)VG_TEST_H * 0.5f,
                        1.0f, 0.0f, 0.70f, 0.70f);
    g_vg.rc_draw = o65m_vg_lite_draw(
        &buf, &orb_p, VG_LITE_FILL_EVEN_ODD, &mat, VG_LITE_BLEND_SRC_OVER, 0xFFF8FAFCu);

    g_vg.rc_finish = o65m_vg_lite_finish();
    (void)o65m_vg_lite_set_scissor(0, 0, 432, 514);

    /* Count rasterized non-background pixels & compute FNV-1a checksum */
    if (g_vg.rc_finish == VG_LITE_SUCCESS && buf.memory) {
        const uint32_t *px = (const uint32_t *)buf.memory;
        uint32_t row_words = (uint32_t)buf.stride / 4u;
        uint32_t y, x, diff = 0u, h = 2166136261u;
        if (row_words < (uint32_t)VG_TEST_W) row_words = (uint32_t)VG_TEST_W;
        for (y = 0u; y < (uint32_t)VG_TEST_H; y++) {
            const uint32_t *line = px + y * row_words;
            for (x = 0u; x < (uint32_t)VG_TEST_W; x++) {
                uint32_t c = line[x];
                if (c != bg_color) diff++;
                h ^= c;
                h *= 16777619u;
            }
        }
        g_vg.changed_pixels = diff;
        g_vg.checksum = h;
    }

    if (g_vg.rc_grad == VG_LITE_SUCCESS) {
        (void)o65m_vg_lite_clear_grad(&grad);
    }
    (void)o65m_vg_lite_free(&buf);
    #undef buf
    #undef grad
    #undef star_p
    #undef orb_p
    #undef mat
}

/* --------------------------------------------------------------------------
 * Live 30 FPS Fullscreen VG-Lite Overlay
 * -------------------------------------------------------------------------- */
static void vg_render_live_frame(void)
{
    vg_lite_matrix_t mat;
    float cx = (float)VG_DEMO_W * 0.5f;
    float cy = (float)VG_DEMO_H * 0.5f;
    float ca, sa, pulse;

    if (!g_vg.overlay_active || !g_vg.fb.memory) return;

    (void)o65m_vg_lite_set_scissor(0, 0, VG_DEMO_W, VG_DEMO_H);
    (void)o65m_vg_lite_clear(&g_vg.fb, 0, 0xFF0A0E17u);

    /* Outer rotating gradient cubic-Bezier star */
    ca = vg_cos64(g_vg.frame_step);
    sa = vg_sin64(g_vg.frame_step);
    o65m_vg_mat_set_trs(&mat, cx, cy, ca, sa, 1.15f, 1.15f);
    if (g_vg.grad_ready) {
        (void)o65m_vg_lite_draw_grad(
            &g_vg.fb, &g_vg.star_path, VG_LITE_FILL_EVEN_ODD,
            &mat, &g_vg.grad, VG_LITE_BLEND_SRC_OVER);
    } else {
        (void)o65m_vg_lite_draw(
            &g_vg.fb, &g_vg.star_path, VG_LITE_FILL_EVEN_ODD,
            &mat, VG_LITE_BLEND_SRC_OVER, 0xFF38BDF8u);
    }

    /* Counter-rotating translucent secondary star */
    ca = vg_cos64(64u - ((g_vg.frame_step * 2u) & 63u));
    sa = vg_sin64(64u - ((g_vg.frame_step * 2u) & 63u));
    o65m_vg_mat_set_trs(&mat, cx, cy, ca, sa, 0.72f, 0.72f);
    (void)o65m_vg_lite_draw(
        &g_vg.fb, &g_vg.star_path, VG_LITE_FILL_EVEN_ODD,
        &mat, VG_LITE_BLEND_SRC_OVER, 0x99F472B6u);

    /* Pulsing antialiased center orb */
    pulse = 0.85f + 0.25f * vg_sin64(g_vg.frame_step * 2u);
    o65m_vg_mat_set_trs(&mat, cx, cy, 1.0f, 0.0f, pulse, pulse);
    (void)o65m_vg_lite_draw(
        &g_vg.fb, &g_vg.orb_path, VG_LITE_FILL_EVEN_ODD,
        &mat, VG_LITE_BLEND_SRC_OVER, 0xFFF8FAFCu);

    (void)o65m_vg_lite_finish();
    (void)o65m_vg_lite_set_scissor(0, 0, 432, 514);

    g_vg.frame_step = (g_vg.frame_step + 1u) & 63u;
    g_vg.frame_count++;

    if (g_vg.img_obj) {
        CALL_FW(fn_lv_obj_invalidate_t, FW_LV_OBJ_INVALIDATE)(g_vg.img_obj);
    }
}

static void vg_live_timer_cb(void *timer)
{
    (void)timer;
    vg_render_live_frame();
}

static void vg_close_overlay(void)
{
    if (g_vg.timer_obj) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_vg.timer_obj);
        g_vg.timer_obj = 0;
    }
    if (g_vg.overlay_obj) {
        CALL_FW(fn_lv_obj_delete_t, FW_LV_OBJ_DELETE)(g_vg.overlay_obj);
        g_vg.overlay_obj = 0;
        g_vg.img_obj = 0;
    }
    if (g_vg.grad_ready) {
        (void)o65m_vg_lite_clear_grad(&g_vg.grad);
        g_vg.grad_ready = 0u;
    }
    if (g_vg.fb.handle || g_vg.fb.memory) {
        (void)o65m_vg_lite_free(&g_vg.fb);
        vg_zero(&g_vg.fb, (uint32_t)sizeof(g_vg.fb));
    }
    g_vg.overlay_active = 0u;
}

static void vg_on_overlay_click(void *event)
{
    uint32_t code = CALL_FW(fn_lv_event_get_code_t, FW_LV_EVENT_GET_CODE)(event);
    if (code != VG_EVENT_CLICKED) return;
    vg_close_overlay();
    if (g_vg.ui_open && g_vg.ctx && g_vg.ui_ctx) {
        (void)render_ui(g_vg.ctx, g_vg.ui_ctx);
    }
}

static void vg_open_overlay(void)
{
    void *top_layer;
    void *ov;
    void *img;
    void *lbl;

    if (g_vg.overlay_active) return;

    vg_zero(&g_vg.fb, (uint32_t)sizeof(g_vg.fb));
    g_vg.fb.width    = VG_DEMO_W;
    g_vg.fb.height   = VG_DEMO_H;
    g_vg.fb.format   = VG_LITE_BGRA8888;
    g_vg.fb.mem_mode = VG_LITE_LINEAR;

    if (o65m_vg_lite_allocate(&g_vg.fb) != VG_LITE_SUCCESS || !g_vg.fb.memory) {
        return;
    }

    g_vg.grad_ready = (vg_setup_gradient(&g_vg.grad, (float)VG_DEMO_W) == VG_LITE_SUCCESS) ? 1u : 0u;
    vg_init_static_path(&g_vg.star_path, s_star_vle, (uint32_t)sizeof(s_star_vle), 90.0f);
    vg_init_static_path(&g_vg.orb_path,  s_orb_vle,  (uint32_t)sizeof(s_orb_vle),  30.0f);

    top_layer = CALL_FW(fn_lv_layer_top_t, FW_LV_LAYER_TOP)(0);
    if (!top_layer) {
        vg_close_overlay();
        return;
    }

    ov = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(top_layer, 0);
    if (!ov) {
        vg_close_overlay();
        return;
    }
    CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(ov);
    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(ov, VG_SCREEN_W, VG_SCREEN_H);
    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(ov, VG_ALIGN_TOP_LEFT, 0, 0);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(ov, VG_FLAG_SCROLLABLE);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(ov, VG_FLAG_CLICKABLE);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(ov, VG_STYLE_BG_COLOR, 0x0A0E17u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(ov, VG_STYLE_BG_OPA, 255u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(ov, VG_STYLE_RADIUS, 0u, 0u);
    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
        ov, (void *)(uintptr_t)vg_on_overlay_click, VG_EVENT_CLICKED, 0);
    g_vg.overlay_obj = ov;

    /* Prepare LVGL v9 image descriptor pointing zero-copy to VG-Lite buffer */
    vg_zero(&g_vg.img_dsc, (uint32_t)sizeof(g_vg.img_dsc));
    g_vg.img_dsc.magic     = VG_LV_IMG_MAGIC;
    g_vg.img_dsc.cf        = VG_LV_CF_ARGB8888;
    g_vg.img_dsc.flags     = 0x0001u | 0x0002u; /* PREMULTIPLIED | MODIFIABLE: zero-copy live frames */
    g_vg.img_dsc.w         = (uint32_t)g_vg.fb.width;
    g_vg.img_dsc.h         = (uint32_t)g_vg.fb.height;
    g_vg.img_dsc.stride    = (uint32_t)g_vg.fb.stride;
    g_vg.img_dsc.data_size = (uint32_t)(g_vg.fb.stride * g_vg.fb.height);
    g_vg.img_dsc.data      = (const uint8_t *)g_vg.fb.memory;

    img = CALL_FW(fn_lv_image_create_t, FW_LV_IMAGE_CREATE)(ov, 0);
    if (!img) {
        vg_close_overlay();
        return;
    }
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(img, VG_FLAG_CLICKABLE);
    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(img, VG_ALIGN_CENTER, 0, -16);
    g_vg.img_obj = img;

    lbl = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(ov, 0);
    if (lbl) {
        CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(
            lbl, (const void *)(uintptr_t)FW_STYLE_MISANS_MEDIUM_24);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            lbl, VG_STYLE_TEXT_COLOR, 0xCBD5E1u, 0u);
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(
            lbl, "VG-Lite 2.5D GPU · 点击退出");
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(lbl, VG_ALIGN_BOTTOM_MID, 0, -48);
    }

    g_vg.overlay_active = 1u;
    g_vg.frame_step = 0u;
    g_vg.frame_count = 0u;

    /* Render first frame before binding source & starting 30 FPS timer */
    vg_render_live_frame();
    CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(img, &g_vg.img_dsc);
    g_vg.timer_obj = CALL_FW(fn_lv_timer_create_t, FW_LV_TIMER_CREATE)(
        vg_live_timer_cb, VG_FRAME_PERIOD_MS, 0);
}

/* --------------------------------------------------------------------------
 * Canopus Manager Native UI
 * -------------------------------------------------------------------------- */
static char s_vg_stat_buf[128];
static char s_vg_rc_buf[128];

static int32_t render_ui(const struct canopus_context_v1 *ctx,
                         struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    char *stat_buf = s_vg_stat_buf;
    char *rc_buf = s_vg_rc_buf;
    uint32_t pos = 0u;
    int32_t rc;

    if (!ctx || !ctx->ui || !ui) return -1;
    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || !tree) return rc;

    if (!g_vg.test_ran) {
        (void)vg_append_str(stat_buf, 0u, sizeof(s_vg_stat_buf), "尚未运行 · 点击下方开始硬件自检");
        (void)vg_append_str(rc_buf, 0u, sizeof(s_vg_rc_buf), "24 项 VG-Lite 符号已就绪 (零刷机)");
    } else {
        uint32_t ok = (g_vg.rc_alloc == 0 && g_vg.rc_clear == 0 &&
                       g_vg.rc_grad == 0 && g_vg.rc_draw_grad == 0 &&
                       g_vg.rc_draw == 0 && g_vg.rc_finish == 0 &&
                       g_vg.changed_pixels > 0u) ? 1u : 0u;
        pos = vg_append_str(stat_buf, 0u, sizeof(s_vg_stat_buf), ok ? "PASS · 渲染 " : "FAIL · 像素 ");
        pos = vg_append_i32(stat_buf, pos, sizeof(s_vg_stat_buf), (int32_t)g_vg.changed_pixels);
        pos = vg_append_str(stat_buf, pos, sizeof(s_vg_stat_buf), " px · CRC 0x");
        (void)vg_append_hex8(stat_buf, pos, sizeof(s_vg_stat_buf), g_vg.checksum);

        pos = vg_append_str(rc_buf, 0u, sizeof(s_vg_rc_buf), "alloc=");
        pos = vg_append_i32(rc_buf, pos, sizeof(s_vg_rc_buf), g_vg.rc_alloc);
        pos = vg_append_str(rc_buf, pos, sizeof(s_vg_rc_buf), " grad=");
        pos = vg_append_i32(rc_buf, pos, sizeof(s_vg_rc_buf), g_vg.rc_draw_grad);
        pos = vg_append_str(rc_buf, pos, sizeof(s_vg_rc_buf), " draw=");
        pos = vg_append_i32(rc_buf, pos, sizeof(s_vg_rc_buf), g_vg.rc_draw);
        pos = vg_append_str(rc_buf, pos, sizeof(s_vg_rc_buf), " feat=0x");
        (void)vg_append_hex8(rc_buf, pos, sizeof(s_vg_rc_buf), g_vg.feature_mask);
    }

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "VG-Lite GPU 测试", vg_strlen("VG-Lite GPU 测试")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "Vivante 2.5D 硬件矢量 v1.0", vg_strlen("Vivante 2.5D 硬件矢量 v1.0")
        };
        rc = ctx->ui->section(tree, 10u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st = {
            sizeof(st), "自检结果", vg_strlen("自检结果"),
            stat_buf, vg_strlen(stat_buf)
        };
        rc = ctx->ui->status_row(tree, 11u, &st);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st2 = {
            sizeof(st2), "驱动返回", vg_strlen("驱动返回"),
            rc_buf, vg_strlen(rc_buf)
        };
        rc = ctx->ui->status_row(tree, 12u, &st2);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act1 = {
            sizeof(act1),
            "运行 GPU 硬件自检", vg_strlen("运行 GPU 硬件自检"),
            "测试 allocate/clear/grad/draw/finish", vg_strlen("测试 allocate/clear/grad/draw/finish"),
            EV_RUN_SELFTEST, 1u
        };
        rc = ctx->ui->action_row(tree, 13u, &act1);
    }
    if (rc == CANOPUS_UI_OK) {
        const char *detail = g_vg.overlay_active
            ? "动画运行中 · 点击关闭"
            : "240x240 抗锯齿渐变贝塞尔 30FPS 实机演示";
        struct canopus_ui_action_row_props_v1 act2 = {
            sizeof(act2),
            "启动全屏矢量动画", vg_strlen("启动全屏矢量动画"),
            detail, vg_strlen(detail),
            EV_TOGGLE_OVERLAY, 1u
        };
        rc = ctx->ui->action_row(tree, 14u, &act2);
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
    g_vg.ctx = ctx;
    g_vg.ui_ctx = ui;
    g_vg.ui_open = 1u;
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

    g_vg.ui_ctx = ui;
    if (event->event_id == EV_RUN_SELFTEST) {
        vg_run_selftest();
    } else if (event->event_id == EV_TOGGLE_OVERLAY) {
        if (g_vg.overlay_active) {
            vg_close_overlay();
        } else {
            vg_open_overlay();
        }
    }
    return render_ui(ctx, ui);
}

static int32_t ui_on_back(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)ctx;
    (void)ui;
    (void)user_data;
    if (g_vg.overlay_active) {
        vg_close_overlay();
        return 0;
    }
    return 1;
}

static void ui_on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)ctx;
    (void)user_data;
    vg_close_overlay();
    g_vg.ui_open = 0u;
    g_vg.ui_ctx = 0;
}

static const struct canopus_ui_entry_v1 s_ui_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "VG-Lite GPU 测试",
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
static void vg_ensure_init(const struct canopus_context_v1 *ctx)
{
    if (!g_vg.initialized) {
        vg_zero(&g_vg, (uint32_t)sizeof(g_vg));
        g_vg.initialized = 1u;
    }
    g_vg.ctx = ctx;
}

static int32_t vg_prepare(const struct canopus_context_v1 *ctx)
{
    vg_ensure_init(ctx);
    return 0;
}

static int32_t vg_activate(const struct canopus_context_v1 *ctx)
{
    vg_ensure_init(ctx);
    if (ctx != 0 && ctx->ui != 0 && ctx->ui->set_entry != 0) {
        (void)ctx->ui->set_entry(ctx, &s_ui_entry);
    }
    return 0;
}

static int32_t vg_deactivate(const struct canopus_context_v1 *ctx)
{
    vg_close_overlay();
    if (ctx != 0 && ctx->ui != 0 && ctx->ui->set_entry != 0) {
        (void)ctx->ui->set_entry(ctx, 0);
    }
    g_vg.ui_open = 0u;
    g_vg.ui_ctx = 0;
    return 0;
}

static int32_t vg_stop(const struct canopus_context_v1 *ctx)
{
    return vg_deactivate(ctx);
}

static int32_t vg_query(struct canopus_status_writer_v1 *writer)
{
    (void)writer;
    return 0;
}

static struct canopus_module_descriptor_v1 s_descriptor = {
    sizeof(struct canopus_module_descriptor_v1),
    CANOPUS_ABI_MAJOR,
    CANOPUS_ABI_MINOR,
    0u,
    VG_MODULE_ID,
    VG_MODULE_VERSION,
    "vglite-demo-o65m",
    "",
    vg_prepare,
    vg_activate,
    vg_deactivate,
    vg_stop,
    vg_query,
    0,
    0,
};

static int vg_register_self(const struct canopus_context_v1 *ctx)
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
    (void)vg_register_self(ctx);
}

#ifdef CANOPUS_SUP_ET_REL_ENTRY
int module_initialize(void *modinfo);
int __attribute__((used)) module_initialize(void *modinfo)
{
    (void)modinfo;
    return vg_register_self(0);
}
#endif
