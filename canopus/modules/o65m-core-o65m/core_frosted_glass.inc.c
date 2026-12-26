/*
 * core_frosted_glass.inc.c — Embedded Liquid Glass Q12 Subsystem for o65m_core
 * Source: frosted-glass-o65m v1.1.1 (unified into o65m_core v1.0.0)
 */
#define FG_MODULE_ID      "frosted_glass"
#define FG_MODULE_VERSION   "1.1.1"
#define FG_NO_SYS_HOOK_PATH "/data/no_frosted_sys"
#define FG_ENABLE_WIDGET_GLASS_PATH "/data/enable_widget_glass"
#define FG_NO_CC_BLUR_PATH          "/data/no_cc_blur"
#define FG_NO_CC_ANIM_PATH          "/data/no_cc_anim"
#define FG_WIDGET_CORNER_R  14u /* scaled ~40px OS4 radius on 112x128 canvas */

#ifndef CANOPUS_TARGET_ID
#define CANOPUS_TARGET_ID "redmi-watch-5-esim-3.110.078"
#endif

/* --------------------------------------------------------------------------
 * Verified o65m 3.110.078 Firmware Addresses (base 0x605C0000)
 * -------------------------------------------------------------------------- */
#ifndef FW_IMG_FS_DRV
#define FW_IMG_FS_DRV                  0x61ba5650u
#endif
#ifndef FW_LV_GLOBAL_PTR
#define FW_LV_GLOBAL_PTR               0x61b8d9b8u /* disp_default @ +0x14 (0x61b8d9cc) */
#endif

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
#ifndef FW_CC_CONT_PTR
#define FW_CC_CONT_PTR                 0x61b86544u /* static lv_obj_t *cc_cont */
#endif
#ifndef FW_CC_FUSION_CONT_PTR
#define FW_CC_FUSION_CONT_PTR          0x61b860c8u /* control_center_fusion.fusion_icon_cont (408x124) */
#endif
#ifndef FW_CC_FUSION_PARENT_PTR
#define FW_CC_FUSION_PARENT_PTR        0x61b8651cu /* cc_ui_struct+0x08 (fusion parent container) */
#endif
#ifndef FW_WF_ROOT_PTR
#define FW_WF_ROOT_PTR                 0x61b9d220u /* active watchface root */
#endif
#ifndef FW_WF_DESC_PTR
#define FW_WF_DESC_PTR                 0x61b9d224u /* active watchface descriptor/ID */
#endif
#ifndef FW_HOME_PAUSED_FLAG
#define FW_HOME_PAUSED_FLAG            0x61b896d0u /* uint8_t: 0=live watchface, 1=paused */
#endif
#ifndef FW_LV_OBJ_REMOVE_EVENT_CB
#define FW_LV_OBJ_REMOVE_EVENT_CB      0x609af3f5u /* lv_obj_remove_event_cb(obj, cb) */
#endif
#ifndef FW_LV_TIMER_CREATE
#define FW_LV_TIMER_CREATE             0x60a616f5u /* lv_timer_create */
#endif
#ifndef FW_LV_TIMER_DEL
#define FW_LV_TIMER_DEL                0x60a61769u /* lv_timer_del */
#endif
#ifndef FW_LV_SCREEN_ACTIVE
#define FW_LV_SCREEN_ACTIVE            0x609b9159u /* lv_display_get_screen_active */
#endif
#ifndef FW_LV_OBJ_GET_SCREEN
#define FW_LV_OBJ_GET_SCREEN           0x609b6955u /* lv_obj_get_screen */
#endif
#ifndef FW_LV_OBJ_GET_PARENT
#define FW_LV_OBJ_GET_PARENT           0x609b6f09u /* lv_obj_get_parent */
#endif
#ifndef FW_LV_OBJ_GET_CHILD_COUNT
#define FW_LV_OBJ_GET_CHILD_COUNT      0x609b6fadu /* lv_obj_get_child_count */
#endif
#ifndef FW_LV_OBJ_GET_CHILD
#define FW_LV_OBJ_GET_CHILD            0x609b6f19u /* lv_obj_get_child */
#endif
#ifndef FW_LV_OBJ_MOVE_TO_INDEX
#define FW_LV_OBJ_MOVE_TO_INDEX        0x609b66a5u /* lv_obj_move_to_index */
#endif
#ifndef FW_LV_IMAGE_SET_INNER_ALIGN
#define FW_LV_IMAGE_SET_INNER_ALIGN    0x60aa2fb9u /* lv_image_set_inner_align */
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
#ifndef FW_LVX_STYLE_APPLY
#define FW_LVX_STYLE_APPLY             0x60b4a5bdu
#endif
/* Do NOT reuse FW_STYLE_MISANS_MEDIUM_24 (canopus_target_config.h defines it as 0x61ba53ec MiSansF Latin-only) */
#define CORE_STYLE_CJK_24              0x61ba5290u /* MiSans-Demibold 24px full CJK (font_idx=0) */

#define FG_SCREEN_W                    432u
#define FG_SCREEN_H                    514u
#define FG_CANVAS_W                    112u /* 112*4 = 448 B (64-byte VG-Lite aligned) */
#define FG_CANVAS_H                    O65M_FG_DEFAULT_H /* 128 */
#define FG_CANVAS_PIXELS               (FG_CANVAS_W * FG_CANVAS_H)
#define FG_LVBIN_SIZE                  ((uint32_t)sizeof(o65m_fg_lv_bin_hdr_t) + FG_CANVAS_PIXELS * 4u)
#define FG_FRAME_CACHE_MS              150u
#define FG_IPC_POLL_MS                 500u
#define FG_CC_BG_W                     96u  /* 96*4 = 384 B (64B VG-Lite aligned) */
#define FG_CC_BG_H                     112u /* matches 432:514 screen aspect ratio */
#define FG_CC_BG_PIXELS                (FG_CC_BG_W * FG_CC_BG_H)
#define FG_CC_BG_BYTES                 (FG_CC_BG_PIXELS * 4u)
#define FG_CC_BG_BOOT_DELAY_MS         1000u
#define FG_CC_BG_REFRESH_MS            30000u
#define FG_EVENT_DELETE                0x23u
#define FG_IMAGE_ALIGN_STRETCH         11u

/* LVGL v9 constants */
#define LV_FS_RES_OK                   0u
#define LV_FS_RES_INV_PAR              11u
#define LV_FS_SEEK_SET                 0u
#define LV_FS_SEEK_CUR                 1u
#define LV_FS_SEEK_END                 2u

#define FG_ALIGN_CENTER                9u
#define FG_ALIGN_BOTTOM_MID            5u
#define FG_ALIGN_TOP_MID               2u
#define FG_FLAG_CLICKABLE              (1u << 1)
#define FG_FLAG_SCROLLABLE             (1u << 4)
#define FG_EVENT_ALL                   0u
#define FG_EVENT_CLICKED               7u
#define FG_EVENT_SCROLL_BEGIN          9u
#define FG_EVENT_SCROLL_END            11u
#define FG_EVENT_SCROLL                12u
#define FG_STYLE_RADIUS                12u
#define FG_STYLE_PAD_TOP               16u /* 0x10: stock cc_cont = 6 */
#define FG_STYLE_PAD_ROW               22u /* 0x16: stock cc_cont = 1 */
#define FG_STYLE_BG_COLOR              28u
#define FG_STYLE_BG_OPA                29u
#define FG_STYLE_BORDER_WIDTH          48u
#define FG_STYLE_BORDER_COLOR          49u
#define FG_STYLE_BORDER_OPA            50u
#define FG_STYLE_TEXT_COLOR            88u
#define FG_STYLE_IMAGE_OPA             89u /* 0x59: verified 0x609b630e */

/* Canopus Manager UI Event IDs */
#define EV_TOGGLE_SYS_HOOK             401u
#define EV_CYCLE_RADIUS                402u
#define EV_TOGGLE_RIM                  403u
#define EV_OPEN_PREVIEW                404u
#define EV_RUN_BENCHMARK               405u

#define CALL_FW(type, addr) ((type)(uintptr_t)(addr))

/* Verified o65m 3.110.078 lv_fs_drv_t layout */
typedef struct fg_lv_fs_drv fg_lv_fs_drv_t;
typedef uint8_t (*fn_lv_fs_ready_cb_t)(fg_lv_fs_drv_t *drv);
typedef void   *(*fn_lv_fs_open_cb_t)(fg_lv_fs_drv_t *drv, const char *path, uint32_t mode);
typedef uint8_t (*fn_lv_fs_close_cb_t)(fg_lv_fs_drv_t *drv, void *file_p);
typedef uint8_t (*fn_lv_fs_read_cb_t)(fg_lv_fs_drv_t *drv, void *file_p, void *buf, uint32_t btr, uint32_t *br);
typedef uint8_t (*fn_lv_fs_write_cb_t)(fg_lv_fs_drv_t *drv, void *file_p, const void *buf, uint32_t btw, uint32_t *bw);
typedef uint8_t (*fn_lv_fs_seek_cb_t)(fg_lv_fs_drv_t *drv, void *file_p, uint32_t pos, uint32_t whence);
typedef uint8_t (*fn_lv_fs_tell_cb_t)(fg_lv_fs_drv_t *drv, void *file_p, uint32_t *pos_p);

struct fg_lv_fs_drv {
    char                 letter;
    uint8_t              _pad_01[3];
    uint32_t             cache_size;
    fn_lv_fs_ready_cb_t  ready_cb;
    fn_lv_fs_open_cb_t   open_cb;
    fn_lv_fs_close_cb_t  close_cb;
    fn_lv_fs_read_cb_t   read_cb;
    fn_lv_fs_write_cb_t  write_cb;
    fn_lv_fs_seek_cb_t   seek_cb;
    fn_lv_fs_tell_cb_t   tell_cb;
    void                *dir_open_cb;
    void                *dir_read_cb;
    void                *dir_close_cb;
};

/* Verified o65m 3.110.078 lv_draw_buf_t layout (from lv_draw_buf_reshape/clear) */
typedef struct {
    o65m_fg_lv_bin_hdr_t header;       /* +0x00 (12 B) */
    uint32_t             data_size;    /* +0x0c (4 B) */
    uint8_t             *data;         /* +0x10 (4 B) */
    void                *unaligned;    /* +0x14 (4 B) */
    const void          *handlers;     /* +0x18 (4 B) */
} fg_lv_draw_buf_t;

/* Verified o65m 3.110.078 lv_display_t head layout (from 0x609b9146: buf_2 @ +0x20) */
typedef struct {
    int32_t           hor_res;          /* +0x00 */
    int32_t           ver_res;          /* +0x04 */
    int32_t           physical_hor_res; /* +0x08 */
    int32_t           physical_ver_res; /* +0x0c */
    int32_t           offset_x;         /* +0x10 */
    int32_t           offset_y;         /* +0x14 */
    uint32_t          dpi;              /* +0x18 */
    fg_lv_draw_buf_t *buf_1;            /* +0x1c */
    fg_lv_draw_buf_t *buf_2;            /* +0x20 */
    fg_lv_draw_buf_t *buf_act;          /* +0x24 */
} fg_lv_display_t;

/* LVGL v9 image descriptor (28 B) for live preview overlay */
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
} fg_lv_image_dsc_t;

typedef void *(*fn_lv_layer_top_t)(void *);
typedef void *(*fn_lv_obj_create_t)(void *, const void *);
typedef void  (*fn_lv_obj_delete_t)(void *);
typedef void  (*fn_lv_obj_set_size_t)(void *, int32_t, int32_t);
typedef void  (*fn_lv_obj_align_t)(void *, uint32_t, int32_t, int32_t);
typedef void  (*fn_lv_obj_flag_t)(void *, uint32_t);
typedef void *(*fn_lv_obj_add_event_cb_t)(void *, void *, uint32_t, void *);
typedef uint32_t (*fn_lv_obj_remove_event_cb_t)(void *, void *);
typedef void *(*fg_fn_lv_timer_create_t)(void (*)(void *), uint32_t, void *);
typedef void  (*fg_fn_lv_timer_del_t)(void *);
typedef void  (*fn_lv_obj_set_local_style_prop_t)(void *, uint32_t, uint32_t, uint32_t);
typedef void  (*fn_lv_obj_remove_style_all_t)(void *);
typedef void  (*fn_lv_obj_invalidate_t)(void *);
typedef void *(*fn_lv_image_create_t)(void *, const void *);
typedef void  (*fn_lv_image_set_src_t)(void *, const void *);
typedef void *(*fn_lv_screen_active_t)(void *);
typedef void *(*fn_lv_obj_get_screen_t)(const void *);
typedef void *(*fn_lv_obj_get_parent_t)(const void *);
typedef uint32_t (*fn_lv_obj_get_child_cnt_t)(const void *);
typedef void *(*fn_lv_obj_get_child_t)(const void *, int32_t);
typedef void  (*fn_lv_obj_move_to_index_t)(void *, int32_t);
typedef void  (*fn_lv_image_set_inner_align_t)(void *, uint32_t);
typedef void *(*fn_lv_label_create_t)(void *, const void *);
typedef void  (*fn_lv_label_set_text_t)(void *, const char *);
typedef uint32_t (*fn_lv_event_get_code_t)(void *);
typedef void  (*fn_lvx_style_apply_t)(void *, const void *, uint32_t, uint32_t);

#define FG_MAX_HANDLES 4u

typedef struct {
    uint32_t in_use;
    uint32_t pos;
    uint32_t size;
} fg_vfile_handle_t;

/* Scratch union: lin_b (82,944 B) is reused as PNG output buffer (max ~42 KB) after blur */
typedef union {
    uint16_t lin_b[FG_CANVAS_PIXELS * 3u];
    uint8_t  png_buf[FG_CANVAS_PIXELS * 3u * 2u];
} fg_scratch_b_u;

typedef struct {
    const struct canopus_context_v1 *ctx;
    struct canopus_ui_context_v1    *ui_ctx;
    uint32_t                         initialized;
    uint32_t                         ui_open;

    /* Engine settings */
    uint32_t                         sys_hook_enabled;
    uint32_t                         widget_glass_enabled;
    uint8_t                          radius;
    uint8_t                          rim_highlight;
    uint8_t                          dark_lift;
    uint8_t                          _pad0;

    /* Telemetry */
    uint32_t                         last_cost_ms;
    uint32_t                         capture_count;
    uint32_t                         sys_intercept_count;
    uint32_t                         widget_intercept_count;
    uint32_t                         ipc_count;
    uint32_t                         last_capture_ms;
    uint8_t                          last_variant;
    uint8_t                          in_capture;
    uint8_t                          fallback;
    uint8_t                          _pad1;

    /* S: drive hook state */
    uint32_t                         hook_installed;
    fn_lv_fs_open_cb_t               orig_open_cb;
    fn_lv_fs_close_cb_t              orig_close_cb;
    fn_lv_fs_read_cb_t               orig_read_cb;
    fn_lv_fs_seek_cb_t               orig_seek_cb;
    fn_lv_fs_tell_cb_t               orig_tell_cb;
    fg_vfile_handle_t                handles[FG_MAX_HANDLES];

    /* QuickApp IPC timer */
    int32_t                          ipc_timer_id;

    /* Live preview overlay */
    void                            *preview_root;
    fg_lv_image_dsc_t                preview_dsc;

    /* Control Center pre-rendered watchface blur backdrop (ping-pong, zero malloc) */
    uint32_t                         cc_blur_enabled;
    void                            *cc_bg_img;
    void                            *cc_bg_parent;
    void                            *cc_bg_cont;
    uint32_t                         cc_bg_styled_cnt;
    uint32_t                         cc_anim_enabled;
    uint8_t                          cc_scroll_hooked;
    uint8_t                          cc_anim_active;
    void                            *cc_last_wf_root;
    void                            *cc_last_wf_desc;
    void                            *cc_anim_timer;
    uint32_t                         cc_anim_start_ms;
    uint32_t                         cc_anim_last_ms;
    float                            cc_sp_pad_pos;
    float                            cc_sp_pad_vel;
    float                            cc_sp_opa_pos;
    float                            cc_sp_opa_vel;
    float                            cc_sp_opa_target;
    uint32_t                         cc_bg_attach_ms;
    uint32_t                         cc_bg_last_ms;
    uint32_t                         cc_bg_capture_count;
    uint8_t                          cc_bg_slot;
    uint8_t                          cc_bg_valid;
    uint8_t                          cc_bg_in_delete;
    uint8_t                          _pad_cc;
    fg_lv_image_dsc_t                cc_bg_dsc[2];
    uint8_t                          cc_bg_pixels[2][FG_CC_BG_BYTES] __attribute__((aligned(64)));

    /* Buffers (zero malloc, static BSS; 52B pad + 12B hdr = 64B aligned pixels) */
    struct {
        uint8_t pad[52];
        uint8_t buf[FG_LVBIN_SIZE];
    } __attribute__((aligned(64))) lvbin_aligned;
    uint16_t                         lin_a[FG_CANVAS_PIXELS * 3u];
    fg_scratch_b_u                   scratch_b;
} fg_state_t;

static fg_state_t g_fg;

/* --------------------------------------------------------------------------
 * Zero-libc helpers
 * -------------------------------------------------------------------------- */
static void fg_dcache_clean_invalidate(const void *addr, uint32_t len)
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

static void fg_zero(void *dst, uint32_t n)
{
    uint8_t *p = (uint8_t *)dst;
    uint32_t i;
    for (i = 0u; i < n; i++) p[i] = 0u;
}

static void fg_memcpy(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    uint32_t i;
    for (i = 0u; i < n; i++) d[i] = s[i];
}

static uint32_t fg_strlen(const char *s)
{
    uint32_t n = 0u;
    if (!s) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

static int fg_streq(const char *a, const char *b)
{
    uint32_t i = 0u;
    if (!a || !b) return 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return (a[i] == '\0' && b[i] == '\0');
}

static int fg_ends_with(const char *s, const char *suffix)
{
    uint32_t slen = fg_strlen(s);
    uint32_t suflen = fg_strlen(suffix);
    if (slen < suflen) return 0;
    return fg_streq(s + (slen - suflen), suffix);
}

static int fg_contains(const char *haystack, const char *needle)
{
    uint32_t i, j;
    if (!haystack || !needle) return 0;
    if (needle[0] == '\0') return 1;
    for (i = 0u; haystack[i] != '\0'; i++) {
        for (j = 0u; needle[j] != '\0' && haystack[i + j] == needle[j]; j++) {
        }
        if (needle[j] == '\0') return 1;
    }
    return 0;
}

static uint32_t fg_append_str(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (!dst || cap == 0u || !src) return pos;
    while (src[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = src[i++];
    }
    dst[pos] = '\0';
    return pos;
}

static uint32_t fg_append_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
{
    char tmp[16];
    uint32_t n = 0u;
    if (val == 0u) {
        tmp[n++] = '0';
    } else {
        while (val > 0u && n < sizeof(tmp)) {
            tmp[n++] = (char)('0' + (val % 10u));
            val /= 10u;
        }
    }
    while (n > 0u && pos + 1u < cap) {
        dst[pos++] = tmp[--n];
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static uint32_t fg_now_ms(void)
{
    if (g_fg.ctx && g_fg.ctx->time && g_fg.ctx->time->monotonic_ms) {
        return (uint32_t)g_fg.ctx->time->monotonic_ms(g_fg.ctx);
    }
    return 0u;
}

static int32_t fg_write_file_all(const char *path, const void *data, uint32_t len)
{
    int32_t fd;
    uint32_t off = 0u;
    const uint8_t *p = (const uint8_t *)data;

    if (!g_fg.ctx || !g_fg.ctx->fs || !path || !data) return -1;
    fd = g_fg.ctx->fs->open(
        g_fg.ctx, path,
        CANOPUS_FS_WRITE | CANOPUS_FS_CREATE | CANOPUS_FS_TRUNC);
    if (fd < 0) return -2;
    while (off < len) {
        uint32_t chunk = len - off;
        int32_t w;
        if (chunk > 4096u) chunk = 4096u;
        w = g_fg.ctx->fs->write(g_fg.ctx, fd, p + off, chunk);
        if (w <= 0) {
            (void)g_fg.ctx->fs->close(g_fg.ctx, fd);
            return -3;
        }
        off += (uint32_t)w;
    }
    (void)g_fg.ctx->fs->close(g_fg.ctx, fd);
    return 0;
}

/* --------------------------------------------------------------------------
 * Zero-Copy Live Framebuffer Acquisition (LVGL 9.1 disp->buf_act / buf_1)
 * -------------------------------------------------------------------------- */
static const fg_lv_draw_buf_t *fg_get_active_fb(void)
{
    const uint32_t *lv_global = (const uint32_t *)(uintptr_t)FW_LV_GLOBAL_PTR;
    const fg_lv_display_t *disp;
    const fg_lv_draw_buf_t *cand[3];
    uint32_t i;

    if (!lv_global) return (const fg_lv_draw_buf_t *)0;
    /* _lv_global->disp_default is at +0x14 (0x61b8d9cc) */
    disp = (const fg_lv_display_t *)(uintptr_t)(lv_global[5]);
    if (!disp) return (const fg_lv_draw_buf_t *)0;

    cand[0] = disp->buf_act;
    cand[1] = disp->buf_1;
    cand[2] = disp->buf_2;
    for (i = 0u; i < 3u; i++) {
        const fg_lv_draw_buf_t *b = cand[i];
        if (!b || !b->data) continue;
        if (b->header.w == FG_SCREEN_W && b->header.h == FG_SCREEN_H &&
            o65m_fg_frame_fits(b->header.w, b->header.h, b->header.stride,
                               b->header.cf, b->data_size)) {
            return b;
        }
    }
    return (const fg_lv_draw_buf_t *)0;
}

/* Fallback subtle dark-blue gradient if framebuffer is momentarily unavailable during boot */
static void fg_fill_fallback_bgra(uint8_t *dst, uint16_t w, uint16_t h)
{
    uint32_t y, x;
    for (y = 0u; y < h; y++) {
        uint8_t b = (uint8_t)(28u + (y * 36u) / h);
        uint8_t g = (uint8_t)(18u + (y * 20u) / h);
        uint8_t r = (uint8_t)(16u + (y * 16u) / h);
        for (x = 0u; x < w; x++) {
            uint8_t *p = dst + (y * (uint32_t)w + x) * 4u;
            p[0] = b; p[1] = g; p[2] = r; p[3] = 0xFFu;
        }
    }
}

/* --------------------------------------------------------------------------
 * Core Shared ABI v1 Implementations
 * -------------------------------------------------------------------------- */
static int32_t fg_api_blur_buffer(const uint8_t *src, uint16_t src_w, uint16_t src_h,
                                  uint16_t src_stride, uint8_t src_cf,
                                  uint8_t *dst_bgra, uint16_t dst_w, uint16_t dst_h,
                                  const o65m_fg_params_t *params)
{
    uint32_t t0, t1;
    int32_t rc;

    if (!src || !dst_bgra || dst_w == 0u || dst_h == 0u) return -1;
    if ((uint32_t)dst_w * (uint32_t)dst_h > FG_CANVAS_PIXELS) return -2;

    t0 = fg_now_ms();
    rc = o65m_fg_downsample_to_bgra(src, src_w, src_h, src_stride, src_cf,
                                    dst_bgra, dst_w, dst_h);
    if (rc != 0) return rc;

    rc = o65m_fg_blur_q12_inplace(dst_bgra, dst_w, dst_h,
                                  g_fg.lin_a, g_fg.scratch_b.lin_b, params);
    t1 = fg_now_ms();
    if (t1 >= t0) g_fg.last_cost_ms = t1 - t0;
    g_fg.capture_count++;
    return rc;
}

static int32_t fg_api_capture_and_blur(uint8_t *dst_bgra, uint16_t dst_w, uint16_t dst_h,
                                       const o65m_fg_params_t *params)
{
    const fg_lv_draw_buf_t *fb;
    uint32_t t0, t1;
    int32_t rc;

    if (!dst_bgra || dst_w == 0u || dst_h == 0u) return -1;
    if ((uint32_t)dst_w * (uint32_t)dst_h > FG_CANVAS_PIXELS) return -2;
    if (g_fg.in_capture) return -3;

    g_fg.in_capture = 1u;
    t0 = fg_now_ms();
    fb = fg_get_active_fb();
    g_fg.fallback = !fb;
    if (fb) {
        fg_dcache_clean_invalidate(fb->data, fb->data_size);
        rc = o65m_fg_downsample_to_bgra(fb->data, fb->header.w, fb->header.h,
                                        fb->header.stride, fb->header.cf,
                                        dst_bgra, dst_w, dst_h);
    } else {
        fg_fill_fallback_bgra(dst_bgra, dst_w, dst_h);
        rc = 0;
    }

    if (rc == 0) {
        rc = o65m_fg_blur_q12_inplace(dst_bgra, dst_w, dst_h,
                                      g_fg.lin_a, g_fg.scratch_b.lin_b, params);
    }
    t1 = fg_now_ms();
    if (t1 >= t0) g_fg.last_cost_ms = t1 - t0;
    g_fg.capture_count++;
    g_fg.in_capture = 0u;
    return rc;
}

static void fg_fill_lvbin_header(o65m_fg_lv_bin_hdr_t *hdr, uint16_t w, uint16_t h)
{
    hdr->magic      = O65M_FG_LV_MAGIC;
    hdr->cf         = O65M_FG_LV_CF_ARGB8888;
    hdr->flags      = 0u;
    hdr->w          = w;
    hdr->h          = h;
    hdr->stride     = (uint16_t)(w * 4u);
    hdr->reserved_2 = 0u;
}

/* Virtual files and the preview borrow lvbin_buf until close. Do not change
 * its contents underneath a reader or cache a small export as a full frame. */
static int fg_frame_borrowed(void)
{
    if (g_fg.preview_root) return 1;
    for (uint32_t i = 0; i < FG_MAX_HANDLES; ++i) {
        if (g_fg.handles[i].in_use) return 1;
    }
    return 0;
}

static int32_t fg_api_capture_to_png(const char *out_path, uint16_t dst_w, uint16_t dst_h,
                                     const o65m_fg_params_t *params)
{
    uint8_t *bgra = g_fg.lvbin_aligned.buf + sizeof(o65m_fg_lv_bin_hdr_t);
    uint32_t png_len;
    int32_t rc;

    if (!out_path) out_path = O65M_FG_DEFAULT_PNG_PATH;
    if (dst_w == 0u || dst_w > FG_CANVAS_W) dst_w = FG_CANVAS_W;
    if (dst_h == 0u || dst_h > FG_CANVAS_H) dst_h = FG_CANVAS_H;

    if (fg_frame_borrowed()) return -3;
    g_fg.last_capture_ms = 0u;
    rc = fg_api_capture_and_blur(bgra, dst_w, dst_h, params);
    if (rc != 0) return rc;

    fg_fill_lvbin_header((o65m_fg_lv_bin_hdr_t *)g_fg.lvbin_aligned.buf, dst_w, dst_h);
    png_len = o65m_fg_encode_rgb_png(bgra, dst_w, dst_h,
                                     g_fg.scratch_b.png_buf,
                                     (uint32_t)sizeof(g_fg.scratch_b.png_buf));
    if (png_len == 0u) return -4;
    return fg_write_file_all(out_path, g_fg.scratch_b.png_buf, png_len);
}

static int32_t fg_api_capture_to_lvbin(const char *out_path, uint16_t dst_w, uint16_t dst_h,
                                       const o65m_fg_params_t *params)
{
    uint8_t *bgra = g_fg.lvbin_aligned.buf + sizeof(o65m_fg_lv_bin_hdr_t);
    uint32_t total_len;
    int32_t rc;

    if (!out_path) out_path = O65M_FG_DEFAULT_BIN_PATH;
    if (dst_w == 0u || dst_w > FG_CANVAS_W) dst_w = FG_CANVAS_W;
    if (dst_h == 0u || dst_h > FG_CANVAS_H) dst_h = FG_CANVAS_H;

    if (fg_frame_borrowed()) return -3;
    g_fg.last_capture_ms = 0u;
    rc = fg_api_capture_and_blur(bgra, dst_w, dst_h, params);
    if (rc != 0) return rc;

    fg_fill_lvbin_header((o65m_fg_lv_bin_hdr_t *)g_fg.lvbin_aligned.buf, dst_w, dst_h);
    total_len = (uint32_t)sizeof(o65m_fg_lv_bin_hdr_t) + (uint32_t)dst_w * (uint32_t)dst_h * 4u;
    return fg_write_file_all(out_path, g_fg.lvbin_aligned.buf, total_len);
}

static uint32_t fg_api_get_last_cost_ms(void) { return g_fg.last_cost_ms; }
static uint32_t fg_api_get_capture_count(void) { return g_fg.capture_count; }
static int32_t  fg_api_set_system_hook(uint32_t en) { g_fg.sys_hook_enabled = en ? 1u : 0u; return 0; }
static uint32_t fg_api_get_system_hook(void) { return g_fg.sys_hook_enabled; }

static const o65m_fg_api_v1_t s_fg_api_v1 = {
    O65M_FG_ABI_MAGIC,
    O65M_FG_ABI_VERSION,
    (uint32_t)sizeof(o65m_fg_api_v1_t),
    fg_api_capture_and_blur,
    fg_api_blur_buffer,
    fg_api_capture_to_png,
    fg_api_capture_to_lvbin,
    fg_api_get_last_cost_ms,
    fg_api_get_capture_count,
    fg_api_set_system_hook,
    fg_api_get_system_hook,
};

static void fg_publish_abi(void)
{
    o65m_fg_abi_desc_t desc;
    desc.magic    = O65M_FG_ABI_MAGIC;
    desc.version  = O65M_FG_ABI_VERSION;
    desc.api_ptr  = (uint32_t)(uintptr_t)&s_fg_api_v1;
    desc.checksum = desc.magic ^ desc.version ^ desc.api_ptr;
    (void)fg_write_file_all(O65M_FG_ABI_PATH, &desc, (uint32_t)sizeof(desc));
}

static void fg_unpublish_abi(void)
{
    if (g_fg.ctx && g_fg.ctx->fs && g_fg.ctx->fs->remove) {
        (void)g_fg.ctx->fs->remove(g_fg.ctx, O65M_FG_ABI_PATH);
    }
}

/* --------------------------------------------------------------------------
 * LVGL S: Drive Virtual Filesystem Hook (System UI & Native Apps)
 * -------------------------------------------------------------------------- */
#define FG_VAR_NONE   0u
#define FG_VAR_SYS    1u
#define FG_VAR_SCREEN 2u
#define FG_VAR_CARD   3u
#define FG_VAR_LIGHT  4u
#define FG_VAR_HEAVY  5u
#define FG_VAR_WIDGET 6u

/* Zero-heap freestanding matcher for 416x200 HyperOS 4 widget card backgrounds.
 * Returns 1 when widget_glass is enabled and path belongs to a supported widget family. */
static int core_fg_is_widget_card_path(const char *path)
{
    if (!g_fg.widget_glass_enabled || !path || path[0] == '\0') {
        return 0;
    }

    /* 1. Activities widget (ui20 / 12.bin cards) */
    if (fg_contains(path, "activities/widget/") &&
        (fg_contains(path, "ui20") || fg_contains(path, "12.bin"))) {
        return 1;
    }
    /* 2. Heartrate */
    if (fg_contains(path, "heartrate/heartrate_widget")) return 1;
    /* 3. Sleep */
    if (fg_contains(path, "sleep/widget12_bg")) return 1;
    /* 4. Oxygen */
    if (fg_contains(path, "oxygen/oxygen_widget")) return 1;
    /* 5. Pressure */
    if (fg_contains(path, "pressure/pressure_widget_chartbg") ||
        fg_contains(path, "pressure/pressure_widget_emojibg")) {
        return 1;
    }
    /* 6. Breath */
    if (fg_contains(path, "breath/abdominal_widgetbg") ||
        fg_contains(path, "breath/box_widgetbg") ||
        fg_contains(path, "breath/buzz_widgetbg") ||
        fg_contains(path, "breath/yogo_widgetbg")) {
        return 1;
    }
    /* 7. Media */
    if (fg_contains(path, "media/widget12_light_bg_")) return 1;
    /* 8. Sport Record */
    if (fg_contains(path, "sport_record/widgets/sprd_widget_bg") ||
        fg_contains(path, "sport_record/widgets/sprd_record_bg")) {
        return 1;
    }
    /* 9. Calendar */
    if (fg_contains(path, "calendar/cal_widget_bg") ||
        fg_contains(path, "calendar/no_cal_widget_bg")) {
        return 1;
    }
    /* 10. Timer */
    if (fg_contains(path, "timer/widget_bg")) return 1;
    /* 11. Payments & Phone */
    if (fg_contains(path, "alipay/widget_") ||
        fg_contains(path, "wxpay/widget_") ||
        fg_contains(path, "phone/icon/widget_bg")) {
        return 1;
    }

    return 0;
}

/* Apply OS4 rounded-corner alpha mask and subtle 1px translucent rim highlight in-place (BGRA8888). */
static void fg_apply_rounded_corner_mask(uint8_t *bgra, uint16_t w, uint16_t h, uint16_t cr)
{
    uint32_t y, x;
    uint32_t r2, r_outer2, r_inner2;

    if (!bgra || w < 8u || h < 8u || cr == 0u) return;
    if ((uint32_t)cr * 2u > w) cr = (uint16_t)(w / 2u);
    if ((uint32_t)cr * 2u > h) cr = (uint16_t)(h / 2u);

    r2       = (uint32_t)cr * (uint32_t)cr;
    r_outer2 = (uint32_t)(cr + 1u) * (uint32_t)(cr + 1u);
    r_inner2 = (cr > 1u) ? ((uint32_t)(cr - 1u) * (uint32_t)(cr - 1u)) : 0u;

    for (y = 0u; y < h; y++) {
        uint32_t in_top = (y < cr);
        uint32_t in_bot = (y >= (uint32_t)(h - cr));
        for (x = 0u; x < w; x++) {
            uint8_t *px = bgra + (y * (uint32_t)w + x) * 4u;
            uint32_t in_left  = (x < cr);
            uint32_t in_right = (x >= (uint32_t)(w - cr));
            uint32_t boost = 0u;

            if ((in_top || in_bot) && (in_left || in_right)) {
                uint32_t cx = in_left ? (uint32_t)(cr - 1u) : (uint32_t)(w - cr);
                uint32_t cy = in_top  ? (uint32_t)(cr - 1u) : (uint32_t)(h - cr);
                uint32_t dx = (x > cx) ? (x - cx) : (cx - x);
                uint32_t dy = (y > cy) ? (y - cy) : (cy - y);
                uint32_t d2 = dx * dx + dy * dy;

                if (d2 > r_outer2) {
                    px[0] = 0u;
                    px[1] = 0u;
                    px[2] = 0u;
                    px[3] = 0u;
                    continue;
                }
                if (d2 > r2) {
                    px[3] = 128u;
                    boost = 36u;
                } else if (d2 >= r_inner2) {
                    boost = in_top ? 48u : 30u;
                }
            } else if (y == 0u || x == 0u) {
                boost = 48u;
            } else if (y + 1u == h || x + 1u == w) {
                boost = 28u;
            }

            if (boost > 0u) {
                uint32_t b = (uint32_t)px[0] + boost;
                uint32_t g = (uint32_t)px[1] + boost;
                uint32_t r = (uint32_t)px[2] + boost;
                px[0] = (uint8_t)(b > 255u ? 255u : b);
                px[1] = (uint8_t)(g > 255u ? 255u : g);
                px[2] = (uint8_t)(r > 255u ? 255u : r);
            }
        }
    }
}

static uint8_t fg_match_virtual_path(const char *path)
{
    if (!path) return FG_VAR_NONE;
    if (fg_ends_with(path, "/frosted/screen.bin")) return FG_VAR_SCREEN;
    if (fg_ends_with(path, "/frosted/card.bin"))   return FG_VAR_CARD;
    if (fg_ends_with(path, "/frosted/light.bin"))  return FG_VAR_LIGHT;
    if (fg_ends_with(path, "/frosted/heavy.bin"))  return FG_VAR_HEAVY;
    if (core_fg_is_widget_card_path(path)) {
        return FG_VAR_WIDGET;
    }
    if (g_fg.sys_hook_enabled) {
        /* Only hook full-screen blur backdrops; list_bg.bin is rendered 1:1 centered
         * inside native list/toggle rows (e.g. Sleep auto-detect settings), where a
         * 112x128 blurred framebuffer appears as a vertical smudge in the middle of the row. */
        if (fg_ends_with(path, "/common/bg/gaussian_blur_1.bin") ||
            fg_ends_with(path, "/common/bg/gaussian_blur_2.bin")) {
            return FG_VAR_SYS;
        }
    }
    return FG_VAR_NONE;
}

static int fg_is_our_handle(void *file_p)
{
    uintptr_t p = (uintptr_t)file_p;
    uintptr_t lo = (uintptr_t)&g_fg.handles[0];
    uintptr_t hi = (uintptr_t)&g_fg.handles[FG_MAX_HANDLES];
    return (p >= lo && p < hi);
}

static int fg_refresh_vfile_buf(uint8_t variant)
{
    uint32_t now = fg_now_ms();
    o65m_fg_params_t params;
    uint8_t *bgra = g_fg.lvbin_aligned.buf + sizeof(o65m_fg_lv_bin_hdr_t);

    if (g_fg.preview_root || g_fg.in_capture) return 0;
    if (fg_frame_borrowed()) return g_fg.last_variant == variant;

    /* Serve cached frame within 150ms if same variant (LVGL probes header then reopens to decode) */
    if (g_fg.last_capture_ms != 0u &&
        g_fg.last_variant == variant &&
        (now - g_fg.last_capture_ms) < FG_FRAME_CACHE_MS) {
        return 1;
    }

    /* Widget card glass falls back cleanly to stock/ported .res when FB capture is unavailable */
    if (variant == FG_VAR_WIDGET && !fg_get_active_fb()) {
        return 0;
    }

    o65m_fg_params_default(&params);
    params.radius        = g_fg.radius;
    params.dark_lift     = g_fg.dark_lift;
    params.rim_highlight = g_fg.rim_highlight;

    if (variant == FG_VAR_LIGHT) {
        params.radius = 3u;
        params.rim_highlight = 0u;
    } else if (variant == FG_VAR_HEAVY) {
        params.radius = 10u;
        params.rim_highlight = 0u;
    } else if (variant == FG_VAR_CARD) {
        params.rim_highlight = 1u;
    } else if (variant == FG_VAR_WIDGET) {
        params.rim_highlight = 0u; /* Rounded OS4 corner rim applied after blur */
        g_fg.widget_intercept_count++;
    } else if (variant == FG_VAR_SYS) {
        g_fg.sys_intercept_count++;
    }

    if (fg_api_capture_and_blur(bgra, FG_CANVAS_W, FG_CANVAS_H, &params) == 0) {
        if (variant == FG_VAR_WIDGET) {
            fg_apply_rounded_corner_mask(bgra, FG_CANVAS_W, FG_CANVAS_H, FG_WIDGET_CORNER_R);
        }
        fg_fill_lvbin_header((o65m_fg_lv_bin_hdr_t *)g_fg.lvbin_aligned.buf, FG_CANVAS_W, FG_CANVAS_H);
        g_fg.last_capture_ms = now;
        g_fg.last_variant = variant;
        return 1;
    }
    return 0;
}

static void *fg_fs_open_cb(fg_lv_fs_drv_t *drv, const char *path, uint32_t mode)
{
    uint8_t variant = fg_match_virtual_path(path);
    uint32_t i;

    if (variant == FG_VAR_NONE) {
        return g_fg.orig_open_cb ? g_fg.orig_open_cb(drv, path, mode) : (void *)0;
    }

    for (i = 0u; i < FG_MAX_HANDLES; i++) {
        if (!g_fg.handles[i].in_use) {
            if (!fg_refresh_vfile_buf(variant)) break;
            g_fg.handles[i].in_use = 1u;
            g_fg.handles[i].pos    = 0u;
            g_fg.handles[i].size   = FG_LVBIN_SIZE;
            return &g_fg.handles[i];
        }
    }
    return g_fg.orig_open_cb ? g_fg.orig_open_cb(drv, path, mode) : (void *)0;
}

static uint8_t fg_fs_close_cb(fg_lv_fs_drv_t *drv, void *file_p)
{
    if (!fg_is_our_handle(file_p)) {
        return g_fg.orig_close_cb ? g_fg.orig_close_cb(drv, file_p) : LV_FS_RES_INV_PAR;
    }
    ((fg_vfile_handle_t *)file_p)->in_use = 0u;
    return LV_FS_RES_OK;
}

static uint8_t fg_fs_read_cb(fg_lv_fs_drv_t *drv, void *file_p, void *buf, uint32_t btr, uint32_t *br)
{
    fg_vfile_handle_t *h;
    uint32_t rem, n;

    if (!fg_is_our_handle(file_p)) {
        return g_fg.orig_read_cb ? g_fg.orig_read_cb(drv, file_p, buf, btr, br) : LV_FS_RES_INV_PAR;
    }
    h = (fg_vfile_handle_t *)file_p;
    if (!buf || h->pos >= h->size) {
        if (br) *br = 0u;
        return LV_FS_RES_OK;
    }
    rem = h->size - h->pos;
    n = (btr < rem) ? btr : rem;
    fg_memcpy(buf, g_fg.lvbin_aligned.buf + h->pos, n);
    h->pos += n;
    if (br) *br = n;
    return LV_FS_RES_OK;
}

static uint8_t fg_fs_seek_cb(fg_lv_fs_drv_t *drv, void *file_p, uint32_t pos, uint32_t whence)
{
    fg_vfile_handle_t *h;
    uint32_t target = 0u;

    if (!fg_is_our_handle(file_p)) {
        return g_fg.orig_seek_cb ? g_fg.orig_seek_cb(drv, file_p, pos, whence) : LV_FS_RES_INV_PAR;
    }
    h = (fg_vfile_handle_t *)file_p;
    if (whence == LV_FS_SEEK_SET) target = pos;
    else if (whence == LV_FS_SEEK_CUR) target = h->pos + pos;
    else if (whence == LV_FS_SEEK_END) target = (pos <= h->size) ? (h->size - pos) : 0u;
    else return LV_FS_RES_INV_PAR;

    if (target > h->size) target = h->size;
    h->pos = target;
    return LV_FS_RES_OK;
}

static uint8_t fg_fs_tell_cb(fg_lv_fs_drv_t *drv, void *file_p, uint32_t *pos_p)
{
    if (!fg_is_our_handle(file_p)) {
        return g_fg.orig_tell_cb ? g_fg.orig_tell_cb(drv, file_p, pos_p) : LV_FS_RES_INV_PAR;
    }
    if (pos_p) *pos_p = ((fg_vfile_handle_t *)file_p)->pos;
    return LV_FS_RES_OK;
}

static void fg_install_fs_hook(void)
{
    fg_lv_fs_drv_t *drv = (fg_lv_fs_drv_t *)(uintptr_t)FW_IMG_FS_DRV;
    if (g_fg.hook_installed || !drv || drv->letter != 'S') return;

    g_fg.orig_open_cb  = drv->open_cb;
    g_fg.orig_close_cb = drv->close_cb;
    g_fg.orig_read_cb  = drv->read_cb;
    g_fg.orig_seek_cb  = drv->seek_cb;
    g_fg.orig_tell_cb  = drv->tell_cb;

    drv->open_cb  = fg_fs_open_cb;
    drv->close_cb = fg_fs_close_cb;
    drv->read_cb  = fg_fs_read_cb;
    drv->seek_cb  = fg_fs_seek_cb;
    drv->tell_cb  = fg_fs_tell_cb;
    g_fg.hook_installed = 1u;
}

static void fg_uninstall_fs_hook(void)
{
    fg_lv_fs_drv_t *drv = (fg_lv_fs_drv_t *)(uintptr_t)FW_IMG_FS_DRV;
    if (!g_fg.hook_installed || !drv) return;

    /* Only restore if we are still the top of the callback chain */
    if (drv->open_cb  == fg_fs_open_cb)  drv->open_cb  = g_fg.orig_open_cb;
    if (drv->close_cb == fg_fs_close_cb) drv->close_cb = g_fg.orig_close_cb;
    if (drv->read_cb  == fg_fs_read_cb)  drv->read_cb  = g_fg.orig_read_cb;
    if (drv->seek_cb  == fg_fs_seek_cb)  drv->seek_cb  = g_fg.orig_seek_cb;
    if (drv->tell_cb  == fg_fs_tell_cb)  drv->tell_cb  = g_fg.orig_tell_cb;
    g_fg.hook_installed = 0u;
}

/* --------------------------------------------------------------------------
 * QuickApp File-Based IPC Bridge (/tmp/frosted_req.txt -> /tmp/frosted_status.json)
 * Request syntax (whitespace-separated key=value):
 *   seq=1 fmt=png out=/tmp/frosted_out.png w=108 h=128 r=6 rim=1 tint=18FFFFFF
 * -------------------------------------------------------------------------- */
static uint32_t fg_parse_u32(const char *s)
{
    uint32_t v = 0u;
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (uint32_t)(*s - '0');
        s++;
    }
    return v;
}

static uint32_t fg_parse_hex32(const char *s)
{
    uint32_t v = 0u;
    while (*s) {
        uint32_t d;
        if (*s >= '0' && *s <= '9') d = (uint32_t)(*s - '0');
        else if (*s >= 'a' && *s <= 'f') d = (uint32_t)(*s - 'a' + 10);
        else if (*s >= 'A' && *s <= 'F') d = (uint32_t)(*s - 'A' + 10);
        else break;
        v = (v << 4) | d;
        s++;
    }
    return v;
}

static void fg_poll_quickapp_ipc(const struct canopus_context_v1 *ctx, int32_t timer_id, void *user_data)
{
    (void)ctx;
    (void)timer_id;
    int32_t fd;
    /* The UI timer pump serializes requests. Reuse the input after parsing. */
    static char req[256];
    int32_t n;
    uint32_t seq = 0u;
    uint16_t w = FG_CANVAS_W, h = FG_CANVAS_H;
    int is_bin = 0;
    char out_path[128];
    o65m_fg_params_t params;
    char *p;
    int32_t rc;
    char *status_json = req;
    uint32_t spos = 0u;

    (void)user_data;
    if (!g_fg.ctx || !g_fg.ctx->fs) return;

    fd = g_fg.ctx->fs->open(g_fg.ctx, O65M_FG_REQ_PATH, CANOPUS_FS_READ);
    if (fd < 0) return; /* Fast-path: no QuickApp request pending */

    n = g_fg.ctx->fs->read(g_fg.ctx, fd, req, (uint32_t)(sizeof(req) - 1u));
    (void)g_fg.ctx->fs->close(g_fg.ctx, fd);
    (void)g_fg.ctx->fs->remove(g_fg.ctx, O65M_FG_REQ_PATH);
    if (n <= 0) return;
    req[n] = '\0';

    o65m_fg_params_default(&params);
    params.radius        = g_fg.radius;
    params.rim_highlight = g_fg.rim_highlight;
    params.dark_lift     = g_fg.dark_lift;
    out_path[0] = '\0';

    p = req;
    while (*p) {
        char *key, *val;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (!*p) break;
        key = p;
        while (*p && *p != '=' && *p != ' ' && *p != '\n' && *p != '\r') p++;
        if (*p != '=') {
            while (*p && *p != ' ' && *p != '\n' && *p != '\r') p++;
            continue;
        }
        *p++ = '\0';
        val = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') p++;
        if (*p) *p++ = '\0';

        if (fg_streq(key, "seq")) seq = fg_parse_u32(val);
        else if (fg_streq(key, "w")) w = (uint16_t)fg_parse_u32(val);
        else if (fg_streq(key, "h")) h = (uint16_t)fg_parse_u32(val);
        else if (fg_streq(key, "r")) params.radius = (uint8_t)fg_parse_u32(val);
        else if (fg_streq(key, "rim")) params.rim_highlight = (uint8_t)(fg_parse_u32(val) ? 1u : 0u);
        else if (fg_streq(key, "lift")) params.dark_lift = (uint8_t)(fg_parse_u32(val) ? 1u : 0u);
        else if (fg_streq(key, "fmt")) is_bin = fg_streq(val, "bin");
        else if (fg_streq(key, "tint")) {
            uint32_t argb = fg_parse_hex32(val);
            params.tint_argb  = argb;
            params.tint_alpha = (uint8_t)((argb >> 24) & 0xFFu);
        } else if (fg_streq(key, "out")) {
            (void)fg_append_str(out_path, 0u, (uint32_t)sizeof(out_path), val);
        }
    }

    if (w == 0u || w > FG_CANVAS_W) w = FG_CANVAS_W;
    if (h == 0u || h > FG_CANVAS_H) h = FG_CANVAS_H;
    if (out_path[0] == '\0') {
        (void)fg_append_str(out_path, 0u, (uint32_t)sizeof(out_path),
                            is_bin ? O65M_FG_DEFAULT_BIN_PATH : O65M_FG_DEFAULT_PNG_PATH);
    }

    rc = is_bin ? fg_api_capture_to_lvbin(out_path, w, h, &params)
                : fg_api_capture_to_png(out_path, w, h, &params);
    if (rc == 0) g_fg.ipc_count++;

    spos = fg_append_str(status_json, 0u, sizeof(req), "{\"ok\":");
    spos = fg_append_u32(status_json, spos, sizeof(req), (rc == 0) ? 1u : 0u);
    spos = fg_append_str(status_json, spos, sizeof(req), ",\"seq\":");
    spos = fg_append_u32(status_json, spos, sizeof(req), seq);
    spos = fg_append_str(status_json, spos, sizeof(req), ",\"w\":");
    spos = fg_append_u32(status_json, spos, sizeof(req), w);
    spos = fg_append_str(status_json, spos, sizeof(req), ",\"h\":");
    spos = fg_append_u32(status_json, spos, sizeof(req), h);
    spos = fg_append_str(status_json, spos, sizeof(req), ",\"cost_ms\":");
    spos = fg_append_u32(status_json, spos, sizeof(req), g_fg.last_cost_ms);
    spos = fg_append_str(status_json, spos, sizeof(req), ",\"fallback\":");
    spos = fg_append_u32(status_json, spos, sizeof(req), g_fg.fallback);
    spos = fg_append_str(status_json, spos, sizeof(req), ",\"out\":\"");
    spos = fg_append_str(status_json, spos, sizeof(req), out_path);
    spos = fg_append_str(status_json, spos, sizeof(req), "\"}");
    (void)fg_write_file_all(O65M_FG_STATUS_PATH, status_json, spos);
}

/* --------------------------------------------------------------------------
 * Live Liquid-Glass Card Preview Overlay (lv_layer_top)
 * -------------------------------------------------------------------------- */
static void fg_close_preview(void)
{
    if (g_fg.preview_root) {
        CALL_FW(fn_lv_obj_delete_t, FW_LV_OBJ_DELETE)(g_fg.preview_root);
        g_fg.preview_root = (void *)0;
    }
}

static void fg_on_preview_click(void *event)
{
    if (CALL_FW(fn_lv_event_get_code_t, FW_LV_EVENT_GET_CODE)(event) == FG_EVENT_CLICKED) {
        fg_close_preview();
    }
}

static void fg_open_preview(void)
{
    void *top;
    void *root;
    void *card;
    void *img;
    void *lbl;
    o65m_fg_params_t params;
    uint8_t *bgra = g_fg.lvbin_aligned.buf + sizeof(o65m_fg_lv_bin_hdr_t);
    static char info[96];
    uint32_t pos = 0u;

    fg_close_preview();
    if (fg_frame_borrowed()) return;
    g_fg.last_capture_ms = 0u;

    o65m_fg_params_default(&params);
    params.radius        = g_fg.radius;
    params.dark_lift     = g_fg.dark_lift;
    params.rim_highlight = 1u;
    if (fg_api_capture_and_blur(bgra, FG_CANVAS_W, FG_CANVAS_H, &params) != 0) return;
    fg_dcache_clean_invalidate(bgra, FG_CANVAS_PIXELS * 4u);

    fg_zero(&g_fg.preview_dsc, (uint32_t)sizeof(g_fg.preview_dsc));
    g_fg.preview_dsc.magic     = O65M_FG_LV_MAGIC;
    g_fg.preview_dsc.cf        = O65M_FG_LV_CF_ARGB8888;
    g_fg.preview_dsc.flags     = 0x0001u | 0x0002u; /* PREMULTIPLIED | MODIFIABLE */
    g_fg.preview_dsc.w         = FG_CANVAS_W;
    g_fg.preview_dsc.h         = FG_CANVAS_H;
    g_fg.preview_dsc.stride    = FG_CANVAS_W * 4u;
    g_fg.preview_dsc.data_size = FG_CANVAS_PIXELS * 4u;
    g_fg.preview_dsc.data      = bgra;

    top = CALL_FW(fn_lv_layer_top_t, FW_LV_LAYER_TOP)((void *)0);
    if (!top) return;

    root = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(top, (const void *)0);
    if (!root) return;
    g_fg.preview_root = root;

    CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(root);
    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(root, (int32_t)FG_SCREEN_W, (int32_t)FG_SCREEN_H);
    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(root, FG_ALIGN_CENTER, 0, 0);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(root, FG_STYLE_BG_COLOR, 0x000000u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(root, FG_STYLE_BG_OPA, 120u, 0u);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(root, FG_FLAG_CLICKABLE);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(root, FG_FLAG_SCROLLABLE);
    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
        root, (void *)fg_on_preview_click, FG_EVENT_CLICKED, (void *)0);

    /* Rounded liquid-glass card container */
    card = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(root, (const void *)0);
    if (card) {
        CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(card);
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(card, 324, 384);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(card, FG_ALIGN_CENTER, 0, 0);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(card, FG_STYLE_RADIUS, 28u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(card, FG_STYLE_BG_COLOR, 0x1E293Bu, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(card, FG_STYLE_BG_OPA, 220u, 0u);
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(card, FG_FLAG_CLICKABLE);
        CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            card, (void *)fg_on_preview_click, FG_EVENT_CLICKED, (void *)0);

        img = CALL_FW(fn_lv_image_create_t, FW_LV_IMAGE_CREATE)(card, (const void *)0);
        if (img) {
            CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(img, &g_fg.preview_dsc);
            CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(img, 324, 384);
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(img, FG_ALIGN_CENTER, 0, 0);
        }

        lbl = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(card, (const void *)0);
        if (lbl) {
            pos = fg_append_str(info, 0u, sizeof(info), g_fg.fallback ? "Fallback " : "Q12 Frosted ");
            pos = fg_append_u32(info, pos, sizeof(info), g_fg.last_cost_ms);
            pos = fg_append_str(info, pos, sizeof(info), " ms\nr=");
            pos = fg_append_u32(info, pos, sizeof(info), g_fg.radius);
            (void)fg_append_str(info, pos, sizeof(info), " | Tap close");
            CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(
                lbl, (const void *)(uintptr_t)CORE_STYLE_CJK_24, 255u, 0u);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                lbl, FG_STYLE_TEXT_COLOR, 0xFFFFFFu, 0u);
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(lbl, info);
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(lbl, FG_ALIGN_CENTER, 0, 0);
        }
    }
    CALL_FW(fn_lv_obj_invalidate_t, FW_LV_OBJ_INVALIDATE)(root);
}


/* --------------------------------------------------------------------------
 * Control Center Pre-Rendered Watchface Blur Backdrop
 * Pre-captures & blurs the active Watchface into a static 96x112 ping-pong
 * buffer while resting on the Watchface (cc_page->coords.x1 == -432, y1 == 0),
 * attached behind Control Center's scroll container (index 0) so swiping into
 * Control Center shows the blurred watchface at 60 FPS with 0 ms stall.
 * -------------------------------------------------------------------------- */
static int fg_ptr_valid(const void *p)
{
    uintptr_t a = (uintptr_t)p;
    return (a >= (uintptr_t)0x10000000u && a < (uintptr_t)0xE0000000u);
}

static void fg_cc_bg_init_dsc(uint8_t slot)
{
    fg_lv_image_dsc_t *d = &g_fg.cc_bg_dsc[slot & 1u];
    fg_zero(d, (uint32_t)sizeof(*d));
    d->magic     = O65M_FG_LV_MAGIC;
    d->cf        = O65M_FG_LV_CF_XRGB8888; /* Opaque fast-path: skips VG-Lite SRC_OVER alpha blend */
    d->flags     = 0x0002u; /* MODIFIABLE (no premul needed for opaque XRGB8888) */
    d->w         = FG_CC_BG_W;
    d->h         = FG_CC_BG_H;
    d->stride    = FG_CC_BG_W * 4u;
    d->data_size = FG_CC_BG_BYTES;
    d->data      = g_fg.cc_bg_pixels[slot & 1u];
}

static void fg_on_cc_page_scroll(void *event);

static void fg_cc_anim_apply(uint32_t pad_top, uint32_t pad_row, uint32_t img_opa)
{
    if (fg_ptr_valid(g_fg.cc_bg_cont)) {
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            g_fg.cc_bg_cont, FG_STYLE_PAD_TOP, pad_top, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            g_fg.cc_bg_cont, FG_STYLE_PAD_ROW, pad_row, 0u);
    }
    if (fg_ptr_valid(g_fg.cc_bg_img)) {
        if (img_opa > 255u) img_opa = 255u;
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            g_fg.cc_bg_img, FG_STYLE_IMAGE_OPA, img_opa, 0u);
    }
}

static void fg_cc_anim_stop(int snap_stock)
{
    if (g_fg.cc_anim_timer) {
        void *t = g_fg.cc_anim_timer;
        g_fg.cc_anim_timer = (void *)0;
        CALL_FW(fg_fn_lv_timer_del_t, FW_LV_TIMER_DEL)(t);
    }
    g_fg.cc_anim_active = 0u;
    if (snap_stock) {
        fg_cc_anim_apply(6u, 1u, 255u);
    }
}

static void fg_cc_anim_timer_cb(void *timer)
{
    uint32_t now, dt_ms;
    float dt, f_pad, f_opa;
    int32_t pt, pr, opa;
    (void)timer;

    if (!g_fg.cc_anim_active || !fg_ptr_valid(g_fg.cc_bg_cont) || !fg_ptr_valid(g_fg.cc_bg_img)) {
        fg_cc_anim_stop(1);
        return;
    }

    now = fg_now_ms();
    if ((now - g_fg.cc_anim_start_ms) >= 600u) {
        fg_cc_anim_stop(1);
        return;
    }

    dt_ms = (now >= g_fg.cc_anim_last_ms) ? (now - g_fg.cc_anim_last_ms) : 16u;
    if (dt_ms == 0u) dt_ms = 1u;
    if (dt_ms > 50u) dt_ms = 50u;
    g_fg.cc_anim_last_ms = now;
    dt = (float)dt_ms * 0.001f;

    /* Critically-damped snappy spring (k=380, c=36) toward 0.0f for pad offset */
    f_pad = -380.0f * g_fg.cc_sp_pad_pos - 36.0f * g_fg.cc_sp_pad_vel;
    g_fg.cc_sp_pad_vel += f_pad * dt;
    g_fg.cc_sp_pad_pos += g_fg.cc_sp_pad_vel * dt;
    if (g_fg.cc_sp_pad_pos < 0.0f) g_fg.cc_sp_pad_pos = 0.0f;

    /* Snappy spring for leaf cc_bg_img opacity toward 255 */
    f_opa = 380.0f * (g_fg.cc_sp_opa_target - g_fg.cc_sp_opa_pos) - 36.0f * g_fg.cc_sp_opa_vel;
    g_fg.cc_sp_opa_vel += f_opa * dt;
    g_fg.cc_sp_opa_pos += g_fg.cc_sp_opa_vel * dt;
    if (g_fg.cc_sp_opa_pos < 0.0f) g_fg.cc_sp_opa_pos = 0.0f;
    if (g_fg.cc_sp_opa_pos > 255.0f) g_fg.cc_sp_opa_pos = 255.0f;

    pt  = 6 + (int32_t)(g_fg.cc_sp_pad_pos + 0.5f);
    pr  = 1 + (int32_t)(g_fg.cc_sp_pad_pos * 0.45f + 0.5f);
    opa = (int32_t)(g_fg.cc_sp_opa_pos + 0.5f);
    fg_cc_anim_apply((uint32_t)pt, (uint32_t)pr, (uint32_t)opa);

    if (g_fg.cc_sp_pad_pos < 0.4f &&
        g_fg.cc_sp_pad_vel > -1.0f && g_fg.cc_sp_pad_vel < 1.0f &&
        (g_fg.cc_sp_opa_target - g_fg.cc_sp_opa_pos) < 1.5f &&
        (g_fg.cc_sp_opa_target - g_fg.cc_sp_opa_pos) > -1.5f) {
        fg_cc_anim_stop(1);
    }
}

static void fg_cc_anim_start(float init_pad_offset, float init_opa)
{
    uint32_t now;
    if (!g_fg.cc_anim_enabled || !g_fg.cc_bg_valid) return;
    if (!fg_ptr_valid(g_fg.cc_bg_cont) || !fg_ptr_valid(g_fg.cc_bg_img)) return;

    now = fg_now_ms();
    g_fg.cc_sp_pad_pos    = init_pad_offset;
    g_fg.cc_sp_pad_vel    = 0.0f;
    g_fg.cc_sp_opa_pos    = init_opa;
    g_fg.cc_sp_opa_vel    = 0.0f;
    g_fg.cc_sp_opa_target = 255.0f;
    g_fg.cc_anim_start_ms = now;
    g_fg.cc_anim_last_ms  = now;
    g_fg.cc_anim_active   = 1u;

    if (!g_fg.cc_anim_timer) {
        g_fg.cc_anim_timer = CALL_FW(fg_fn_lv_timer_create_t, FW_LV_TIMER_CREATE)(
            fg_cc_anim_timer_cb, 16u, (void *)0);
        if (!g_fg.cc_anim_timer) {
            fg_cc_anim_stop(1);
        }
    }
}

static void fg_cc_unhook_scroll(void)
{
    if (g_fg.cc_scroll_hooked && fg_ptr_valid(g_fg.cc_bg_parent)) {
        (void)CALL_FW(fn_lv_obj_remove_event_cb_t, FW_LV_OBJ_REMOVE_EVENT_CB)(
            g_fg.cc_bg_parent, (void *)fg_on_cc_page_scroll);
    }
    g_fg.cc_scroll_hooked = 0u;
}

static void fg_on_cc_page_scroll(void *event)
{
    uint32_t code;
    int32_t cc_x1;
    if (!g_fg.cc_anim_enabled || !g_fg.cc_bg_valid) return;
    if (!fg_ptr_valid(g_fg.cc_bg_parent) || !fg_ptr_valid(g_fg.cc_bg_img)) return;

    code = CALL_FW(fn_lv_event_get_code_t, FW_LV_EVENT_GET_CODE)(event);
    cc_x1 = *(const int32_t *)((const uint8_t *)g_fg.cc_bg_parent + 0x1cu);

    if (code == FG_EVENT_SCROLL_BEGIN) {
        if (cc_x1 <= -400) {
            /* Pulling in from Watchface: prime backdrop transparent & subtle pad offset */
            fg_cc_anim_stop(0);
            fg_cc_anim_apply(24u, 9u, 24u);
        }
    } else if (code == FG_EVENT_SCROLL) {
        /* Real-time drag-coupled leaf IMAGE_OPA (0..255) — zero offscreen layer */
        if (cc_x1 > -(int32_t)FG_SCREEN_W && cc_x1 <= 0) {
            int32_t progress = (cc_x1 + (int32_t)FG_SCREEN_W) * 255 / (int32_t)FG_SCREEN_W;
            if (progress < 0) progress = 0;
            if (progress > 255) progress = 255;
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                g_fg.cc_bg_img, FG_STYLE_IMAGE_OPA, (uint32_t)progress, 0u);
        }
    } else if (code == FG_EVENT_SCROLL_END) {
        if (cc_x1 >= -16) {
            /* Settled open on Control Center: finish spring slide-up + opa -> 255 */
            fg_cc_anim_start(18.0f, 200.0f);
        } else if (cc_x1 <= -416) {
            /* Settled closed back on Watchface: restore stock padding immediately */
            fg_cc_anim_stop(1);
        }
    }
}

static void fg_on_cc_bg_delete(void *event)
{
    if (CALL_FW(fn_lv_event_get_code_t, FW_LV_EVENT_GET_CODE)(event) == FG_EVENT_DELETE) {
        fg_cc_anim_stop(0);
        fg_cc_unhook_scroll();
        g_fg.cc_bg_img        = (void *)0;
        g_fg.cc_bg_parent     = (void *)0;
        g_fg.cc_bg_cont       = (void *)0;
        g_fg.cc_bg_styled_cnt = 0u;
    }
}

static void fg_cc_bg_detach(void)
{
    fg_cc_anim_stop(1);
    fg_cc_unhook_scroll();
    if (g_fg.cc_bg_img && !g_fg.cc_bg_in_delete) {
        void *img = g_fg.cc_bg_img;
        g_fg.cc_bg_in_delete  = 1u;
        g_fg.cc_bg_img        = (void *)0;
        g_fg.cc_bg_parent     = (void *)0;
        g_fg.cc_bg_cont       = (void *)0;
        g_fg.cc_bg_styled_cnt = 0u;
        CALL_FW(fn_lv_obj_delete_t, FW_LV_OBJ_DELETE)(img);
        g_fg.cc_bg_in_delete  = 0u;
    }
}

static uint32_t fg_cc_bg_mean_luma(const uint8_t *bgra, uint32_t pixels)
{
    uint32_t i, sum = 0u;
    if (!bgra || pixels == 0u) return 0u;
    for (i = 0u; i < pixels; i += 4u) {
        const uint8_t *p = bgra + i * 4u;
        sum += ((uint32_t)p[0] + ((uint32_t)p[1] << 1) + (uint32_t)p[2]) >> 2;
    }
    return sum / (pixels >> 2);
}

static void fg_cc_bg_apply_glass_pill(void *obj)
{
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        obj, FG_STYLE_BG_COLOR, 0xFFFFFFu, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        obj, FG_STYLE_BG_OPA, 42u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        obj, FG_STYLE_BORDER_WIDTH, 2u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        obj, FG_STYLE_BORDER_COLOR, 0xFFFFFFu, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        obj, FG_STYLE_BORDER_OPA, 95u, 0u);
}

/* Restyle verified fusion_icon_cont (0x61b860c8, 408x124, radius=40) & clear
 * its parent container (0x61b8651c) opaque background, plus fallback scan for
 * any wide opaque wrapper band inside cc_cont. Never alters fusion height. */
static void fg_cc_bg_style_children(void *cc_cont)
{
    void *fusion_cont;
    void *fusion_parent;
    uint32_t cnt, i;
    if (!fg_ptr_valid(cc_cont)) return;

    cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(cc_cont);
    if (cnt == g_fg.cc_bg_styled_cnt && g_fg.cc_bg_cont == cc_cont) return;
    g_fg.cc_bg_styled_cnt = cnt;

    /* 1. Direct verified pointers from o65m 3.110.078 control_center_create */
    fusion_parent = *(void * volatile *)(uintptr_t)FW_CC_FUSION_PARENT_PTR;
    if (fg_ptr_valid(fusion_parent)) {
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            fusion_parent, FG_STYLE_BG_OPA, 0u, 0u);
    }
    fusion_cont = *(void * volatile *)(uintptr_t)FW_CC_FUSION_CONT_PTR;
    if (fg_ptr_valid(fusion_cont)) {
        fg_cc_bg_apply_glass_pill(fusion_cont);
    }

    /* 2. Fallback: clear any full-width opaque wrapper band inside cc_cont */
    if (cnt > 24u) cnt = 24u;
    for (i = 0u; i < cnt; i++) {
        void *ch = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(cc_cont, (int32_t)i);
        int32_t x1, y1, x2, y2, w, h;
        if (!fg_ptr_valid(ch) || ch == fusion_cont) continue;

        x1 = *(const int32_t *)((const uint8_t *)ch + 0x1cu);
        y1 = *(const int32_t *)((const uint8_t *)ch + 0x20u);
        x2 = *(const int32_t *)((const uint8_t *)ch + 0x24u);
        y2 = *(const int32_t *)((const uint8_t *)ch + 0x28u);
        w = x2 - x1 + 1;
        h = y2 - y1 + 1;

        if (w >= 418 && h >= 85 && h <= 220) {
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                ch, FG_STYLE_BG_OPA, 0u, 0u);
        }
    }
}

static int fg_cc_bg_ensure_attached(void *cc_cont, void *cc_page)
{
    void *img;
    if (g_fg.cc_bg_img && g_fg.cc_bg_parent == cc_page) {
        if (g_fg.cc_bg_cont != cc_cont) {
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                cc_cont, FG_STYLE_BG_OPA, 0u, 0u);
            g_fg.cc_bg_cont = cc_cont;
            g_fg.cc_bg_styled_cnt = 0u;
        }
        fg_cc_bg_style_children(cc_cont);
        return 1;
    }

    fg_cc_bg_detach();

    if (!g_fg.cc_bg_valid) {
        g_fg.cc_bg_slot = 0u;
        fg_fill_fallback_bgra(g_fg.cc_bg_pixels[0], FG_CC_BG_W, FG_CC_BG_H);
        fg_dcache_clean_invalidate(g_fg.cc_bg_pixels[0], FG_CC_BG_BYTES);
        fg_cc_bg_init_dsc(0u);
    }

    img = CALL_FW(fn_lv_image_create_t, FW_LV_IMAGE_CREATE)(cc_page, (const void *)0);
    if (!img) return 0;

    CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(img);
    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(img, (int32_t)FG_SCREEN_W, (int32_t)FG_SCREEN_H);
    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(img, FG_ALIGN_CENTER, 0, 0);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(img, FG_FLAG_CLICKABLE);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(img, FG_FLAG_SCROLLABLE);
    CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(img, &g_fg.cc_bg_dsc[g_fg.cc_bg_slot]);
    CALL_FW(fn_lv_image_set_inner_align_t, FW_LV_IMAGE_SET_INNER_ALIGN)(img, FG_IMAGE_ALIGN_STRETCH);
    CALL_FW(fn_lv_obj_move_to_index_t, FW_LV_OBJ_MOVE_TO_INDEX)(img, 0);
    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
        img, (void *)fg_on_cc_bg_delete, FG_EVENT_DELETE, (void *)0);

    /* Keep Control Center scroll container transparent so cc_bg_img shows through */
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        cc_cont, FG_STYLE_BG_OPA, 0u, 0u);

    g_fg.cc_bg_img        = img;
    g_fg.cc_bg_parent     = cc_page;
    g_fg.cc_bg_cont       = cc_cont;
    g_fg.cc_bg_styled_cnt = 0u;
    fg_cc_bg_style_children(cc_cont);
    g_fg.cc_bg_attach_ms  = fg_now_ms();

    /* Hook native scroll events on cc_page for zero-polling drag fade + spring entry */
    if (g_fg.cc_anim_enabled && !g_fg.cc_scroll_hooked) {
        CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            cc_page, (void *)fg_on_cc_page_scroll, FG_EVENT_ALL, (void *)0);
        g_fg.cc_scroll_hooked = 1u;
    }
    return 1;
}

static int fg_cc_bg_capture_watchface(void)
{
    const fg_lv_draw_buf_t *fb;
    o65m_fg_params_t params;
    uint8_t next_slot;
    uint8_t *dst;
    uint32_t t0, t1;
    int32_t rc;

    if (!g_fg.cc_bg_img || g_fg.in_capture || g_fg.cc_anim_active) return 0;
    fb = fg_get_active_fb();
    if (!fb) return 0;

    next_slot = (uint8_t)(g_fg.cc_bg_slot ^ 1u);
    dst = g_fg.cc_bg_pixels[next_slot];

    g_fg.in_capture = 1u;
    t0 = fg_now_ms();
    fg_dcache_clean_invalidate(fb->data, fb->data_size);
    rc = o65m_fg_downsample_to_bgra(fb->data, fb->header.w, fb->header.h,
                                    fb->header.stride, fb->header.cf,
                                    dst, FG_CC_BG_W, FG_CC_BG_H);
    if (rc == 0) {
        /* Never overwrite a good watchface blur with an all-black AOD/wake frame */
        if (g_fg.cc_bg_valid && fg_cc_bg_mean_luma(dst, FG_CC_BG_PIXELS) < 6u) {
            g_fg.in_capture = 0u;
            return 0;
        }
        o65m_fg_params_default(&params);
        params.radius        = (g_fg.radius <= 3u) ? 5u : ((g_fg.radius <= 6u) ? 8u : 11u);
        params.passes        = (g_fg.radius <= 3u) ? 1u : 2u;
        params.dark_lift     = 0u;
        params.rim_highlight = 0u;
        params.tint_argb     = 0xFF000000u;
        params.tint_alpha    = 88u; /* ~34% dark scrim for crisp white glyphs & glass rims */
        rc = o65m_fg_blur_q12_inplace(dst, FG_CC_BG_W, FG_CC_BG_H,
                                      g_fg.lin_a, g_fg.scratch_b.lin_b, &params);
    }
    t1 = fg_now_ms();
    g_fg.in_capture = 0u;

    if (rc != 0) return 0;
    if (t1 >= t0) g_fg.last_cost_ms = t1 - t0;

    fg_dcache_clean_invalidate(dst, FG_CC_BG_BYTES);
    fg_cc_bg_init_dsc(next_slot);
    g_fg.cc_bg_slot = next_slot;
    g_fg.cc_bg_valid = 1u;
    g_fg.cc_bg_last_ms = t1;
    g_fg.cc_bg_capture_count++;
    CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(
        g_fg.cc_bg_img, &g_fg.cc_bg_dsc[next_slot]);
    return 1;
}

static void fg_cc_bg_tick(void)
{
    void *cc_cont;
    void *cc_page;
    void *home_scr;
    void *act_scr;
    void *wf_root;
    void *wf_desc;
    uint8_t home_paused;
    int32_t cc_x1, cc_y1;
    uint32_t now;
    int wf_changed;

    if (!g_fg.cc_blur_enabled) {
        fg_cc_bg_detach();
        return;
    }
    if (g_fg.preview_root || g_fg.in_capture || g_fg.cc_anim_active) return;

    cc_cont = *(void * volatile *)(uintptr_t)FW_CC_CONT_PTR;
    if (!fg_ptr_valid(cc_cont)) return;

    cc_page = CALL_FW(fn_lv_obj_get_parent_t, FW_LV_OBJ_GET_PARENT)(cc_cont);
    if (!fg_ptr_valid(cc_page)) return;

    if (!fg_cc_bg_ensure_attached(cc_cont, cc_page)) return;

    /* Capture ONLY when resting squarely on the live Watchface (home_scr active,
     * home_paused == 0, Control Center parked off-screen left at x1 == -432, y1 == 0). */
    home_scr = CALL_FW(fn_lv_obj_get_screen_t, FW_LV_OBJ_GET_SCREEN)(cc_page);
    act_scr  = CALL_FW(fn_lv_screen_active_t, FW_LV_SCREEN_ACTIVE)((void *)0);
    if (!home_scr || act_scr != home_scr) return;

    home_paused = *(const uint8_t volatile *)(uintptr_t)FW_HOME_PAUSED_FLAG;
    if (home_paused != 0u) return;

    cc_x1 = *(const int32_t *)((const uint8_t *)cc_page + 0x1cu);
    cc_y1 = *(const int32_t *)((const uint8_t *)cc_page + 0x20u);
    if (cc_x1 != -(int32_t)FG_SCREEN_W || cc_y1 != 0) return;

    /* Event-driven watchface change detection: zero periodic polling churn! */
    wf_root = *(void * volatile *)(uintptr_t)FW_WF_ROOT_PTR;
    wf_desc = *(void * volatile *)(uintptr_t)FW_WF_DESC_PTR;
    wf_changed = (wf_root != g_fg.cc_last_wf_root || wf_desc != g_fg.cc_last_wf_desc);

    now = fg_now_ms();
    if (!g_fg.cc_bg_valid) {
        if ((now - g_fg.cc_bg_attach_ms) < FG_CC_BG_BOOT_DELAY_MS) return;
        if (fg_cc_bg_capture_watchface()) {
            g_fg.cc_last_wf_root = wf_root;
            g_fg.cc_last_wf_desc = wf_desc;
        }
    } else if (wf_changed) {
        if (fg_cc_bg_capture_watchface()) {
            g_fg.cc_last_wf_root = wf_root;
            g_fg.cc_last_wf_desc = wf_desc;
        }
    }
}


static void fg_subsys_ensure_init(const struct canopus_context_v1 *ctx)
{
    if (!g_fg.initialized) {
        fg_zero(&g_fg, (uint32_t)sizeof(g_fg));
        g_fg.sys_hook_enabled = 1u;
        g_fg.cc_blur_enabled  = 1u;
        g_fg.cc_anim_enabled  = 1u;
        /* Native o65m 416x200 widget cards render 1:1 without auto-scaling (and Heartrate
         * expects 416x200 I8), so serving the 112x128 BGRA8888 canvas causes a top-left
         * 112x128 smudge on Activities and horizontal stripe corruption on Heartrate while
         * masking Phase 1 native 416x200 OS4 .res cards. Keep OFF by default (opt-in only). */
        g_fg.widget_glass_enabled = 0u;
        if (ctx && ctx->fs && ctx->fs->open && ctx->fs->close) {
            int32_t kfd = ctx->fs->open(ctx, FG_NO_SYS_HOOK_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_fg.sys_hook_enabled = 0u;
            }
            kfd = ctx->fs->open(ctx, FG_ENABLE_WIDGET_GLASS_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_fg.widget_glass_enabled = 1u;
            }
            kfd = ctx->fs->open(ctx, FG_NO_CC_BLUR_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_fg.cc_blur_enabled = 0u;
            }
            kfd = ctx->fs->open(ctx, FG_NO_CC_ANIM_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_fg.cc_anim_enabled = 0u;
            }
        }
        g_fg.radius        = 6u;
        g_fg.rim_highlight = 0u;
        g_fg.dark_lift     = 1u;
        g_fg.ipc_timer_id  = -1;
        g_fg.initialized   = 1u;
    }
    g_fg.ctx = ctx;
}

static void fg_subsys_activate(const struct canopus_context_v1 *ctx)
{
    fg_subsys_ensure_init(ctx);
    fg_install_fs_hook();
    fg_publish_abi();
}

static void fg_subsys_deactivate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    fg_cc_bg_detach();
    fg_close_preview();
    fg_unpublish_abi();
    fg_uninstall_fs_hook();
}

static void fg_subsys_tick(const struct canopus_context_v1 *ctx)
{
    fg_cc_bg_tick();
    fg_poll_quickapp_ipc(ctx, 0, (void *)0);
}
