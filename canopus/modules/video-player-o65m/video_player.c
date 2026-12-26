/*
 * video_player.c — REDMI Watch 5 eSIM (o65m, FW 3.110.078)
 * Hardware Video Playback Service v2.0.0 for QuickApps (Canopus ABI v2)
 *
 * Features:
 *   - Hardware decode via firmware-native lvx_video_* widget (Hantro x170 VPU
 *     /dev/hx170dec + VG-Lite 2D GPU + /dev/audio/pcm0p A/V sync).
 *   - Exact-slice dynamic MPU Non-Cacheable VPU heap with 1500 ms delayed
 *     restore and graceful PAUSE + devsink@display flush + STOP exit.
 *   - QuickApp File IPC Service (zero-copy playback of internal://files/... and
 *     internal://cache/... MP4s, fullscreen or embedded (x,y,w,h) overlay,
 *     optional HUD, touch-through, dynamic rect/seek/volume, atomic
 *     vp_status.json feedback, and ttl_sec zombie-overlay watchdog).
 *   - Lightweight Canopus Manager status & emergency-stop UI page.
 *   - Zero libc, zero float, zero 64-bit division.
 */

#include <stdint.h>
#include <stddef.h>

#include "canopus_module_entry.h"
#include "canopus_ui.h"

#define VP_MODULE_ID      "video_player"
#define VP_MODULE_VERSION "2.1.8"

#ifndef CANOPUS_TARGET_ID
#define CANOPUS_TARGET_ID "redmi-watch-5-esim-3.110.078"
#endif

/* --------------------------------------------------------------------------
 * Verified o65m 3.110.078 Thumb callable addresses (base 0x605C0000)
 * -------------------------------------------------------------------------- */
/* NuttX VFS */
#ifndef FW_NUTTX_OPEN
#define FW_NUTTX_OPEN                  0x60b75ffdu
#endif
#ifndef FW_NUTTX_READ
#define FW_NUTTX_READ                  0x60b766cdu
#endif
#ifndef FW_NUTTX_WRITE
#define FW_NUTTX_WRITE                 0x60b77a05u
#endif
#ifndef FW_NUTTX_LSEEK
#define FW_NUTTX_LSEEK                 0x60b75aa9u
#endif
#ifndef FW_NUTTX_CLOSE
#define FW_NUTTX_CLOSE                 0x60b728b5u
#endif
#ifndef FW_NUTTX_UNLINK
#define FW_NUTTX_UNLINK                0x60b778c5u
#endif
#ifndef FW_NUTTX_RENAME
#define FW_NUTTX_RENAME                0x60b7674du
#endif
#ifndef FW_NUTTX_OPENDIR
#define FW_NUTTX_OPENDIR               0x605f5d05u
#endif
#ifndef FW_NUTTX_READDIR
#define FW_NUTTX_READDIR               0x605f5d6du
#endif
#ifndef FW_NUTTX_CLOSEDIR
#define FW_NUTTX_CLOSEDIR              0x605f5d41u
#endif

/* Power / Screen */
#ifndef FW_WAKELOCK_CREATE
#define FW_WAKELOCK_CREATE             0x60f0498du
#endif
#ifndef FW_WAKELOCK_ACQUIRE
#define FW_WAKELOCK_ACQUIRE            0x60f04ae1u
#endif
#ifndef FW_WAKELOCK_RELEASE
#define FW_WAKELOCK_RELEASE            0x60f04badu
#endif
/* Public screen_turn_on(tag, source) wrapper at 0x60F0BB00 (Thumb 0x60F0BB01)
 * checks g_screen.refcount before calling internal 0x60F0A5E0 so it never
 * leaks g_screen.refcount or breaks auto-sleep / palm-cover-to-sleep. */
#ifndef FW_SCREEN_TURN_ON
#define FW_SCREEN_TURN_ON              0x60f0bb01u
#endif
#define VP_WAKELOCK_LEVEL_KEEP_ON      6u
#define VP_SCREEN_SOURCE_WAKELOCK      26u

/* LVGL v9 core */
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
#ifndef FW_LV_LABEL_CREATE
#define FW_LV_LABEL_CREATE             0x60aa3509u
#endif
#ifndef FW_LV_LABEL_SET_TEXT
#define FW_LV_LABEL_SET_TEXT           0x60aa40b5u
#endif
#ifndef FW_LV_EVENT_GET_CODE
#define FW_LV_EVENT_GET_CODE           0x60a5d931u
#endif
#ifndef FW_LV_EVENT_GET_USER_DATA
#define FW_LV_EVENT_GET_USER_DATA      0x60a5d955u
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
#define FW_STYLE_MISANS_MEDIUM_24      0x61ba53ecu
#endif

/* LVGL v9 lvx_video widget (ext/video/lvx_video_adapter.c) */
#ifndef FW_LVX_VIDEO_CREATE
#define FW_LVX_VIDEO_CREATE            0x60aae821u
#endif
#ifndef FW_LVX_VIDEO_SET_SRC
#define FW_LVX_VIDEO_SET_SRC           0x60aae83du
#endif
#ifndef FW_LVX_VIDEO_SET_SRC_OPT
#define FW_LVX_VIDEO_SET_SRC_OPT       0x60aae855u
#endif
#ifndef FW_LVX_VIDEO_START
#define FW_LVX_VIDEO_START             0x60aae869u
#endif
#ifndef FW_LVX_VIDEO_STOP
#define FW_LVX_VIDEO_STOP              0x60aae895u
#endif
#ifndef FW_LVX_VIDEO_SEEK
#define FW_LVX_VIDEO_SEEK              0x60aae8d5u
#endif
#ifndef FW_LVX_VIDEO_PAUSE
#define FW_LVX_VIDEO_PAUSE             0x60aae8e9u
#endif
#ifndef FW_LVX_VIDEO_RESUME
#define FW_LVX_VIDEO_RESUME            0x60aae915u
#endif
#ifndef FW_LVX_VIDEO_SET_LOOP
#define FW_LVX_VIDEO_SET_LOOP          0x60aae941u
#endif
#ifndef FW_LVX_VIDEO_SET_EVENT_CB
#define FW_LVX_VIDEO_SET_EVENT_CB      0x60aae955u
#endif
#ifndef FW_LVX_VIDEO_FRAME_CB
#define FW_LVX_VIDEO_FRAME_CB          0x60aae679u
#endif
#ifndef FW_MEDIA_GRAPH_SEND_CMD
#define FW_MEDIA_GRAPH_SEND_CMD        0x60d8f39du
#endif

/* Typed function pointers */
typedef int (*fn_open_t)(const char *, int, ...);
typedef int (*fn_read_t)(int, void *, uint32_t);
typedef int (*fn_write_t)(int, const void *, uint32_t);
typedef int64_t (*fn_lseek_t)(int, int64_t, int);
typedef int (*fn_close_t)(int);
typedef int (*fn_unlink_t)(const char *);
typedef int (*fn_rename_t)(const char *, const char *);
typedef void *(*fn_opendir_t)(const char *);
typedef const uint8_t *(*fn_readdir_t)(void *);
typedef int (*fn_closedir_t)(void *);

typedef void *(*fn_wakelock_create_t)(uint32_t, const char *);
typedef void (*fn_wakelock_op_t)(void *);
typedef void (*fn_screen_turn_on_t)(const char *, uint32_t);

typedef void *(*fn_lv_layer_top_t)(void *);
typedef void *(*fn_lv_obj_create_t)(void *, const void *);
typedef void (*fn_lv_obj_delete_t)(void *);
typedef void (*fn_lv_obj_set_size_t)(void *, int32_t, int32_t);
typedef void (*fn_lv_obj_align_t)(void *, uint32_t, int32_t, int32_t);
typedef void (*fn_lv_obj_flag_t)(void *, uint32_t);
typedef void *(*fn_lv_obj_add_event_cb_t)(void *, void *, uint32_t, void *);
typedef void (*fn_lv_obj_set_local_style_prop_t)(void *, uint32_t, uint32_t, uint32_t);
typedef void (*fn_lv_obj_remove_style_all_t)(void *);
typedef void *(*fn_lv_label_create_t)(void *);
typedef void (*fn_lv_label_set_text_t)(void *, const char *);
typedef uint32_t (*fn_lv_event_get_code_t)(void *);
typedef void *(*fn_lv_event_get_user_data_t)(void *);
typedef void *(*fn_lv_timer_create_t)(void (*)(void *), uint32_t, void *);
typedef void (*fn_lv_timer_del_t)(void *);
typedef void (*fn_lvx_style_apply_t)(void *, const void *, uint32_t, uint32_t);

typedef void *(*fn_lvx_video_create_t)(void *);
typedef void *(*fn_lvx_video_set_src_t)(void *, const char *);
typedef void *(*fn_lvx_video_set_src_opt_t)(void *, const char *, const char *);
typedef int (*fn_lvx_video_op_t)(void *);
typedef int (*fn_lvx_video_i32_t)(void *, int32_t);
typedef int (*fn_lvx_video_u32_t)(void *, uint32_t);
typedef int (*fn_lvx_video_set_cb_t)(void *, uint32_t, void *, void (*)(void *));
typedef void (*fn_lvx_video_frame_cb_t)(void *);
typedef int (*fn_media_graph_send_cmd_t)(const char *, const char *, const char *, char *, int);

#define CALL_FW(type, addr) ((type)(uintptr_t)(addr))

/* Verified NuttX VFS constants on o65m 3.110.078 */
#define VP_O_RDONLY           0x0001
#define VP_O_WRONLY           0x0002
#define VP_O_CREAT            0x0004
#define VP_O_TRUNC            0x0020
#define VP_SEEK_SET           0
#define VP_SEEK_END           2
#define VP_DT_DIR             4u

/* LVGL v9 constants verified from o65m */
#define VP_SCREEN_W           432
#define VP_SCREEN_H           514
#define VP_MIN_BOX_W          64
#define VP_MIN_BOX_H          64

#define VP_ALIGN_TOP_LEFT     1u
#define VP_ALIGN_TOP_MID      2u
#define VP_ALIGN_TOP_RIGHT    3u
#define VP_ALIGN_BOTTOM_LEFT  4u
#define VP_ALIGN_BOTTOM_MID   5u
#define VP_ALIGN_BOTTOM_RIGHT 6u
#define VP_ALIGN_LEFT_MID     7u
#define VP_ALIGN_CENTER       9u

#define VP_FLAG_HIDDEN        (1u << 0)
#define VP_FLAG_CLICKABLE     (1u << 1)
#define VP_FLAG_SCROLLABLE    (1u << 4)

#define VP_EVENT_CLICKED      7u

#define VP_STYLE_RADIUS       12u
#define VP_STYLE_BG_COLOR     28u
#define VP_STYLE_BG_OPA       29u
#define VP_STYLE_BORDER_W     48u
#define VP_STYLE_TEXT_COLOR   88u

#define VP_PROG_BAR_W         364

/* QuickApp IPC paths & timing */
#define VP_QA_FILES_ROOT      "/data/quickapp/files"
#define VP_QA_CACHE_ROOT      "/data/quickapp/cache"
#define VP_GLOBAL_IPC_DIR     "/data/canopus"
#define VP_CMD_FILENAME       "vp_cmd.json"
#define VP_STATUS_FILENAME    "vp_status.json"
#define VP_STATUS_TMP_NAME    "vp_status.tmp"
#define VP_IPC_POLL_MS        250u
#define VP_IPC_SCAN_DIV       18u    /* Check /data/quickapp/files stat every ~4.5s */
#define VP_IPC_SCAN_SAFETY_DIV 120u  /* Unconditional fallback full scan every ~30.0s */

/* Post-stop mediad teardown cooldown before 2nd play can safely reopen Video0 */
#define VP_REOPEN_COOLDOWN_MS 600u

/* Static .bss buffer capacities (kept off LVGL timer stack to prevent overflow) */
#define VP_PATH_MAX           1536u  /* Fits long Bilibili/CDN signed URLs */
#define VP_OPT_MAX            2048u  /* Escaped FFmpeg AVDictionary options string */
#define VP_HDR_MAX            1024u  /* Single HTTP header/cookie/UA/referer scratch */
#define VP_IPC_MAX            4096u  /* Full vp_cmd.json payload buffer */

/* Canopus UI event IDs */
enum {
    EV_TOGGLE_IPC  = 100,
    EV_STOP_NOW    = 101,
    EV_PLAY_LOCAL  = 102,
    EV_TOGGLE_LOOP = 103,
    EV_VOL_DOWN    = 104,
    EV_VOL_UP      = 105,
    EV_RESCAN      = 106
};

/* Overlay button IDs */
#define BTN_ID_TOGGLE_HUD  ((void *)(uintptr_t)1u)
#define BTN_ID_PLAY_PAUSE  ((void *)(uintptr_t)2u)
#define BTN_ID_REPLAY      ((void *)(uintptr_t)3u)
#define BTN_ID_EXIT        ((void *)(uintptr_t)4u)
#define BTN_ID_SEEK_BACK   ((void *)(uintptr_t)5u)
#define BTN_ID_SEEK_FWD    ((void *)(uintptr_t)6u)
#define BTN_ID_VOL_DOWN    ((void *)(uintptr_t)7u)
#define BTN_ID_VOL_UP      ((void *)(uintptr_t)8u)

/* Play configuration passed to open_video_overlay() */
struct vp_play_cfg {
    int32_t  x;
    int32_t  y;
    int32_t  w;
    int32_t  h;
    uint32_t hud_enabled;
    uint32_t loop_enabled;
    uint32_t volume_pct;
    uint32_t touch_pass;
    uint32_t ttl_sec;
    uint32_t duration_sec;
};

static const char *const k_video_candidates[] = {
    "/data/video_demo.mp4",
    "/data/video_demo_15s.mp4",
    "/data/canopus/r0.video_player/video_demo_15s.mp4",
    "/data/canopus/r1.video_player/video_demo_15s.mp4",
    "/data/test.mp4",
    "/data/video.mp4"
};
#define NUM_CANDIDATES (sizeof(k_video_candidates) / sizeof(k_video_candidates[0]))

/* Static state in .bss */
static struct {
    const struct canopus_context_v1 *ctx;
    struct canopus_ui_context_v1 *ui_ctx;
    int ui_open;
    uint64_t last_ui_ev_ms;

    /* Service config & defaults */
    uint32_t prepared;
    uint32_t ipc_enabled;
    uint32_t default_loop;
    uint32_t volume_pct;

    /* QuickApp IPC state */
    int32_t  ipc_timer_id;
    void    *ipc_timer;
    uint32_t ipc_tick_count;
    uint32_t ipc_qa_root_mtime;
    uint8_t  ipc_qa_root_stat_valid;
    uint32_t ipc_cmd_count;
    uint32_t ipc_last_seq;
    uint32_t ipc_has_caller;
    uint32_t ipc_is_global;
    char     ipc_pkg[64];
    char     ipc_dir[128];
    uint32_t ipc_ttl_sec;
    uint32_t ipc_idle_ticks;     /* Incremented every 500ms in diag_timer */
    int32_t  last_err;
    char     last_msg[48];

    /* Local test video discovery */
    const char *local_path;
    int32_t     local_size_bytes;
    uint32_t    local_dur_sec;

    /* Active playback config & media state */
    char     active_path_buf[VP_PATH_MAX];
    char     active_opt_buf[VP_OPT_MAX];
    uint32_t active_dur_sec;
    int32_t  rect_x;
    int32_t  rect_y;
    int32_t  rect_w;
    int32_t  rect_h;
    uint32_t hud_enabled;
    uint32_t loop_enabled;
    uint32_t touch_pass;

    /* Active LVGL overlay widgets */
    void *overlay;
    void *video_obj;
    void *hud_top;
    void *hud_bottom;
    void *hud_prog_bg;
    void *hud_prog_fill;
    void *lbl_play_pause;
    void *lbl_hud_top;
    void *toast_box;
    void *lbl_toast;
    uint32_t toast_ticks;
    void *diag_timer;
    void *pump_timer;
    uint32_t media_ev_mask;
    uint32_t media_started;
    int32_t  start_rc;
    uint32_t diag_ticks;
    uint32_t hud_idle_ticks;
    uint32_t is_playing;
    uint32_t is_paused;
    uint32_t is_eof;
    uint32_t hud_visible;
    uint32_t exiting;
    uint32_t has_pending_play;
    char     pending_path[VP_PATH_MAX];
    char     pending_opt[VP_OPT_MAX];
    struct vp_play_cfg pending_cfg;

    /* Wakelock handle */
    void    *wakelock;
    uint32_t wakelock_held;
} g_vp;

static char s_ipc_buf[VP_IPC_MAX];
static char s_status_buf[768];
static char s_raw_path[VP_PATH_MAX];
static char s_full_path[VP_PATH_MAX];
static char s_next_path[VP_PATH_MAX];
static char s_next_opt[VP_OPT_MAX];
static char s_tmp_opt[VP_OPT_MAX];
static char s_hdr_scratch[VP_HDR_MAX];
static char s_hdr_merge[VP_HDR_MAX];
static char s_status_tmp_path[160];
static char s_status_dst_path[160];

/* --------------------------------------------------------------------------
 * Freestanding helpers (zero libc, zero float, zero 64-bit div)
 * -------------------------------------------------------------------------- */
static void vp_zero(void *dst, uint32_t n)
{
    volatile uint8_t *p = (volatile uint8_t *)dst;
    uint32_t i;
    for (i = 0u; i < n; i++) p[i] = 0u;
}

static uint32_t vp_strlen(const char *s)
{
    uint32_t n = 0u;
    if (!s) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

static int vp_streq(const char *a, const char *b)
{
    uint32_t i = 0u;
    if (!a || !b) return 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return a[i] == b[i];
}

static int vp_starts_with(const char *s, const char *p)
{
    uint32_t i = 0u;
    if (!s || !p) return 0;
    while (p[i] != '\0') {
        if (s[i] != p[i]) return 0;
        i++;
    }
    return 1;
}

static uint32_t vp_append_str(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (!dst || cap == 0u) return 0u;
    if (src) {
        while (src[i] != '\0' && pos + 1u < cap) {
            dst[pos++] = src[i++];
        }
    }
    dst[pos < cap ? pos : (cap - 1u)] = '\0';
    return pos;
}

static uint32_t vp_append_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t v)
{
    char tmp[12];
    uint32_t n = 0u;
    if (v == 0u) {
        tmp[n++] = '0';
    } else {
        while (v > 0u && n < sizeof(tmp)) {
            tmp[n++] = (char)('0' + (v % 10u));
            v /= 10u;
        }
    }
    while (n > 0u && pos + 1u < cap) {
        dst[pos++] = tmp[--n];
    }
    if (cap > 0u) dst[pos < cap ? pos : (cap - 1u)] = '\0';
    return pos;
}

static uint32_t vp_append_i32(char *dst, uint32_t pos, uint32_t cap, int32_t v)
{
    uint32_t mag;
    if (v < 0) {
        pos = vp_append_str(dst, pos, cap, "-");
        mag = (uint32_t)(-(v + 1)) + 1u;
    } else {
        mag = (uint32_t)v;
    }
    return vp_append_u32(dst, pos, cap, mag);
}

static uint32_t vp_append_mmss(char *dst, uint32_t pos, uint32_t cap, uint32_t sec)
{
    uint32_t m = sec / 60u;
    uint32_t s = sec % 60u;
    if (m < 10u) pos = vp_append_str(dst, pos, cap, "0");
    pos = vp_append_u32(dst, pos, cap, m);
    pos = vp_append_str(dst, pos, cap, ":");
    if (s < 10u) pos = vp_append_str(dst, pos, cap, "0");
    pos = vp_append_u32(dst, pos, cap, s);
    return pos;
}

static uint32_t vp_append_json_escaped(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (!dst || cap == 0u) return 0u;
    if (src) {
        while (src[i] != '\0' && pos + 2u < cap) {
            char c = src[i++];
            if (c == '"' || c == '\\') {
                dst[pos++] = '\\';
                dst[pos++] = c;
            } else if ((uint8_t)c >= 0x20u) {
                dst[pos++] = c;
            }
        }
    }
    dst[pos < cap ? pos : (cap - 1u)] = '\0';
    return pos;
}

static void vp_set_msg(int32_t err, const char *msg)
{
    g_vp.last_err = err;
    (void)vp_append_str(g_vp.last_msg, 0u, sizeof(g_vp.last_msg), msg ? msg : "ok");
}

static void vp_log(const char *msg)
{
    if (g_vp.ctx && g_vp.ctx->log && g_vp.ctx->log->write && msg) {
        g_vp.ctx->log->write(g_vp.ctx, CANOPUS_LOG_INFO, msg);
    }
}

static uint32_t vp_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |
           (uint32_t)p[3];
}

static uint64_t vp_be64(const uint8_t *p)
{
    return ((uint64_t)vp_be32(p) << 32) | (uint64_t)vp_be32(p + 4);
}

/* --------------------------------------------------------------------------
 * Pure-C MP4 moov->mvhd duration parser (zero libc, zero 64-bit div)
 * -------------------------------------------------------------------------- */
static uint32_t vp_probe_mp4_duration(const char *path)
{
    int fd;
    int64_t fsz, pos = 0;
    uint32_t iter;

    if (!path) return 0u;
    fd = CALL_FW(fn_open_t, FW_NUTTX_OPEN)(path, VP_O_RDONLY);
    if (fd < 0) return 0u;

    fsz = CALL_FW(fn_lseek_t, FW_NUTTX_LSEEK)(fd, (int64_t)0, VP_SEEK_END);
    if (fsz < 32) {
        CALL_FW(fn_close_t, FW_NUTTX_CLOSE)(fd);
        return 0u;
    }

    for (iter = 0u; iter < 64u && pos + 8 <= fsz; iter++) {
        uint8_t hdr[16];
        uint64_t box_sz;
        uint32_t hdr_len = 8u;
        int n;

        if (CALL_FW(fn_lseek_t, FW_NUTTX_LSEEK)(fd, pos, VP_SEEK_SET) < 0) break;
        n = CALL_FW(fn_read_t, FW_NUTTX_READ)(fd, hdr, 8u);
        if (n < 8) break;

        box_sz = (uint64_t)vp_be32(hdr);
        if (box_sz == 1u) {
            if (CALL_FW(fn_read_t, FW_NUTTX_READ)(fd, hdr + 8, 8u) < 8) break;
            box_sz = vp_be64(hdr + 8);
            hdr_len = 16u;
        } else if (box_sz == 0u) {
            box_sz = (uint64_t)(fsz - pos);
        }
        if (box_sz < (uint64_t)hdr_len) break;

        if (hdr[4] == 'm' && hdr[5] == 'o' && hdr[6] == 'o' && hdr[7] == 'v') {
            int64_t cpos = pos + (int64_t)hdr_len;
            int64_t cend = pos + (int64_t)box_sz;
            uint32_t citer;
            if (cend > fsz) cend = fsz;

            for (citer = 0u; citer < 64u && cpos + 8 <= cend; citer++) {
                uint8_t chdr[16];
                uint64_t csz;
                uint32_t chdr_len = 8u;

                if (CALL_FW(fn_lseek_t, FW_NUTTX_LSEEK)(fd, cpos, VP_SEEK_SET) < 0) break;
                if (CALL_FW(fn_read_t, FW_NUTTX_READ)(fd, chdr, 8u) < 8) break;

                csz = (uint64_t)vp_be32(chdr);
                if (csz == 1u) {
                    if (CALL_FW(fn_read_t, FW_NUTTX_READ)(fd, chdr + 8, 8u) < 8) break;
                    csz = vp_be64(chdr + 8);
                    chdr_len = 16u;
                } else if (csz == 0u) {
                    csz = (uint64_t)(cend - cpos);
                }
                if (csz < (uint64_t)chdr_len) break;

                if (chdr[4] == 'm' && chdr[5] == 'v' && chdr[6] == 'h' && chdr[7] == 'd') {
                    uint8_t body[32];
                    int rn = CALL_FW(fn_read_t, FW_NUTTX_READ)(fd, body, 32u);
                    CALL_FW(fn_close_t, FW_NUTTX_CLOSE)(fd);
                    if (rn >= 20 && body[0] == 0u) {
                        uint32_t ts = vp_be32(body + 12);
                        uint32_t dur = vp_be32(body + 16);
                        return (ts > 0u) ? (dur / ts) : 0u;
                    }
                    if (rn >= 32 && body[0] == 1u) {
                        uint32_t ts = vp_be32(body + 20);
                        uint64_t dur64 = vp_be64(body + 24);
                        if (ts == 0u) return 0u;
                        while (dur64 > 0xFFFFFFFFULL && ts > 1u) {
                            dur64 >>= 1;
                            ts >>= 1;
                        }
                        if (dur64 > 0xFFFFFFFFULL) dur64 = 0xFFFFFFFFULL;
                        return (uint32_t)dur64 / ts;
                    }
                    return 0u;
                }
                cpos += (int64_t)csz;
            }
            break;
        }
        pos += (int64_t)box_sz;
    }

    CALL_FW(fn_close_t, FW_NUTTX_CLOSE)(fd);
    return 0u;
}

/* --------------------------------------------------------------------------
 * Wakelock & local file probe helpers
 * -------------------------------------------------------------------------- */
static void vp_acquire_wakelock(void)
{
    if (!g_vp.wakelock) {
        g_vp.wakelock = CALL_FW(fn_wakelock_create_t, FW_WAKELOCK_CREATE)(
            VP_WAKELOCK_LEVEL_KEEP_ON, "vp_svc");
    }
    if (g_vp.wakelock && !g_vp.wakelock_held) {
        CALL_FW(fn_wakelock_op_t, FW_WAKELOCK_ACQUIRE)(g_vp.wakelock);
        g_vp.wakelock_held = 1u;
    }
    CALL_FW(fn_screen_turn_on_t, FW_SCREEN_TURN_ON)(
        "video_player", VP_SCREEN_SOURCE_WAKELOCK);
}

static void vp_release_wakelock(void)
{
    if (g_vp.wakelock && g_vp.wakelock_held &&
        (!g_vp.is_playing || g_vp.is_paused || g_vp.is_eof)) {
        CALL_FW(fn_wakelock_op_t, FW_WAKELOCK_RELEASE)(g_vp.wakelock);
        g_vp.wakelock_held = 0u;
    }
}

static void vp_force_release_wakelock(void)
{
    if (g_vp.wakelock && g_vp.wakelock_held) {
        CALL_FW(fn_wakelock_op_t, FW_WAKELOCK_RELEASE)(g_vp.wakelock);
        g_vp.wakelock_held = 0u;
    }
}

static int32_t probe_file_size(const char *path)
{
    int fd = CALL_FW(fn_open_t, FW_NUTTX_OPEN)(path, VP_O_RDONLY);
    int64_t sz;
    if (fd < 0) return -1;
    sz = CALL_FW(fn_lseek_t, FW_NUTTX_LSEEK)(fd, (int64_t)0, VP_SEEK_END);
    CALL_FW(fn_close_t, FW_NUTTX_CLOSE)(fd);
    return (sz > 0x7fffffffLL) ? 0x7fffffff : (int32_t)sz;
}

static void scan_local_test_file(void)
{
    uint32_t i;
    g_vp.local_path = 0;
    g_vp.local_size_bytes = -1;
    g_vp.local_dur_sec = 0u;

    for (i = 0u; i < NUM_CANDIDATES; i++) {
        int32_t sz = probe_file_size(k_video_candidates[i]);
        if (sz > 1024) {
            g_vp.local_path = k_video_candidates[i];
            g_vp.local_size_bytes = sz;
            g_vp.local_dur_sec = vp_probe_mp4_duration(k_video_candidates[i]);
            break;
        }
    }
}

/* Forward declarations */
static int32_t render_ui(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui);
static int vp_is_network_url(const char *s);

static int32_t open_video_overlay(const char *path, const char *options, const struct vp_play_cfg *cfg);
static void vp_ipc_write_status(void);
static void vp_restore_mpu_cacheable(void);
static void on_async_exit_timer(void *t);
static void on_reopen_cooldown_timer(void *t);

static void refresh_ui_now(void)
{
    if (g_vp.ui_open && g_vp.ctx && g_vp.ui_ctx) {
        (void)render_ui(g_vp.ctx, g_vp.ui_ctx);
    }
}

/* --------------------------------------------------------------------------
 * LVGL styling & playback overlay helpers
 * -------------------------------------------------------------------------- */
static void style_prop(void *obj, uint32_t prop, uint32_t val)
{
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(obj, prop, val, 0u);
}

static void *make_pill_button(void *parent, int32_t w, int32_t h,
                              uint32_t bg_rgb, const char *text,
                              void *btn_id, void *cb_fn, void **out_label)
{
    void *btn = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(parent, 0);
    void *lbl;
    if (!btn) return 0;

    CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(btn);
    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(btn, w, h);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(btn, VP_FLAG_SCROLLABLE);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(btn, VP_FLAG_CLICKABLE);
    style_prop(btn, VP_STYLE_BG_COLOR, bg_rgb);
    style_prop(btn, VP_STYLE_BG_OPA, 235u);
    style_prop(btn, VP_STYLE_RADIUS, (uint32_t)(h / 2));
    style_prop(btn, VP_STYLE_BORDER_W, 0u);
    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
        btn, cb_fn, VP_EVENT_CLICKED, btn_id);

    lbl = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(btn);
    if (lbl) {
        CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(
            lbl, (const void *)(uintptr_t)FW_STYLE_MISANS_MEDIUM_24, 255u, 0u);
        style_prop(lbl, VP_STYLE_TEXT_COLOR, 0xFFFFFFu);
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(lbl, text);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(lbl, VP_ALIGN_CENTER, 0, 0);
        if (out_label) *out_label = lbl;
    }
    return btn;
}

static int32_t g_last_stop_rc = 99;
static void *g_async_exit_timer = 0;
static void *g_reopen_timer = 0;
static uint32_t g_reopen_cooling = 0u;

static void vp_clamp_rect(int32_t *x, int32_t *y, int32_t *w, int32_t *h)
{
    int32_t rw = *w;
    int32_t rh = *h;
    int32_t rx = *x;
    int32_t ry = *y;

    if (rw <= 0) rw = VP_SCREEN_W;
    if (rh <= 0) rh = VP_SCREEN_H;
    if (rw < VP_MIN_BOX_W) rw = VP_MIN_BOX_W;
    if (rh < VP_MIN_BOX_H) rh = VP_MIN_BOX_H;
    if (rw > VP_SCREEN_W) rw = VP_SCREEN_W;
    if (rh > VP_SCREEN_H) rh = VP_SCREEN_H;

    if (rx < 0) rx = 0;
    if (ry < 0) ry = 0;
    if (rx + rw > VP_SCREEN_W) rx = VP_SCREEN_W - rw;
    if (ry + rh > VP_SCREEN_H) ry = VP_SCREEN_H - rh;

    *x = rx;
    *y = ry;
    *w = rw;
    *h = rh;
}

static uint32_t vp_get_current_pts(void)
{
    if (!g_vp.video_obj) return 0u;
    return *(const uint32_t *)((const uint8_t *)g_vp.video_obj + 0x7c);
}

static uint32_t vp_get_dptr(void)
{
    if (!g_vp.video_obj) return 0u;
    return *(const uint32_t *)((const uint8_t *)g_vp.video_obj + 0x74);
}

static int32_t vp_flush_display_vtun(void)
{
    /* Pass res=NULL, res_len=0: stock media_proxy_once (0x60d90cf8) blindly
     * calls strlcpy(res, resp_str, res_len) when res_len > 0 even if
     * resp_str is NULL (as for "flush"), causing BusFault at 0x60606308. */
    return (int32_t)CALL_FW(fn_media_graph_send_cmd_t, FW_MEDIA_GRAPH_SEND_CMD)(
        "devsink@display", "flush", "eos", 0, 0);
}

static void vp_apply_volume(uint32_t pct)
{
    const char *vstr = "0.80";
    if (pct > 100u) pct = 100u;
    g_vp.volume_pct = pct;
    if (pct == 0u)       vstr = "0.00";
    else if (pct <= 20u) vstr = "0.20";
    else if (pct <= 40u) vstr = "0.40";
    else if (pct <= 60u) vstr = "0.60";
    else if (pct <= 80u) vstr = "0.80";
    else                 vstr = "1.00";

    (void)CALL_FW(fn_media_graph_send_cmd_t, FW_MEDIA_GRAPH_SEND_CMD)(
        "VolMedia2", "volume", vstr, 0, 0);
}

static void vp_update_hud_now(void)
{
    uint32_t dptr, pts;
    if (!g_vp.video_obj) return;
    dptr = vp_get_dptr();
    pts = vp_get_current_pts();

    if (g_vp.hud_prog_fill && g_vp.active_dur_sec > 0u) {
        int32_t fw = 0;
        if (pts >= g_vp.active_dur_sec) {
            fw = VP_PROG_BAR_W;
        } else if (pts < 10000000u) {
            fw = (int32_t)((pts * (uint32_t)VP_PROG_BAR_W) / g_vp.active_dur_sec);
        } else {
            fw = VP_PROG_BAR_W;
        }
        if (fw < 6 && pts > 0u) fw = 6;
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_vp.hud_prog_fill, fw, 10);
    }

    if (g_vp.lbl_hud_top) {
        char top[64];
        uint32_t tp = 0u;
        if (!dptr) {
            tp = vp_append_str(top, tp, sizeof(top), "正在加载视频...");
        } else {
            if (g_vp.is_eof) {
                tp = vp_append_str(top, tp, sizeof(top), "已播完 ");
            } else if (g_vp.is_paused) {
                tp = vp_append_str(top, tp, sizeof(top), "暂停 ");
            } else {
                tp = vp_append_str(top, tp, sizeof(top), "播放 ");
            }
            tp = vp_append_mmss(top, tp, sizeof(top), pts);
            if (g_vp.active_dur_sec > 0u) {
                tp = vp_append_str(top, tp, sizeof(top), "/");
                tp = vp_append_mmss(top, tp, sizeof(top), g_vp.active_dur_sec);
            }
            tp = vp_append_str(top, tp, sizeof(top), " 音");
            tp = vp_append_u32(top, tp, sizeof(top), g_vp.volume_pct);
            (void)vp_append_str(top, tp, sizeof(top), "%");
        }
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_vp.lbl_hud_top, top);
    }
}

static void vp_seek_abs(int32_t target)
{
    if (!g_vp.video_obj || !g_vp.media_started) return;
    if (target < 0) target = 0;
    if (g_vp.active_dur_sec > 2u && (uint32_t)target >= g_vp.active_dur_sec) {
        target = (int32_t)(g_vp.active_dur_sec - 1u);
    }
    /* Verified at 0x60aaeb80: lvx_video_seek multiplies arg by 1000 (unit = seconds) */
    (void)CALL_FW(fn_lvx_video_u32_t, FW_LVX_VIDEO_SEEK)(g_vp.video_obj, (uint32_t)target);
    g_vp.is_eof = 0u;
    if (g_vp.is_playing && !g_vp.is_paused) {
        vp_acquire_wakelock();
    }
    g_vp.hud_idle_ticks = 0u;
    vp_update_hud_now();
}

static void vp_seek_delta(int32_t delta_sec)
{
    uint32_t cur_pts;
    if (!g_vp.video_obj || !g_vp.media_started) return;
    cur_pts = vp_get_current_pts();
    vp_seek_abs((int32_t)cur_pts + delta_sec);
}

static void vp_set_paused(uint32_t pause)
{
    if (!g_vp.video_obj) return;
    if (pause && !g_vp.is_paused) {
        if (CALL_FW(fn_lvx_video_op_t, FW_LVX_VIDEO_PAUSE)(g_vp.video_obj) == 0) {
            g_vp.is_paused = 1u;
            vp_release_wakelock();
            if (g_vp.lbl_play_pause) {
                CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_vp.lbl_play_pause, "继续");
            }
        }
    } else if (!pause && g_vp.is_paused) {
        if (CALL_FW(fn_lvx_video_op_t, FW_LVX_VIDEO_RESUME)(g_vp.video_obj) == 0) {
            g_vp.is_paused = 0u;
            g_vp.is_eof = 0u;
            vp_acquire_wakelock();
            if (g_vp.lbl_play_pause) {
                CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_vp.lbl_play_pause, "暂停");
            }
        }
    }
    vp_update_hud_now();
}

static void vp_apply_rect_live(int32_t x, int32_t y, int32_t w, int32_t h)
{
    vp_clamp_rect(&x, &y, &w, &h);
    g_vp.rect_x = x;
    g_vp.rect_y = y;
    g_vp.rect_w = w;
    g_vp.rect_h = h;
    if (g_vp.overlay) {
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_vp.overlay, w, h);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_vp.overlay, VP_ALIGN_TOP_LEFT, x, y);
    }
    if (g_vp.video_obj) {
        if (w < VP_SCREEN_W || h < VP_SCREEN_H) {
            CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_vp.video_obj, w, h);
        }
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_vp.video_obj, VP_ALIGN_CENTER, 0, 0);
    }
}

static void vp_show_toast(const char *text, uint32_t duration_ms)
{
    if (!g_vp.overlay || !text || text[0] == '\0') return;
    if (!g_vp.toast_box) {
        void *box = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(g_vp.overlay, 0);
        void *lbl;
        if (!box) return;
        CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(box);
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(box, 356, 48);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(box, VP_ALIGN_TOP_MID, 0, 26);
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(box, VP_FLAG_SCROLLABLE);
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(box, VP_FLAG_CLICKABLE);
        style_prop(box, VP_STYLE_BG_COLOR, 0x101824u);
        style_prop(box, VP_STYLE_BG_OPA, 215u);
        style_prop(box, VP_STYLE_RADIUS, 24u);
        style_prop(box, VP_STYLE_BORDER_W, 0u);
        lbl = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(box);
        if (lbl) {
            CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(
                lbl, (const void *)(uintptr_t)FW_STYLE_MISANS_MEDIUM_24, 0u, 0u);
            style_prop(lbl, VP_STYLE_TEXT_COLOR, 0xFFFFFFu);
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(lbl, VP_ALIGN_CENTER, 0, 0);
        }
        g_vp.toast_box = box;
        g_vp.lbl_toast = lbl;
    }
    if (g_vp.lbl_toast) {
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_vp.lbl_toast, text);
    }
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(g_vp.toast_box, VP_FLAG_HIDDEN);
    if (duration_ms < 400u) duration_ms = 400u;
    if (duration_ms > 8000u) duration_ms = 8000u;
    g_vp.toast_ticks = (duration_ms + 499u) / 500u;
}

static void close_video_overlay(void)
{
    uint32_t had_video = (g_vp.video_obj != 0) ? 1u : 0u;
    if (g_async_exit_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_async_exit_timer);
        g_async_exit_timer = 0;
    }
    if (g_reopen_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_reopen_timer);
        g_reopen_timer = 0;
    }
    g_reopen_cooling = 0u;
    if (g_vp.diag_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_vp.diag_timer);
        g_vp.diag_timer = 0;
    }
    if (g_vp.pump_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_vp.pump_timer);
        g_vp.pump_timer = 0;
    }
    if (g_vp.video_obj) {
        if (g_vp.media_started && !g_vp.is_paused) {
            (void)CALL_FW(fn_lvx_video_op_t, FW_LVX_VIDEO_PAUSE)(g_vp.video_obj);
            g_vp.is_paused = 1u;
        }
        if (g_vp.media_started) {
            (void)vp_flush_display_vtun();
        }
        g_last_stop_rc = CALL_FW(fn_lvx_video_op_t, FW_LVX_VIDEO_STOP)(g_vp.video_obj);
        g_vp.video_obj = 0;
    }
    if (g_vp.overlay) {
        CALL_FW(fn_lv_obj_delete_t, FW_LV_OBJ_DELETE)(g_vp.overlay);
        g_vp.overlay = 0;
    }
    g_vp.hud_top = 0;
    g_vp.hud_bottom = 0;
    g_vp.hud_prog_bg = 0;
    g_vp.hud_prog_fill = 0;
    g_vp.lbl_play_pause = 0;
    g_vp.lbl_hud_top = 0;
    g_vp.toast_box = 0;
    g_vp.lbl_toast = 0;
    g_vp.toast_ticks = 0u;
    g_vp.exiting = 0u;
    g_vp.media_started = 0u;
    g_vp.is_playing = 0u;
    g_vp.is_paused = 0u;
    g_vp.is_eof = 0u;
    g_vp.hud_visible = 0u;
    g_vp.ipc_idle_ticks = 0u;
    vp_restore_mpu_cacheable();
    if (had_video) {
        g_reopen_cooling = 1u;
        g_reopen_timer = CALL_FW(fn_lv_timer_create_t, FW_LV_TIMER_CREATE)(
            on_reopen_cooldown_timer, VP_REOPEN_COOLDOWN_MS, 0);
        if (!g_reopen_timer) {
            g_reopen_cooling = 0u;
        }
    }
    vp_log("video_player: overlay closed & Vtun_Video released");
    vp_ipc_write_status();
    refresh_ui_now();
}

static void request_graceful_exit(void)
{
    uint32_t delay_ms = 30u;

    if (!g_vp.overlay || g_vp.exiting) return;
    g_vp.exiting = 1u;

    if (g_vp.diag_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_vp.diag_timer);
        g_vp.diag_timer = 0;
    }
    if (g_vp.pump_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_vp.pump_timer);
        g_vp.pump_timer = 0;
    }
    if (g_vp.lbl_hud_top) {
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_vp.lbl_hud_top, "正在退出...");
    }

    if (g_vp.video_obj && g_vp.media_started && !g_vp.is_paused) {
        (void)CALL_FW(fn_lvx_video_op_t, FW_LVX_VIDEO_PAUSE)(g_vp.video_obj);
        g_vp.is_paused = 1u;
        delay_ms = 250u;
    }

    vp_ipc_write_status();

    if (!g_async_exit_timer) {
        g_async_exit_timer = CALL_FW(fn_lv_timer_create_t, FW_LV_TIMER_CREATE)(on_async_exit_timer, delay_ms, 0);
        if (!g_async_exit_timer) {
            close_video_overlay();
        }
    }
}

static void set_hud_visible(uint32_t show)
{
    g_vp.hud_visible = show;
    if (show) g_vp.hud_idle_ticks = 0u;
    if (g_vp.hud_top) {
        if (show) CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(g_vp.hud_top, VP_FLAG_HIDDEN);
        else      CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(g_vp.hud_top, VP_FLAG_HIDDEN);
    }
    if (g_vp.hud_bottom) {
        if (show) CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(g_vp.hud_bottom, VP_FLAG_HIDDEN);
        else      CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(g_vp.hud_bottom, VP_FLAG_HIDDEN);
    }
}

static void vp_launch_pending_play(void)
{
    struct vp_play_cfg next_cfg;
    int32_t rc;
    if (!g_vp.has_pending_play || g_vp.overlay || g_vp.exiting) return;
    (void)vp_append_str(s_next_path, 0u, sizeof(s_next_path), g_vp.pending_path);
    (void)vp_append_str(s_next_opt, 0u, sizeof(s_next_opt), g_vp.pending_opt);
    next_cfg = g_vp.pending_cfg;
    g_vp.has_pending_play = 0u;
    rc = open_video_overlay(s_next_path, s_next_opt, &next_cfg);
    if (rc != 0) {
        vp_set_msg(rc, (rc == -8) ? "mpu_map_failed" : "open_failed");
    } else {
        vp_set_msg(0, "ok");
    }
    vp_ipc_write_status();
    refresh_ui_now();
}

static void on_reopen_cooldown_timer(void *t)
{
    CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(t);
    if (g_reopen_timer == t) {
        g_reopen_timer = 0;
    }
    g_reopen_cooling = 0u;
    vp_launch_pending_play();
}

static void on_async_exit_timer(void *t)
{
    CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(t);
    if (g_async_exit_timer == t) {
        g_async_exit_timer = 0;
    }
    close_video_overlay();
    /* Wait for VP_REOPEN_COOLDOWN_MS if mediad just stopped a live video */
    if (!g_reopen_cooling) {
        vp_launch_pending_play();
    }
}

static void on_overlay_click(void *event)
{
    uint32_t code = CALL_FW(fn_lv_event_get_code_t, FW_LV_EVENT_GET_CODE)(event);
    void *ud = CALL_FW(fn_lv_event_get_user_data_t, FW_LV_EVENT_GET_USER_DATA)(event);
    if (code != VP_EVENT_CLICKED) return;
    if (g_vp.exiting) return;

    if (ud == BTN_ID_TOGGLE_HUD) {
        if (g_vp.hud_enabled) {
            set_hud_visible(g_vp.hud_visible ? 0u : 1u);
        }
        return;
    }
    if (ud == BTN_ID_SEEK_BACK) {
        vp_seek_delta(-10);
        vp_ipc_write_status();
        return;
    }
    if (ud == BTN_ID_SEEK_FWD) {
        vp_seek_delta(10);
        vp_ipc_write_status();
        return;
    }
    if (ud == BTN_ID_VOL_DOWN) {
        uint32_t v = (g_vp.volume_pct >= 20u) ? (g_vp.volume_pct - 20u) : 0u;
        vp_apply_volume(v);
        g_vp.hud_idle_ticks = 0u;
        vp_update_hud_now();
        vp_ipc_write_status();
        return;
    }
    if (ud == BTN_ID_VOL_UP) {
        uint32_t v = (g_vp.volume_pct <= 80u) ? (g_vp.volume_pct + 20u) : 100u;
        vp_apply_volume(v);
        g_vp.hud_idle_ticks = 0u;
        vp_update_hud_now();
        vp_ipc_write_status();
        return;
    }
    if (ud == BTN_ID_PLAY_PAUSE && g_vp.video_obj) {
        g_vp.hud_idle_ticks = 0u;
        vp_set_paused(g_vp.is_paused ? 0u : 1u);
        vp_ipc_write_status();
        return;
    }
    if (ud == BTN_ID_REPLAY && g_vp.video_obj) {
        g_vp.hud_idle_ticks = 0u;
        vp_seek_abs(0);
        if (g_vp.is_paused) vp_set_paused(0u);
        vp_ipc_write_status();
        return;
    }
    if (ud == BTN_ID_EXIT) {
        g_vp.has_pending_play = 0u;
        vp_set_msg(0, "user_exit");
        request_graceful_exit();
        return;
    }
}

/* --------------------------------------------------------------------------
 * Exact-slice Dynamic MPU Non-Cacheable VPU Heap (proven v1.0.7 core)
 * -------------------------------------------------------------------------- */
static uint32_t g_patch_a_status = 0u;
static void *g_vpu_buf = 0;
static void *g_vpu_heap = 0;
static void *g_orig_uncache_heap = 0;
static uint32_t g_vpu_b0 = 0u;
static uint32_t g_vpu_b1 = 0u;
static void *g_mpu_restore_timer = 0;

static uint32_t g_saved_r1_rbar = 0u;
static uint32_t g_saved_r1_rlar = 0u;
static uint32_t g_saved_r7_rbar = 0u;
static uint32_t g_saved_r7_rlar = 0u;
static uint32_t g_saved_r8_rbar = 0u;
static uint32_t g_saved_r8_rlar = 0u;

static uintptr_t vp_fw_addr(uint32_t off)
{
    volatile uint32_t hi = 0x60000000u;
    return (uintptr_t)(hi + off);
}

static uint32_t g_mpu_nc_active = 0u;

static int vp_mpu_r15_is_mapped(uint32_t b0)
{
    volatile uint32_t *mpu_rnr  = (volatile uint32_t *)(uintptr_t)0xE000ED98u;
    volatile uint32_t *mpu_rbar = (volatile uint32_t *)(uintptr_t)0xE000ED9Cu;
    volatile uint32_t *mpu_rlar = (volatile uint32_t *)(uintptr_t)0xE000EDA0u;
    uint32_t saved_rnr, rbar, rlar;
    __asm__ volatile ("cpsid i" ::: "memory");
    saved_rnr = *mpu_rnr;
    *mpu_rnr = 15u;
    rbar = *mpu_rbar;
    rlar = *mpu_rlar;
    *mpu_rnr = saved_rnr;
    __asm__ volatile ("cpsie i" ::: "memory");
    return ((rlar & 1u) != 0u && (rbar & ~31u) == b0) ? 1 : 0;
}

static int vp_map_exact_slice_noncacheable(uint32_t b0, uint32_t b1)
{
    volatile uint32_t *mpu_ctrl = (volatile uint32_t *)(uintptr_t)0xE000ED94u;
    volatile uint32_t *mpu_rnr  = (volatile uint32_t *)(uintptr_t)0xE000ED98u;
    volatile uint32_t *mpu_rbar = (volatile uint32_t *)(uintptr_t)0xE000ED9Cu;
    volatile uint32_t *mpu_rlar = (volatile uint32_t *)(uintptr_t)0xE000EDA0u;
    volatile uint32_t *dccimvac = (volatile uint32_t *)(uintptr_t)0xE000EF70u;
    uint32_t saved_ctrl, saved_rnr;
    uint32_t r1_rbar, r1_rlar, r2_rlar, r7_rbar, r7_rlar, r8_rbar, r8_rlar, r15_rlar;
    uint32_t a;

    if (g_mpu_nc_active) return 0;
    if ((b0 & 31u) != 0u || (b1 & 31u) != 0u) return -1;
    if (b0 <= (uint32_t)vp_fw_addr(0x01A60000u) || b1 >= 0x63D73000u || b1 <= b0) return -2;

    /* Clean & invalidate D-Cache for our private [b0, b1) buffer WITH IRQs ENABLED */
    __asm__ volatile ("dsb sy" ::: "memory");
    for (a = b0; a < b1; a += 32u) {
        *dccimvac = a;
    }
    __asm__ volatile ("dsb sy\n\tisb" ::: "memory");

    __asm__ volatile ("cpsid i" ::: "memory");
    saved_rnr = *mpu_rnr;
    *mpu_rnr = 1u;  r1_rbar  = *mpu_rbar; r1_rlar  = *mpu_rlar;
    *mpu_rnr = 2u;  r2_rlar  = *mpu_rlar;
    *mpu_rnr = 7u;  r7_rbar  = *mpu_rbar; r7_rlar  = *mpu_rlar;
    *mpu_rnr = 8u;  r8_rbar  = *mpu_rbar; r8_rlar  = *mpu_rlar;
    *mpu_rnr = 15u; r15_rlar = *mpu_rlar;

    /* Sanity check: R7 & R8 adjacent with identical attrs, R15 free */
    if (r7_rbar != 0x63E00007u || r8_rbar != 0x64000007u || r15_rlar != 0u) {
        *mpu_rnr = saved_rnr;
        __asm__ volatile ("cpsie i" ::: "memory");
        return -3;
    }

    g_saved_r1_rbar = r1_rbar; g_saved_r1_rlar = r1_rlar;
    g_saved_r7_rbar = r7_rbar; g_saved_r7_rlar = r7_rlar;
    g_saved_r8_rbar = r8_rbar; g_saved_r8_rlar = r8_rlar;

    saved_ctrl = *mpu_ctrl;
    *mpu_ctrl = 0u;
    __asm__ volatile ("dsb sy\n\tisb" ::: "memory");

    /* 1. Merge adjacent identical R7 + R8 into R7 */
    *mpu_rnr  = 7u;
    *mpu_rlar = r8_rlar;

    /* 2. Shrink R1 to [0x61A5F8C0 .. b0 - 1] (Write-Back Cacheable) */
    *mpu_rnr  = 1u;
    *mpu_rlar = ((b0 - 1u) & ~31u) | (r1_rlar & 0x1Fu);

    /* 3. Map ONLY our private [b0 .. b1 - 1] in R15 as Non-Cacheable */
    *mpu_rnr  = 15u;
    *mpu_rbar = b0 | 0x1Bu;
    *mpu_rlar = ((b1 - 1u) & ~31u) | (r2_rlar & 0x1Fu);

    /* 4. Keep [b1 .. 0x63D73FFF] in R8 as Write-Back Cacheable */
    *mpu_rnr  = 8u;
    *mpu_rbar = b1 | (r1_rbar & 0x1Fu);
    *mpu_rlar = r1_rlar;

    *mpu_rnr  = saved_rnr;
    *mpu_ctrl = saved_ctrl;
    g_mpu_nc_active = 1u;
    __asm__ volatile ("dsb sy\n\tisb" ::: "memory");
    __asm__ volatile ("cpsie i" ::: "memory");
    return 0;
}

static void vp_do_restore_mpu_now(void)
{
    volatile uint32_t *mpu_ctrl = (volatile uint32_t *)(uintptr_t)0xE000ED94u;
    volatile uint32_t *mpu_rnr  = (volatile uint32_t *)(uintptr_t)0xE000ED98u;
    volatile uint32_t *mpu_rbar = (volatile uint32_t *)(uintptr_t)0xE000ED9Cu;
    volatile uint32_t *mpu_rlar = (volatile uint32_t *)(uintptr_t)0xE000EDA0u;
    uint32_t saved_ctrl, saved_rnr;

    if (!g_mpu_nc_active) return;
    if (!vp_mpu_r15_is_mapped(g_vpu_b0)) {
        if (g_orig_uncache_heap) {
            *(void *volatile *)(uintptr_t)0x61be288cu = g_orig_uncache_heap;
        }
        g_mpu_nc_active = 0u;
        return;
    }

    __asm__ volatile ("cpsid i" ::: "memory");
    if (g_orig_uncache_heap) {
        *(void *volatile *)(uintptr_t)0x61be288cu = g_orig_uncache_heap;
    }

    saved_rnr = *mpu_rnr;
    saved_ctrl = *mpu_ctrl;
    *mpu_ctrl = 0u;
    __asm__ volatile ("dsb sy\n\tisb" ::: "memory");

    /* Disable R15 first so sleep-resume mpu_init() can never hit R1/R15 overlap */
    *mpu_rnr  = 15u;
    *mpu_rlar = 0u;
    *mpu_rbar = 0u;

    /* Restore R1, R7, R8 to exact boot values */
    *mpu_rnr  = 1u;
    *mpu_rbar = g_saved_r1_rbar;
    *mpu_rlar = g_saved_r1_rlar;

    *mpu_rnr  = 7u;
    *mpu_rbar = g_saved_r7_rbar;
    *mpu_rlar = g_saved_r7_rlar;

    *mpu_rnr  = 8u;
    *mpu_rbar = g_saved_r8_rbar;
    *mpu_rlar = g_saved_r8_rlar;

    *mpu_rnr  = saved_rnr;
    *mpu_ctrl = saved_ctrl;
    __asm__ volatile ("dsb sy\n\tisb" ::: "memory");

    g_mpu_nc_active = 0u;
    __asm__ volatile ("cpsie i" ::: "memory");
}

static void on_mpu_restore_timer(void *t)
{
    CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(t);
    if (g_mpu_restore_timer == t) {
        g_mpu_restore_timer = 0;
    }
    if (g_vp.overlay) {
        return;
    }
    vp_do_restore_mpu_now();
    vp_release_wakelock();
}

static void vp_restore_mpu_cacheable(void)
{
    if (!g_mpu_nc_active) {
        vp_release_wakelock();
        return;
    }
    if (g_mpu_restore_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_mpu_restore_timer);
        g_mpu_restore_timer = 0;
    }
    /* Keep wakelock held for 1500ms so mediad finishes async VPU free before MPU restore */
    g_mpu_restore_timer = CALL_FW(fn_lv_timer_create_t, FW_LV_TIMER_CREATE)(on_mpu_restore_timer, 1500u, 0);
    if (!g_mpu_restore_timer) {
        vp_do_restore_mpu_now();
        vp_release_wakelock();
    }
}

static void vp_apply_route_a_patch(void)
{
    typedef void *(*fn_malloc_t)(uint32_t);
    typedef void *(*fn_mm_init_t)(const char *, void *, uint32_t);

    if (g_mpu_restore_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_mpu_restore_timer);
        g_mpu_restore_timer = 0;
    }

    if (!g_orig_uncache_heap) {
        g_orig_uncache_heap = *(void *volatile *)(uintptr_t)0x61be288cu;
    }

    if (g_vpu_heap && g_vpu_buf) {
        if (g_mpu_nc_active && !vp_mpu_r15_is_mapped(g_vpu_b0)) {
            /* Sleep-resume mpu_init() cleared R15; force fresh Non-Cacheable remap */
            g_mpu_nc_active = 0u;
        }
        if (!g_mpu_nc_active) {
            if (vp_map_exact_slice_noncacheable(g_vpu_b0, g_vpu_b1) != 0) {
                g_patch_a_status = 998u;
                return;
            }
        }
        *(void *volatile *)(uintptr_t)0x61be288cu = g_vpu_heap;
        g_patch_a_status = g_vpu_b1 - g_vpu_b0;
        return;
    }

    {
        fn_malloc_t fw_malloc = (fn_malloc_t)vp_fw_addr(0x0060df05u);
        fn_mm_init_t fw_mm_init = (fn_mm_init_t)vp_fw_addr(0x0060cd09u);
        uint32_t sz = 5u * 1024u * 1024u;
        void *buf = fw_malloc(sz);
        if (!buf) {
            sz = 4u * 1024u * 1024u;
            buf = fw_malloc(sz);
        }
        if (!buf) {
            sz = 3u * 1024u * 1024u;
            buf = fw_malloc(sz);
        }
        if (!buf) {
            sz = 2u * 1024u * 1024u;
            buf = fw_malloc(sz);
        }
        if (buf) {
            uint32_t b0 = ((uint32_t)(uintptr_t)buf + 31u) & ~31u;
            uint32_t b1 = ((uint32_t)(uintptr_t)buf + sz) & ~31u;
            if (vp_map_exact_slice_noncacheable(b0, b1) == 0) {
                void *h = fw_mm_init("vpu5m", (void *)(uintptr_t)b0, b1 - b0);
                if (h) {
                    g_vpu_buf = buf;
                    g_vpu_b0 = b0;
                    g_vpu_b1 = b1;
                    g_vpu_heap = h;
                    *(void *volatile *)(uintptr_t)0x61be288cu = h;
                    g_patch_a_status = b1 - b0;
                    return;
                }
            }
        }
        g_patch_a_status = 999u;
    }
}

/* --------------------------------------------------------------------------
 * Video frame pump & media event callbacks
 * -------------------------------------------------------------------------- */
static void vp_pump_tick_cb(void *timer)
{
    void *fake_ev[4];
    (void)timer;
    if (!g_vp.video_obj || !g_vp.media_started || g_vp.is_paused) return;
    fake_ev[0] = 0; fake_ev[1] = 0; fake_ev[2] = 0; fake_ev[3] = g_vp.video_obj;
    CALL_FW(fn_lvx_video_frame_cb_t, FW_LVX_VIDEO_FRAME_CB)(fake_ev);
}

static void on_media_ev_1(void *ud)
{
    (void)ud;
    g_vp.media_ev_mask |= (1u << 1);
    if (g_vp.video_obj && !g_vp.media_started && !g_vp.exiting) {
        g_vp.media_started = 1u;
        g_vp.start_rc = CALL_FW(fn_lvx_video_op_t, FW_LVX_VIDEO_START)(g_vp.video_obj);
        if (g_vp.start_rc == 0) {
            vp_apply_volume(g_vp.volume_pct);
        }
    }
}
static void on_media_ev_2(void *ud) { (void)ud; g_vp.media_ev_mask |= (1u << 2); }
static void on_media_ev_3(void *ud) { (void)ud; g_vp.media_ev_mask |= (1u << 3); }
static void on_media_ev_4(void *ud) { (void)ud; g_vp.media_ev_mask |= (1u << 4); }
static void on_media_ev_6(void *ud) { (void)ud; g_vp.media_ev_mask |= (1u << 6); }

static void vp_diag_tick_cb(void *timer)
{
    uint32_t dptr;
    (void)timer;
    if (!g_vp.video_obj) return;
    g_vp.diag_ticks++;

    /* Watchdog lease check for QuickApp callers (diag_timer runs at 500ms) */
    if (g_vp.ipc_ttl_sec > 0u && !g_vp.exiting) {
        g_vp.ipc_idle_ticks++;
        if (g_vp.ipc_idle_ticks >= g_vp.ipc_ttl_sec * 2u) {
            vp_set_msg(0, "ttl_timeout");
            request_graceful_exit();
            return;
        }
    }

    /* Handle EOF when non-looping */
    if ((g_vp.media_ev_mask & (1u << 4)) != 0u && !g_vp.loop_enabled && !g_vp.is_eof) {
        g_vp.is_eof = 1u;
        vp_release_wakelock();
        vp_update_hud_now();
        vp_ipc_write_status();
    }

    if (g_vp.media_started && !g_vp.is_paused && !g_vp.is_eof) {
        void *fake_ev[4] = {0, 0, 0, g_vp.video_obj};
        CALL_FW(fn_lvx_video_frame_cb_t, FW_LVX_VIDEO_FRAME_CB)(fake_ev);
        dptr = vp_get_dptr();
        if (dptr && !g_vp.pump_timer) {
            g_vp.pump_timer = CALL_FW(fn_lv_timer_create_t, FW_LV_TIMER_CREATE)(vp_pump_tick_cb, 33u, 0);
        }
    }

    dptr = vp_get_dptr();
    if (g_vp.toast_box && g_vp.toast_ticks > 0u) {
        g_vp.toast_ticks--;
        if (g_vp.toast_ticks == 0u) {
            CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(g_vp.toast_box, VP_FLAG_HIDDEN);
        }
    }
    if (dptr && g_vp.hud_enabled && g_vp.hud_visible && !g_vp.is_paused && !g_vp.is_eof) {
        g_vp.hud_idle_ticks++;
        if (g_vp.hud_idle_ticks >= 8u) {
            set_hud_visible(0u);
        }
    }

    vp_update_hud_now();
    /* Push fresh playback position to caller's vp_status.json every 500ms */
    vp_ipc_write_status();
}

static int32_t open_video_overlay(const char *path, const char *options, const struct vp_play_cfg *cfg)
{
    void *top_layer;
    void *overlay;
    void *vid;
    void *src_ctx;
    int32_t rx, ry, rw, rh;
    uint32_t is_fullscreen;

    if (!path || path[0] == '\0' || !cfg) return -1;
    if (g_vp.exiting) return -2;
    if (!vp_is_network_url(path) && probe_file_size(path) < 64) return -3;
    if (g_vp.overlay) close_video_overlay();

    rx = cfg->x;
    ry = cfg->y;
    rw = cfg->w;
    rh = cfg->h;
    vp_clamp_rect(&rx, &ry, &rw, &rh);
    is_fullscreen = (rx == 0 && ry == 0 && rw == VP_SCREEN_W && rh == VP_SCREEN_H) ? 1u : 0u;

    g_vp.exiting = 0u;
    g_vp.is_eof = 0u;
    g_vp.rect_x = rx;
    g_vp.rect_y = ry;
    g_vp.rect_w = rw;
    g_vp.rect_h = rh;
    g_vp.hud_enabled = cfg->hud_enabled ? 1u : 0u;
    g_vp.loop_enabled = cfg->loop_enabled ? 1u : 0u;
    g_vp.touch_pass = (!g_vp.hud_enabled && cfg->touch_pass) ? 1u : 0u;
    g_vp.volume_pct = (cfg->volume_pct <= 100u) ? cfg->volume_pct : 80u;
    g_vp.ipc_ttl_sec = (cfg->ttl_sec <= 300u) ? cfg->ttl_sec : 300u;
    g_vp.ipc_idle_ticks = 0u;

    if (path != g_vp.active_path_buf) {
        (void)vp_append_str(g_vp.active_path_buf, 0u, sizeof(g_vp.active_path_buf), path);
    }
    if (options != g_vp.active_opt_buf) {
        (void)vp_append_str(g_vp.active_opt_buf, 0u, sizeof(g_vp.active_opt_buf), options ? options : "");
    }
    g_vp.active_dur_sec = vp_is_network_url(g_vp.active_path_buf)
                              ? cfg->duration_sec
                              : vp_probe_mp4_duration(g_vp.active_path_buf);
    if (g_vp.active_dur_sec == 0u && cfg->duration_sec > 0u) {
        g_vp.active_dur_sec = cfg->duration_sec;
    }

    top_layer = CALL_FW(fn_lv_layer_top_t, FW_LV_LAYER_TOP)(0);
    if (!top_layer) return -4;

    overlay = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(top_layer, 0);
    if (!overlay) return -5;
    CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(overlay);
    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(overlay, rw, rh);
    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(overlay, VP_ALIGN_TOP_LEFT, rx, ry);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(overlay, VP_FLAG_SCROLLABLE);
    if (g_vp.touch_pass) {
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(overlay, VP_FLAG_CLICKABLE);
    } else {
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(overlay, VP_FLAG_CLICKABLE);
        CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            overlay, (void *)(uintptr_t)on_overlay_click, VP_EVENT_CLICKED, BTN_ID_TOGGLE_HUD);
    }
    style_prop(overlay, VP_STYLE_BG_COLOR, 0x000000u);
    style_prop(overlay, VP_STYLE_BG_OPA, 255u);
    style_prop(overlay, VP_STYLE_RADIUS, 0u);
    g_vp.overlay = overlay;

    vid = CALL_FW(fn_lvx_video_create_t, FW_LVX_VIDEO_CREATE)(overlay);
    if (!vid) {
        close_video_overlay();
        return -6;
    }
    if (g_vp.touch_pass) {
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(vid, VP_FLAG_CLICKABLE);
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(vid, VP_FLAG_SCROLLABLE);
    }
    g_vp.video_obj = vid;

    /* Best-effort dynamic Non-Cacheable VPU heap: if 2..5MB alloc or MPU slice
     * check fails, gracefully fall back to stock g_orig_uncache_heap instead of
     * aborting playback (small <=480x480 streams still play on stock heap). */
    vp_apply_route_a_patch();
    if (g_vp.active_opt_buf[0] != '\0') {
        src_ctx = CALL_FW(fn_lvx_video_set_src_opt_t, FW_LVX_VIDEO_SET_SRC_OPT)(
            vid, g_vp.active_path_buf, g_vp.active_opt_buf);
    } else {
        src_ctx = CALL_FW(fn_lvx_video_set_src_t, FW_LVX_VIDEO_SET_SRC)(vid, g_vp.active_path_buf);
    }
    if (!src_ctx) {
        close_video_overlay();
        return -7;
    }

    g_vp.media_ev_mask = 0u;
    g_vp.media_started = 0u;
    g_vp.start_rc = 99;
    g_vp.diag_ticks = 0u;
    g_vp.hud_idle_ticks = 0u;
    (void)CALL_FW(fn_lvx_video_set_cb_t, FW_LVX_VIDEO_SET_EVENT_CB)(vid, 1u, vid, on_media_ev_1);
    (void)CALL_FW(fn_lvx_video_set_cb_t, FW_LVX_VIDEO_SET_EVENT_CB)(vid, 2u, vid, on_media_ev_2);
    (void)CALL_FW(fn_lvx_video_set_cb_t, FW_LVX_VIDEO_SET_EVENT_CB)(vid, 3u, vid, on_media_ev_3);
    (void)CALL_FW(fn_lvx_video_set_cb_t, FW_LVX_VIDEO_SET_EVENT_CB)(vid, 4u, vid, on_media_ev_4);
    (void)CALL_FW(fn_lvx_video_set_cb_t, FW_LVX_VIDEO_SET_EVENT_CB)(vid, 6u, vid, on_media_ev_6);

    (void)CALL_FW(fn_lvx_video_i32_t, FW_LVX_VIDEO_SET_LOOP)(vid, g_vp.loop_enabled ? -1 : 0);
    if (!is_fullscreen) {
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(vid, rw, rh);
    }
    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(vid, VP_ALIGN_CENTER, 0, 0);
    if (g_vp.touch_pass) {
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(vid, VP_FLAG_CLICKABLE);
    } else {
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(vid, VP_FLAG_CLICKABLE);
        CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            vid, (void *)(uintptr_t)on_overlay_click, VP_EVENT_CLICKED, BTN_ID_TOGGLE_HUD);
    }

    /* Optional built-in HUD (only when requested and box is wide/tall enough) */
    if (g_vp.hud_enabled && rw >= 400 && rh >= 260) {
        g_vp.hud_top = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(overlay, 0);
        if (g_vp.hud_top) {
            void *lbl;
            CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(g_vp.hud_top);
            CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_vp.hud_top, 384, 44);
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_vp.hud_top, VP_ALIGN_TOP_MID, 0, 14);
            style_prop(g_vp.hud_top, VP_STYLE_BG_COLOR, 0x141820u);
            style_prop(g_vp.hud_top, VP_STYLE_BG_OPA, 185u);
            style_prop(g_vp.hud_top, VP_STYLE_RADIUS, 22u);

            lbl = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(g_vp.hud_top);
            if (lbl) {
                CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(
                    lbl, (const void *)(uintptr_t)FW_STYLE_MISANS_MEDIUM_24, 255u, 0u);
                style_prop(lbl, VP_STYLE_TEXT_COLOR, 0xFFFFFFu);
                CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(lbl, "正在加载视频...");
                CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(lbl, VP_ALIGN_CENTER, 0, 0);
                g_vp.lbl_hud_top = lbl;
            }
        }

        g_vp.hud_bottom = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(overlay, 0);
        if (g_vp.hud_bottom) {
            void *b_sb, *b_vd, *b_vu, *b_sf;
            void *b_pp, *b_rp, *b_ex;
            CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(g_vp.hud_bottom);
            CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_vp.hud_bottom, 396, 160);
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_vp.hud_bottom, VP_ALIGN_BOTTOM_MID, 0, -16);
            CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(g_vp.hud_bottom, VP_FLAG_SCROLLABLE);
            style_prop(g_vp.hud_bottom, VP_STYLE_BG_COLOR, 0x10141Au);
            style_prop(g_vp.hud_bottom, VP_STYLE_BG_OPA, 195u);
            style_prop(g_vp.hud_bottom, VP_STYLE_RADIUS, 28u);

            g_vp.hud_prog_bg = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(g_vp.hud_bottom, 0);
            if (g_vp.hud_prog_bg) {
                CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(g_vp.hud_prog_bg);
                CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_vp.hud_prog_bg, VP_PROG_BAR_W, 10);
                CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_vp.hud_prog_bg, VP_ALIGN_TOP_MID, 0, 12);
                CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(g_vp.hud_prog_bg, VP_FLAG_SCROLLABLE);
                style_prop(g_vp.hud_prog_bg, VP_STYLE_BG_COLOR, 0x2A323Du);
                style_prop(g_vp.hud_prog_bg, VP_STYLE_BG_OPA, 220u);
                style_prop(g_vp.hud_prog_bg, VP_STYLE_RADIUS, 5u);

                g_vp.hud_prog_fill = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(g_vp.hud_prog_bg, 0);
                if (g_vp.hud_prog_fill) {
                    CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(g_vp.hud_prog_fill);
                    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_vp.hud_prog_fill, 0, 10);
                    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_vp.hud_prog_fill, VP_ALIGN_LEFT_MID, 0, 0);
                    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(g_vp.hud_prog_fill, VP_FLAG_SCROLLABLE);
                    style_prop(g_vp.hud_prog_fill, VP_STYLE_BG_COLOR, 0x29B6F6u);
                    style_prop(g_vp.hud_prog_fill, VP_STYLE_BG_OPA, 255u);
                    style_prop(g_vp.hud_prog_fill, VP_STYLE_RADIUS, 5u);
                }
            }

            b_sb = make_pill_button(g_vp.hud_bottom, 84, 52, 0x37474Fu, "-10s",
                                    BTN_ID_SEEK_BACK, (void *)(uintptr_t)on_overlay_click, 0);
            if (b_sb) CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(b_sb, VP_ALIGN_TOP_LEFT, 15, 32);

            b_vd = make_pill_button(g_vp.hud_bottom, 84, 52, 0x455A64u, "音-",
                                    BTN_ID_VOL_DOWN, (void *)(uintptr_t)on_overlay_click, 0);
            if (b_vd) CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(b_vd, VP_ALIGN_TOP_LEFT, 109, 32);

            b_vu = make_pill_button(g_vp.hud_bottom, 84, 52, 0x455A64u, "音+",
                                    BTN_ID_VOL_UP, (void *)(uintptr_t)on_overlay_click, 0);
            if (b_vu) CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(b_vu, VP_ALIGN_TOP_LEFT, 203, 32);

            b_sf = make_pill_button(g_vp.hud_bottom, 84, 52, 0x37474Fu, "+10s",
                                    BTN_ID_SEEK_FWD, (void *)(uintptr_t)on_overlay_click, 0);
            if (b_sf) CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(b_sf, VP_ALIGN_TOP_LEFT, 297, 32);

            b_pp = make_pill_button(g_vp.hud_bottom, 114, 54, 0x1E88E5u, "暂停",
                                    BTN_ID_PLAY_PAUSE, (void *)(uintptr_t)on_overlay_click,
                                    &g_vp.lbl_play_pause);
            if (b_pp) CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(b_pp, VP_ALIGN_BOTTOM_LEFT, 12, -12);

            b_rp = make_pill_button(g_vp.hud_bottom, 114, 54, 0x37474Fu, "重播",
                                    BTN_ID_REPLAY, (void *)(uintptr_t)on_overlay_click, 0);
            if (b_rp) CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(b_rp, VP_ALIGN_BOTTOM_MID, 0, -12);

            b_ex = make_pill_button(g_vp.hud_bottom, 114, 54, 0xD32F2Fu, "退出",
                                    BTN_ID_EXIT, (void *)(uintptr_t)on_overlay_click, 0);
            if (b_ex) CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(b_ex, VP_ALIGN_BOTTOM_RIGHT, -12, -12);
        }
        g_vp.hud_visible = 1u;
    } else {
        g_vp.hud_visible = 0u;
    }

    g_vp.is_playing = 1u;
    g_vp.is_paused = 0u;
    vp_acquire_wakelock();
    g_vp.diag_timer = CALL_FW(fn_lv_timer_create_t, FW_LV_TIMER_CREATE)(vp_diag_tick_cb, 500u, 0);
    return 0;
}

/* --------------------------------------------------------------------------
 * QuickApp File IPC: zero-libc flat JSON parser & atomic status writer
 * -------------------------------------------------------------------------- */
static const char *vp_json_find_value(const char *json, const char *key)
{
    uint32_t klen = vp_strlen(key);
    uint32_t i = 0u;
    if (!json || !key || klen == 0u) return 0;

    while (json[i] != '\0') {
        if (json[i] == '"') {
            uint32_t start = i + 1u;
            uint32_t j = start;
            while (json[j] != '\0' && json[j] != '"') {
                if (json[j] == '\\' && json[j + 1u] != '\0') j += 2u;
                else j++;
            }
            if (json[j] == '"') {
                uint32_t len = j - start;
                if (len == klen) {
                    uint32_t k;
                    int match = 1;
                    for (k = 0u; k < klen; k++) {
                        if (json[start + k] != key[k]) {
                            match = 0;
                            break;
                        }
                    }
                    if (match) {
                        uint32_t p = j + 1u;
                        while (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n') p++;
                        if (json[p] == ':') {
                            p++;
                            while (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n') p++;
                            return &json[p];
                        }
                    }
                }
                i = j + 1u;
                continue;
            }
            break;
        }
        i++;
    }
    return 0;
}

static int vp_json_get_str_ex(const char *json, const char *key,
                              char *out, uint32_t cap, int *truncated)
{
    const char *p = vp_json_find_value(json, key);
    uint32_t pos = 0u;
    int trunc = 0;
    if (truncated) *truncated = 0;
    if (!p || *p != '"' || !out || cap == 0u) return 0;
    p++;
    while (*p != '\0' && *p != '"') {
        char c;
        if (*p == '\\' && p[1] != '\0') {
            p++;
            if (*p == 'r')      c = '\r';
            else if (*p == 'n') c = '\n';
            else if (*p == 't') c = '\t';
            else                c = *p;
            p++;
        } else {
            c = *p++;
        }
        if (pos + 1u < cap) {
            out[pos++] = c;
        } else {
            trunc = 1;
        }
    }
    out[pos] = '\0';
    if (truncated) *truncated = trunc;
    return (*p == '"') ? 1 : 0;
}

static int vp_json_get_str(const char *json, const char *key, char *out, uint32_t cap)
{
    return vp_json_get_str_ex(json, key, out, cap, 0);
}

static int vp_json_get_i32(const char *json, const char *key, int32_t *out)
{
    const char *p = vp_json_find_value(json, key);
    int neg = 0;
    uint32_t val = 0u;
    int digits = 0;
    if (!p || !out) return 0;
    if (*p == 't' && vp_starts_with(p, "true"))  { *out = 1; return 1; }
    if (*p == 'f' && vp_starts_with(p, "false")) { *out = 0; return 1; }
    if (*p == '-') { neg = 1; p++; }
    while (*p >= '0' && *p <= '9') {
        val = val * 10u + (uint32_t)(*p - '0');
        p++;
        digits = 1;
    }
    if (!digits) return 0;
    *out = neg ? -(int32_t)val : (int32_t)val;
    return 1;
}

static int vp_is_network_url(const char *s)
{
    if (!s) return 0;
    return vp_starts_with(s, "http://") ||
           vp_starts_with(s, "https://") ||
           vp_starts_with(s, "rtsp://") ||
           vp_starts_with(s, "rtmp://");
}

/* Append key=val pair into an FFmpeg av_dict_parse_string("=", ":") buffer.
 * Escapes \, ', :, =, space, \t, \r, \n so av_get_token preserves URLs
 * (https://...) and trailing CRLF in HTTP headers verbatim. Atomic: rolls
 * back to saved offset if the pair would overflow cap. */
static uint32_t vp_append_avopt_kv(char *dst, uint32_t pos, uint32_t cap,
                                   const char *key, const char *val, int *overflow)
{
    uint32_t saved = pos;
    uint32_t i = 0u;
    if (!dst || cap == 0u || !key || !val || val[0] == '\0') return pos;
    if (pos > 0u) {
        if (pos + 1u >= cap) goto fail;
        dst[pos++] = ':';
    }
    while (key[i] != '\0') {
        if (pos + 1u >= cap) goto fail;
        dst[pos++] = key[i++];
    }
    if (pos + 1u >= cap) goto fail;
    dst[pos++] = '=';
    for (i = 0u; val[i] != '\0'; i++) {
        char c = val[i];
        int need_esc = (c == '\\' || c == '\'' || c == ':' || c == '=' ||
                        c == ' '  || c == '\t' || c == '\r' || c == '\n');
        if (need_esc) {
            if (pos + 2u >= cap) goto fail;
            dst[pos++] = '\\';
            dst[pos++] = c;
        } else {
            if (pos + 1u >= cap) goto fail;
            dst[pos++] = c;
        }
    }
    dst[pos] = '\0';
    return pos;
fail:
    dst[saved < cap ? saved : (cap - 1u)] = '\0';
    if (overflow) *overflow = 1;
    return saved;
}

static int vp_is_http_url(const char *s)
{
    if (!s) return 0;
    return vp_starts_with(s, "http://") || vp_starts_with(s, "https://");
}

/* Build FFmpeg movie_async set_options string into s_tmp_opt (.bss).
 * Returns 0 on success, -14 if any option field or combined string overflows. */
static int32_t vp_build_av_options(const char *json, const char *url,
                                   char *out, uint32_t cap)
{
    uint32_t pos = 0u;
    uint32_t hpos = 0u;
    int trunc = 0;
    int overflow = 0;
    int is_net = vp_is_network_url(url);
    int32_t reconnect_en = vp_is_http_url(url) ? 1 : 0;
    int32_t v;
    char num_buf[16];

    if (!out || cap == 0u) return -14;
    out[0] = '\0';

    if (is_net) {
        /* Cap FFmpeg avformat_open_input probe buffer on o65m: default probesize=5MB
         * triggers mm_malloc(5,032,768) OOM panic in mediad's movie_async@Video0 when
         * vpu5m + foreground QuickApp are active. */
        pos = vp_append_avopt_kv(out, pos, cap, "probesize", "262144", &overflow);
        pos = vp_append_avopt_kv(out, pos, cap, "analyzeduration", "1000000", &overflow);

        if (vp_json_get_i32(json, "reconnect", &v)) {
            reconnect_en = (v != 0) ? 1 : 0;
        }
        if (reconnect_en && vp_is_http_url(url)) {
            pos = vp_append_avopt_kv(out, pos, cap, "reconnect", "1", &overflow);
            pos = vp_append_avopt_kv(out, pos, cap, "reconnect_streamed", "1", &overflow);
            pos = vp_append_avopt_kv(out, pos, cap, "reconnect_delay_max", "3", &overflow);
            pos = vp_append_avopt_kv(out, pos, cap, "rw_timeout", "5000000", &overflow);
            pos = vp_append_avopt_kv(out, pos, cap, "recv_buffer_size", "32768", &overflow);
        }

        if (vp_json_get_str_ex(json, "referer", s_hdr_scratch, sizeof(s_hdr_scratch), &trunc)) {
            if (trunc) return -14;
            if (s_hdr_scratch[0] != '\0') {
                pos = vp_append_avopt_kv(out, pos, cap, "referer", s_hdr_scratch, &overflow);
            }
        }
        if (vp_json_get_str_ex(json, "user_agent", s_hdr_scratch, sizeof(s_hdr_scratch), &trunc)) {
            if (trunc) return -14;
            if (s_hdr_scratch[0] != '\0') {
                pos = vp_append_avopt_kv(out, pos, cap, "user_agent", s_hdr_scratch, &overflow);
            }
        }

        s_hdr_merge[0] = '\0';
        if (vp_json_get_str_ex(json, "headers", s_hdr_scratch, sizeof(s_hdr_scratch), &trunc)) {
            if (trunc) return -14;
            if (s_hdr_scratch[0] != '\0') {
                uint32_t slen = vp_strlen(s_hdr_scratch);
                if (hpos + slen + 3u >= sizeof(s_hdr_merge)) return -14;
                hpos = vp_append_str(s_hdr_merge, hpos, sizeof(s_hdr_merge), s_hdr_scratch);
                if (hpos < 2u || s_hdr_merge[hpos - 2u] != '\r' || s_hdr_merge[hpos - 1u] != '\n') {
                    if (hpos >= 1u && s_hdr_merge[hpos - 1u] == '\n') hpos--;
                    hpos = vp_append_str(s_hdr_merge, hpos, sizeof(s_hdr_merge), "\r\n");
                }
            }
        }
        if (vp_json_get_str_ex(json, "cookie", s_hdr_scratch, sizeof(s_hdr_scratch), &trunc)) {
            if (trunc) return -14;
            if (s_hdr_scratch[0] != '\0') {
                uint32_t slen = vp_strlen(s_hdr_scratch);
                int has_prefix = vp_starts_with(s_hdr_scratch, "Cookie:") ||
                                 vp_starts_with(s_hdr_scratch, "cookie:");
                uint32_t need = slen + (has_prefix ? 3u : 11u);
                if (hpos + need >= sizeof(s_hdr_merge)) return -14;
                if (!has_prefix) {
                    hpos = vp_append_str(s_hdr_merge, hpos, sizeof(s_hdr_merge), "Cookie: ");
                }
                hpos = vp_append_str(s_hdr_merge, hpos, sizeof(s_hdr_merge), s_hdr_scratch);
                if (hpos < 2u || s_hdr_merge[hpos - 2u] != '\r' || s_hdr_merge[hpos - 1u] != '\n') {
                    hpos = vp_append_str(s_hdr_merge, hpos, sizeof(s_hdr_merge), "\r\n");
                }
            }
        }
        if (hpos > 0u) {
            pos = vp_append_avopt_kv(out, pos, cap, "headers", s_hdr_merge, &overflow);
        }
    }

    /* Hantro PP hardware decoder options (h264_mcvdec AVOptions at 0x617e2610):
     * valid for BOTH local files and network streams. Setting output_width/output_height
     * overrides the firmware default 480x480 and allows pure hardware downscaling
     * (e.g. 640x360 -> 432x240) without hitting PPCheckConfig mixed-scaling rejection. */
    if (vp_json_get_i32(json, "output_width", &v) && v >= 32 && v <= 640) {
        (void)vp_append_u32(num_buf, 0u, sizeof(num_buf), (uint32_t)v);
        pos = vp_append_avopt_kv(out, pos, cap, "output_width", num_buf, &overflow);
    }
    if (vp_json_get_i32(json, "output_height", &v) && v >= 32 && v <= 480) {
        (void)vp_append_u32(num_buf, 0u, sizeof(num_buf), (uint32_t)v);
        pos = vp_append_avopt_kv(out, pos, cap, "output_height", num_buf, &overflow);
    }
    if (vp_json_get_i32(json, "ext_buffer_num", &v) && v >= 0 && v <= 16) {
        (void)vp_append_u32(num_buf, 0u, sizeof(num_buf), (uint32_t)v);
        pos = vp_append_avopt_kv(out, pos, cap, "ext_buffer_num", num_buf, &overflow);
    }

    if (vp_json_get_str_ex(json, "options", s_hdr_scratch, sizeof(s_hdr_scratch), &trunc)) {
        if (trunc) return -14;
        if (s_hdr_scratch[0] != '\0') {
            uint32_t slen = vp_strlen(s_hdr_scratch);
            uint32_t need = slen + ((pos > 0u) ? 2u : 1u);
            if (pos + need > cap) return -14;
            if (pos > 0u) out[pos++] = ':';
            pos = vp_append_str(out, pos, cap, s_hdr_scratch);
        }
    }

    return overflow ? -14 : 0;
}

static int vp_has_dotdot(const char *s)
{
    uint32_t i = 0u;
    if (!s) return 1;
    while (s[i] != '\0') {
        if (s[i] == '.' && s[i + 1u] == '.') return 1;
        i++;
    }
    return 0;
}

static int vp_resolve_path(const char *raw_path, const char *pkg, uint32_t is_global,
                           char *out, uint32_t cap)
{
    uint32_t pos = 0u;
    if (!raw_path || raw_path[0] == '\0' || !out || cap == 0u) return 0;
    if (vp_is_network_url(raw_path)) {
        (void)vp_append_str(out, 0u, cap, raw_path);
        return 1;
    }
    if (vp_has_dotdot(raw_path)) return 0;

    if (vp_starts_with(raw_path, "internal://files/")) {
        if (is_global || !pkg || pkg[0] == '\0') return 0;
        pos = vp_append_str(out, pos, cap, VP_QA_FILES_ROOT "/");
        pos = vp_append_str(out, pos, cap, pkg);
        pos = vp_append_str(out, pos, cap, "/");
        (void)vp_append_str(out, pos, cap, raw_path + 17u);
        return 1;
    }
    if (vp_starts_with(raw_path, "internal://cache/")) {
        if (is_global || !pkg || pkg[0] == '\0') return 0;
        pos = vp_append_str(out, pos, cap, VP_QA_CACHE_ROOT "/");
        pos = vp_append_str(out, pos, cap, pkg);
        pos = vp_append_str(out, pos, cap, "/");
        (void)vp_append_str(out, pos, cap, raw_path + 17u);
        return 1;
    }
    if (raw_path[0] == '/') {
        (void)vp_append_str(out, 0u, cap, raw_path);
        return 1;
    }
    return 0;
}

static const char *vp_state_str(void)
{
    if (g_vp.exiting) return "exiting";
    if (g_reopen_cooling && g_vp.has_pending_play) return "loading";
    if (!g_vp.overlay || !g_vp.is_playing) {
        return (g_vp.last_err != 0) ? "error" : "idle";
    }
    if (g_vp.is_eof) return "eof";
    if (g_vp.is_paused) return "paused";
    if (!vp_get_dptr()) return "loading";
    return "playing";
}

static void vp_ipc_write_status(void)
{
    uint32_t pos = 0u;
    int fd;

    if (!g_vp.ipc_has_caller || g_vp.ipc_dir[0] == '\0') return;

    pos = vp_append_str(s_status_buf, pos, sizeof(s_status_buf), "{\"service\":\"video_player\",\"version\":\"" VP_MODULE_VERSION "\"");
    pos = vp_append_str(s_status_buf, pos, sizeof(s_status_buf), ",\"seq\":");
    pos = vp_append_u32(s_status_buf, pos, sizeof(s_status_buf), g_vp.ipc_last_seq);
    pos = vp_append_str(s_status_buf, pos, sizeof(s_status_buf), ",\"state\":\"");
    pos = vp_append_str(s_status_buf, pos, sizeof(s_status_buf), vp_state_str());
    pos = vp_append_str(s_status_buf, pos, sizeof(s_status_buf), "\",\"pos\":");
    pos = vp_append_u32(s_status_buf, pos, sizeof(s_status_buf), vp_get_current_pts());
    pos = vp_append_str(s_status_buf, pos, sizeof(s_status_buf), ",\"dur\":");
    pos = vp_append_u32(s_status_buf, pos, sizeof(s_status_buf), g_vp.active_dur_sec);
    pos = vp_append_str(s_status_buf, pos, sizeof(s_status_buf), ",\"vol\":");
    pos = vp_append_u32(s_status_buf, pos, sizeof(s_status_buf), g_vp.volume_pct);
    pos = vp_append_str(s_status_buf, pos, sizeof(s_status_buf), ",\"loop\":");
    pos = vp_append_u32(s_status_buf, pos, sizeof(s_status_buf), g_vp.loop_enabled);
    pos = vp_append_str(s_status_buf, pos, sizeof(s_status_buf), ",\"x\":");
    pos = vp_append_i32(s_status_buf, pos, sizeof(s_status_buf), g_vp.rect_x);
    pos = vp_append_str(s_status_buf, pos, sizeof(s_status_buf), ",\"y\":");
    pos = vp_append_i32(s_status_buf, pos, sizeof(s_status_buf), g_vp.rect_y);
    pos = vp_append_str(s_status_buf, pos, sizeof(s_status_buf), ",\"w\":");
    pos = vp_append_i32(s_status_buf, pos, sizeof(s_status_buf), g_vp.rect_w);
    pos = vp_append_str(s_status_buf, pos, sizeof(s_status_buf), ",\"h\":");
    pos = vp_append_i32(s_status_buf, pos, sizeof(s_status_buf), g_vp.rect_h);
    pos = vp_append_str(s_status_buf, pos, sizeof(s_status_buf), ",\"err\":");
    pos = vp_append_i32(s_status_buf, pos, sizeof(s_status_buf), g_vp.last_err);
    pos = vp_append_str(s_status_buf, pos, sizeof(s_status_buf), ",\"msg\":\"");
    pos = vp_append_json_escaped(s_status_buf, pos, sizeof(s_status_buf), g_vp.last_msg);
    pos = vp_append_str(s_status_buf, pos, sizeof(s_status_buf), "\"}");

    {
        uint32_t tp = 0u;
        tp = vp_append_str(s_status_tmp_path, tp, sizeof(s_status_tmp_path), g_vp.ipc_dir);
        (void)vp_append_str(s_status_tmp_path, tp, sizeof(s_status_tmp_path), "/" VP_STATUS_TMP_NAME);
    }
    {
        uint32_t dp = 0u;
        dp = vp_append_str(s_status_dst_path, dp, sizeof(s_status_dst_path), g_vp.ipc_dir);
        (void)vp_append_str(s_status_dst_path, dp, sizeof(s_status_dst_path), "/" VP_STATUS_FILENAME);
    }

    fd = CALL_FW(fn_open_t, FW_NUTTX_OPEN)(s_status_tmp_path, VP_O_WRONLY | VP_O_CREAT | VP_O_TRUNC, 0666);
    if (fd >= 0) {
        (void)CALL_FW(fn_write_t, FW_NUTTX_WRITE)(fd, s_status_buf, pos);
        CALL_FW(fn_close_t, FW_NUTTX_CLOSE)(fd);
        (void)CALL_FW(fn_rename_t, FW_NUTTX_RENAME)(s_status_tmp_path, s_status_dst_path);
    }
}

static void vp_ipc_dispatch(const char *json, const char *dir_path,
                            const char *pkg_name, uint32_t is_global)
{
    char cmd[24];
    int32_t seq_i32 = 0;

    if (!vp_json_get_str(json, "cmd", cmd, sizeof(cmd))) {
        return;
    }

    /* Bind active caller */
    g_vp.ipc_has_caller = 1u;
    g_vp.ipc_is_global = is_global;
    (void)vp_append_str(g_vp.ipc_dir, 0u, sizeof(g_vp.ipc_dir), dir_path);
    (void)vp_append_str(g_vp.ipc_pkg, 0u, sizeof(g_vp.ipc_pkg),
                        is_global ? "global" : (pkg_name ? pkg_name : "unknown"));
    if (vp_json_get_i32(json, "seq", &seq_i32) && seq_i32 >= 0) {
        g_vp.ipc_last_seq = (uint32_t)seq_i32;
    }
    g_vp.ipc_cmd_count++;
    g_vp.ipc_idle_ticks = 0u;

    if (vp_streq(cmd, "ping")) {
        vp_set_msg(0, "pong");
        vp_ipc_write_status();
        return;
    }

    if (vp_streq(cmd, "play")) {
        struct vp_play_cfg cfg;
        int32_t v;
        int path_trunc = 0;

        if (!vp_json_get_str_ex(json, "path", s_raw_path, sizeof(s_raw_path), &path_trunc)) {
            vp_set_msg(-10, "missing_path");
            vp_ipc_write_status();
            return;
        }
        if (path_trunc) {
            vp_set_msg(-13, "path_too_long");
            vp_ipc_write_status();
            return;
        }
        if (!vp_resolve_path(s_raw_path, pkg_name, is_global, s_full_path, sizeof(s_full_path))) {
            vp_set_msg(-11, "invalid_path");
            vp_ipc_write_status();
            return;
        }
        if (!vp_is_network_url(s_full_path) && probe_file_size(s_full_path) < 64) {
            vp_set_msg(-12, "file_not_found");
            vp_ipc_write_status();
            return;
        }
        if (vp_build_av_options(json, s_full_path, s_tmp_opt, sizeof(s_tmp_opt)) != 0) {
            vp_set_msg(-14, "opt_too_long");
            vp_ipc_write_status();
            return;
        }

        cfg.x = 0;
        cfg.y = 0;
        cfg.w = VP_SCREEN_W;
        cfg.h = VP_SCREEN_H;
        if (vp_json_get_i32(json, "x", &v)) cfg.x = v;
        if (vp_json_get_i32(json, "y", &v)) cfg.y = v;
        if (vp_json_get_i32(json, "w", &v)) cfg.w = v;
        if (vp_json_get_i32(json, "h", &v)) cfg.h = v;
        vp_clamp_rect(&cfg.x, &cfg.y, &cfg.w, &cfg.h);

        /* Default HUD ON for fullscreen, OFF for embedded box */
        cfg.hud_enabled = (cfg.w == VP_SCREEN_W && cfg.h == VP_SCREEN_H) ? 1u : 0u;
        if (vp_json_get_i32(json, "hud", &v)) cfg.hud_enabled = (v != 0) ? 1u : 0u;

        cfg.loop_enabled = g_vp.default_loop;
        if (vp_json_get_i32(json, "loop", &v)) cfg.loop_enabled = (v != 0) ? 1u : 0u;

        cfg.volume_pct = g_vp.volume_pct;
        if (vp_json_get_i32(json, "volume", &v) && v >= 0 && v <= 100) cfg.volume_pct = (uint32_t)v;

        cfg.touch_pass = 0u;
        if (vp_json_get_i32(json, "touch_pass", &v)) cfg.touch_pass = (v != 0) ? 1u : 0u;

        cfg.ttl_sec = 0u;
        if (vp_json_get_i32(json, "ttl_sec", &v) && v > 0) cfg.ttl_sec = (uint32_t)v;

        cfg.duration_sec = 0u;
        if (vp_json_get_i32(json, "duration", &v) && v > 0) cfg.duration_sec = (uint32_t)v;

        /* Defer open if an overlay is active, exiting, or in post-stop mediad cooldown */
        if (g_vp.overlay || g_vp.exiting || g_reopen_cooling) {
            (void)vp_append_str(g_vp.pending_path, 0u, sizeof(g_vp.pending_path), s_full_path);
            (void)vp_append_str(g_vp.pending_opt, 0u, sizeof(g_vp.pending_opt), s_tmp_opt);
            g_vp.pending_cfg = cfg;
            g_vp.has_pending_play = 1u;
            vp_set_msg(0, "switching");
            if (g_vp.overlay && !g_vp.exiting) request_graceful_exit();
            else vp_ipc_write_status();
            return;
        }

        {
            int32_t rc = open_video_overlay(s_full_path, s_tmp_opt, &cfg);
            if (rc != 0) vp_set_msg(rc, (rc == -8) ? "mpu_map_failed" : "open_failed");
            else vp_set_msg(0, "ok");
        }
        vp_ipc_write_status();
        refresh_ui_now();
        return;
    }

    if (vp_streq(cmd, "toast")) {
        char toast_txt[96];
        int32_t ms = 1600;
        if (vp_json_get_str(json, "text", toast_txt, sizeof(toast_txt))) {
            (void)vp_json_get_i32(json, "ms", &ms);
            vp_show_toast(toast_txt, (ms > 0) ? (uint32_t)ms : 1600u);
            vp_set_msg(0, "ok");
        } else {
            vp_set_msg(-15, "missing_text");
        }
        vp_ipc_write_status();
        return;
    }

    if (vp_streq(cmd, "stop")) {
        g_vp.has_pending_play = 0u;
        vp_set_msg(0, "stopped");
        if (g_vp.overlay) {
            request_graceful_exit();
        } else {
            vp_ipc_write_status();
            refresh_ui_now();
        }
        return;
    }

    if (vp_streq(cmd, "pause")) {
        vp_set_paused(1u);
        vp_set_msg(0, "paused");
        vp_ipc_write_status();
        return;
    }

    if (vp_streq(cmd, "resume")) {
        vp_set_paused(0u);
        vp_set_msg(0, "resumed");
        vp_ipc_write_status();
        return;
    }

    if (vp_streq(cmd, "seek")) {
        int32_t v;
        if (vp_json_get_i32(json, "sec", &v)) {
            vp_seek_abs(v);
            vp_set_msg(0, "seek_ok");
        } else if (vp_json_get_i32(json, "delta", &v)) {
            vp_seek_delta(v);
            vp_set_msg(0, "seek_ok");
        } else {
            vp_set_msg(-20, "missing_sec");
        }
        vp_ipc_write_status();
        return;
    }

    if (vp_streq(cmd, "volume")) {
        int32_t v;
        if (vp_json_get_i32(json, "value", &v) || vp_json_get_i32(json, "volume", &v)) {
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            vp_apply_volume((uint32_t)v);
            vp_update_hud_now();
            vp_set_msg(0, "vol_ok");
        } else {
            vp_set_msg(-21, "missing_volume");
        }
        vp_ipc_write_status();
        refresh_ui_now();
        return;
    }

    if (vp_streq(cmd, "rect")) {
        int32_t rx = g_vp.rect_x, ry = g_vp.rect_y, rw = g_vp.rect_w, rh = g_vp.rect_h;
        int32_t v;
        if (vp_json_get_i32(json, "x", &v)) rx = v;
        if (vp_json_get_i32(json, "y", &v)) ry = v;
        if (vp_json_get_i32(json, "w", &v)) rw = v;
        if (vp_json_get_i32(json, "h", &v)) rh = v;
        vp_apply_rect_live(rx, ry, rw, rh);
        vp_set_msg(0, "rect_ok");
        vp_ipc_write_status();
        return;
    }

    if (vp_streq(cmd, "hud")) {
        int32_t v = 0;
        if (vp_json_get_i32(json, "visible", &v)) {
            set_hud_visible(v ? 1u : 0u);
            vp_set_msg(0, "hud_ok");
        } else {
            vp_set_msg(-22, "missing_visible");
        }
        vp_ipc_write_status();
        return;
    }

    vp_set_msg(-99, "unknown_cmd");
    vp_ipc_write_status();
}

static char s_ipc_cmd_path[160];
static char s_ipc_pkg_dir[128];

static int vp_ipc_try_consume_dir(const char *dir_path, const char *pkg_name, uint32_t is_global)
{
    uint32_t pos = 0u;
    int fd, n;

    pos = vp_append_str(s_ipc_cmd_path, pos, sizeof(s_ipc_cmd_path), dir_path);
    (void)vp_append_str(s_ipc_cmd_path, pos, sizeof(s_ipc_cmd_path), "/" VP_CMD_FILENAME);

    fd = CALL_FW(fn_open_t, FW_NUTTX_OPEN)(s_ipc_cmd_path, VP_O_RDONLY);
    if (fd < 0) return 0;

    n = CALL_FW(fn_read_t, FW_NUTTX_READ)(fd, s_ipc_buf, (uint32_t)(sizeof(s_ipc_buf) - 1u));
    CALL_FW(fn_close_t, FW_NUTTX_CLOSE)(fd);
    (void)CALL_FW(fn_unlink_t, FW_NUTTX_UNLINK)(s_ipc_cmd_path);

    if (n <= 0) return 0;
    s_ipc_buf[n] = '\0';
    vp_ipc_dispatch(s_ipc_buf, dir_path, pkg_name, is_global);
    return 1;
}

static void vp_ipc_tick_cb(void *timer)
{
    (void)timer;
    if (!g_vp.ipc_enabled) return;

    g_vp.ipc_tick_count++;

    /* Fast path: poll active caller every 150ms */
    if (g_vp.ipc_has_caller && g_vp.ipc_dir[0] != '\0') {
        if (vp_ipc_try_consume_dir(g_vp.ipc_dir, g_vp.ipc_pkg, g_vp.ipc_is_global)) {
            return;
        }
    }

    /* Discovery path: scan global IPC dir & /data/quickapp/files every ~450ms */
    if ((g_vp.ipc_tick_count % VP_IPC_SCAN_DIV) != 0u) return;

    if (vp_ipc_try_consume_dir(VP_GLOBAL_IPC_DIR, "global", 1u)) {
        return;
    }

    {
        uint8_t do_full_scan = 1u;
        if (g_vp.ctx && g_vp.ctx->fs && g_vp.ctx->fs->stat) {
            struct canopus_fs_stat st;
            st.size = 0u;
            st.is_dir = 1u;
            st.mtime = 0u;
            if (g_vp.ctx->fs->stat(g_vp.ctx, VP_QA_FILES_ROOT, &st) == CANOPUS_SVC_OK &&
                st.mtime != 0u) {
                if (g_vp.ipc_qa_root_stat_valid &&
                    st.mtime == g_vp.ipc_qa_root_mtime &&
                    (g_vp.ipc_tick_count % VP_IPC_SCAN_SAFETY_DIV) != 0u) {
                    do_full_scan = 0u;
                }
                g_vp.ipc_qa_root_mtime = st.mtime;
                g_vp.ipc_qa_root_stat_valid = 1u;
            }
        }
        if (do_full_scan) {
            void *d = CALL_FW(fn_opendir_t, FW_NUTTX_OPENDIR)(VP_QA_FILES_ROOT);
            if (d) {
                const uint8_t *ent;
                uint32_t guard = 0u;
                while (guard < 64u && (ent = CALL_FW(fn_readdir_t, FW_NUTTX_READDIR)(d)) != 0) {
                    /* NuttX struct dirent: d_type at +0, d_name at +1 */
                    uint8_t dtype = ent[0];
                    const char *name = (const char *)(ent + 1);
                    guard++;
                    if (name[0] == '\0' || name[0] == '.') continue;
                    if (dtype != 0u && dtype != VP_DT_DIR) continue;
                    {
                        uint32_t p = 0u;
                        p = vp_append_str(s_ipc_pkg_dir, p, sizeof(s_ipc_pkg_dir), VP_QA_FILES_ROOT "/");
                        (void)vp_append_str(s_ipc_pkg_dir, p, sizeof(s_ipc_pkg_dir), name);
                        if (vp_ipc_try_consume_dir(s_ipc_pkg_dir, name, 0u)) {
                            break;
                        }
                    }
                }
                (void)CALL_FW(fn_closedir_t, FW_NUTTX_CLOSEDIR)(d);
            }
        }
    }
}

static void vp_ipc_canopus_timer_cb(const struct canopus_context_v1 *ctx,
                                    int32_t timer_id, void *user_data)
{
    (void)ctx;
    (void)timer_id;
    (void)user_data;
    vp_ipc_tick_cb(0);
}

static void vp_ipc_start_timer(void)
{
    if (g_vp.ipc_timer_id >= 0 || g_vp.ipc_timer != 0) return;
    if (g_vp.ctx != 0 && g_vp.ctx->time != 0 &&
        g_vp.ctx->time->timer_create != 0 && g_vp.ctx->time->timer_start != 0) {
        int32_t tid = g_vp.ctx->time->timer_create(
            g_vp.ctx, VP_IPC_POLL_MS, 1, vp_ipc_canopus_timer_cb, 0);
        if (tid >= 0) {
            if (g_vp.ctx->time->timer_start(g_vp.ctx, tid) == 0) {
                g_vp.ipc_timer_id = tid;
                return;
            }
            if (g_vp.ctx->time->timer_destroy != 0) {
                (void)g_vp.ctx->time->timer_destroy(g_vp.ctx, tid);
            }
        }
    }
    g_vp.ipc_timer = CALL_FW(fn_lv_timer_create_t, FW_LV_TIMER_CREATE)(
        vp_ipc_tick_cb, VP_IPC_POLL_MS, 0);
}

static void vp_ipc_stop_timer(void)
{
    if (g_vp.ipc_timer_id >= 0) {
        if (g_vp.ctx != 0 && g_vp.ctx->time != 0) {
            if (g_vp.ctx->time->timer_stop != 0) {
                (void)g_vp.ctx->time->timer_stop(g_vp.ctx, g_vp.ipc_timer_id);
            }
            if (g_vp.ctx->time->timer_destroy != 0) {
                (void)g_vp.ctx->time->timer_destroy(g_vp.ctx, g_vp.ipc_timer_id);
            }
        }
        g_vp.ipc_timer_id = -1;
    }
    if (g_vp.ipc_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_vp.ipc_timer);
        g_vp.ipc_timer = 0;
    }
}

/* --------------------------------------------------------------------------
 * Canopus Manager UI page (lightweight service dashboard & local test)
 * -------------------------------------------------------------------------- */
static char s_ui_stat_val[64];
static char s_ui_caller_val[64];
static char s_ui_vol_val[24];

static int32_t render_ui(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    int32_t rc;
    char *stat_val = s_ui_stat_val;
    char *caller_val = s_ui_caller_val;
    char *vol_val = s_ui_vol_val;
    uint32_t p = 0u;

    if (!ctx || !ctx->ui || !ui) return CANOPUS_UI_ERR_STATE;
    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || !tree) return rc;

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "视频播放服务", vp_strlen("视频播放服务")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }

    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "快应用视频能力 v2.0", vp_strlen("快应用视频能力 v2.0")
        };
        rc = ctx->ui->section(tree, 10u, &sec);
    }

    /* Playback state summary */
    p = 0u;
    p = vp_append_str(stat_val, p, sizeof(s_ui_stat_val), vp_state_str());
    if (g_vp.is_playing) {
        p = vp_append_str(stat_val, p, sizeof(s_ui_stat_val), " ");
        p = vp_append_mmss(stat_val, p, sizeof(s_ui_stat_val), vp_get_current_pts());
        if (g_vp.active_dur_sec > 0u) {
            p = vp_append_str(stat_val, p, sizeof(s_ui_stat_val), "/");
            p = vp_append_mmss(stat_val, p, sizeof(s_ui_stat_val), g_vp.active_dur_sec);
        }
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 row = {
            sizeof(row), "状态", vp_strlen("状态"), stat_val, vp_strlen(stat_val)
        };
        rc = ctx->ui->status_row(tree, 11u, &row);
    }

    /* Active QuickApp caller & IPC cmd count */
    p = 0u;
    if (g_vp.ipc_has_caller) {
        p = vp_append_str(caller_val, p, sizeof(s_ui_caller_val), g_vp.ipc_pkg);
        p = vp_append_str(caller_val, p, sizeof(s_ui_caller_val), " (#");
        p = vp_append_u32(caller_val, p, sizeof(s_ui_caller_val), g_vp.ipc_cmd_count);
        (void)vp_append_str(caller_val, p, sizeof(s_ui_caller_val), ")");
    } else {
        (void)vp_append_str(caller_val, 0u, sizeof(s_ui_caller_val), "等待快应用调用");
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 row = {
            sizeof(row), "调用方", vp_strlen("调用方"), caller_val, vp_strlen(caller_val)
        };
        rc = ctx->ui->status_row(tree, 12u, &row);
    }

    /* IPC switch */
    if (rc == CANOPUS_UI_OK) {
        const char *sub = g_vp.ipc_enabled ? "监听 vp_cmd.json" : "已暂停监听";
        struct canopus_ui_switch_row_props_v1 row = {
            sizeof(row),
            "快应用调用", vp_strlen("快应用调用"),
            sub, vp_strlen(sub),
            EV_TOGGLE_IPC,
            g_vp.ipc_enabled ? 1u : 0u,
            1u
        };
        rc = ctx->ui->switch_row(tree, 13u, &row);
    }

    /* Emergency stop button when playing */
    if (rc == CANOPUS_UI_OK && g_vp.overlay) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act),
            "停止当前播放", vp_strlen("停止当前播放"),
            "释放 VPU 与顶层画面", vp_strlen("释放 VPU 与顶层画面"),
            EV_STOP_NOW,
            1u
        };
        rc = ctx->ui->action_row(tree, 14u, &act);
    }

    /* Volume & defaults */
    p = 0u;
    p = vp_append_u32(vol_val, p, sizeof(s_ui_vol_val), g_vp.volume_pct);
    (void)vp_append_str(vol_val, p, sizeof(s_ui_vol_val), "%");
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 row = {
            sizeof(row), "默认音量", vp_strlen("默认音量"), vol_val, vp_strlen(vol_val)
        };
        rc = ctx->ui->status_row(tree, 15u, &row);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), "音量 -20%", vp_strlen("音量 -20%"),
            "降低默认播放音量", vp_strlen("降低默认播放音量"),
            EV_VOL_DOWN, 1u
        };
        rc = ctx->ui->action_row(tree, 16u, &act);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), "音量 +20%", vp_strlen("音量 +20%"),
            "提高默认播放音量", vp_strlen("提高默认播放音量"),
            EV_VOL_UP, 1u
        };
        rc = ctx->ui->action_row(tree, 17u, &act);
    }
    if (rc == CANOPUS_UI_OK) {
        const char *sub = g_vp.default_loop ? "默认循环" : "播完触发 eof";
        struct canopus_ui_switch_row_props_v1 row = {
            sizeof(row),
            "默认循环", vp_strlen("默认循环"),
            sub, vp_strlen(sub),
            EV_TOGGLE_LOOP,
            g_vp.default_loop ? 1u : 0u,
            1u
        };
        rc = ctx->ui->switch_row(tree, 18u, &row);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree); /* close section 1 */

    /* Local self-test playback */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "本机自测", vp_strlen("本机自测")
        };
        rc = ctx->ui->section(tree, 20u, &sec);
    }
    if (rc == CANOPUS_UI_OK && g_vp.local_path) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act),
            "播放本地测试视频", vp_strlen("播放本地测试视频"),
            g_vp.local_path, vp_strlen(g_vp.local_path),
            EV_PLAY_LOCAL, 1u
        };
        rc = ctx->ui->action_row(tree, 21u, &act);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act),
            "重扫本地视频", vp_strlen("重扫本地视频"),
            "检测 /data/video_demo.mp4 等", vp_strlen("检测 /data/video_demo.mp4 等"),
            EV_RESCAN, 1u
        };
        rc = ctx->ui->action_row(tree, 22u, &act);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree); /* close section 2 */
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree); /* close navigation_page */

    if (rc == CANOPUS_UI_OK) return ctx->ui->tree_commit(tree);
    ctx->ui->tree_abort(tree);
    return rc;
}

static int32_t ui_on_open(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    g_vp.ctx = ctx;
    g_vp.ui_ctx = ui;
    g_vp.ui_open = 1;
    /* Keep ui_on_open zero-VFS for instant, crash-safe Manager entry.
     * Local video is probed on explicit EV_RESCAN / EV_PLAY_LOCAL. */
    return render_ui(ctx, ui);
}

static void vp_cancel_ui_cooldown(void)
{
    g_vp.last_ui_ev_ms = 0u;
}

static int vp_ui_debounced(const struct canopus_context_v1 *ctx)
{
    uint64_t now_ms = 0u;
    if (ctx != 0 && ctx->time != 0 && ctx->time->monotonic_ms != 0) {
        now_ms = ctx->time->monotonic_ms(ctx);
    }
    if (now_ms != 0u && g_vp.last_ui_ev_ms != 0u &&
        now_ms >= g_vp.last_ui_ev_ms &&
        (now_ms - g_vp.last_ui_ev_ms) < 250u) {
        return 1;
    }
    g_vp.last_ui_ev_ms = now_ms;
    return 0;
}

static int32_t ui_on_event(const struct canopus_context_v1 *ctx,
                           struct canopus_ui_context_v1 *ui,
                           const struct canopus_ui_event_v1 *event, void *user_data)
{
    (void)user_data;
    if (!event) return CANOPUS_UI_ERR_ARGUMENT;
    if (event->type != CANOPUS_UI_EVENT_ACTIVATE &&
        event->type != CANOPUS_UI_EVENT_VALUE_CHANGED) {
        return CANOPUS_UI_OK;
    }
    if (vp_ui_debounced(ctx)) {
        return CANOPUS_UI_OK;
    }

    if (event->event_id == EV_TOGGLE_IPC) {
        g_vp.ipc_enabled = g_vp.ipc_enabled ? 0u : 1u;
        if (g_vp.ipc_enabled) vp_ipc_start_timer();
        else vp_ipc_stop_timer();
        return render_ui(ctx, ui);
    }
    if (event->event_id == EV_STOP_NOW) {
        g_vp.has_pending_play = 0u;
        vp_set_msg(0, "manager_stop");
        request_graceful_exit();
        return render_ui(ctx, ui);
    }
    if (event->event_id == EV_PLAY_LOCAL) {
        if (!g_vp.local_path) scan_local_test_file();
        if (g_vp.local_path) {
            struct vp_play_cfg cfg;
            cfg.x = 0; cfg.y = 0; cfg.w = VP_SCREEN_W; cfg.h = VP_SCREEN_H;
            cfg.hud_enabled = 1u;
            cfg.loop_enabled = g_vp.default_loop;
            cfg.volume_pct = g_vp.volume_pct;
            cfg.touch_pass = 0u;
            cfg.ttl_sec = 0u;
            cfg.duration_sec = 0u;
            (void)open_video_overlay(g_vp.local_path, 0, &cfg);
        }
        return render_ui(ctx, ui);
    }
    if (event->event_id == EV_TOGGLE_LOOP) {
        g_vp.default_loop = g_vp.default_loop ? 0u : 1u;
        return render_ui(ctx, ui);
    }
    if (event->event_id == EV_VOL_DOWN) {
        uint32_t v = (g_vp.volume_pct >= 20u) ? (g_vp.volume_pct - 20u) : 0u;
        vp_apply_volume(v);
        return render_ui(ctx, ui);
    }
    if (event->event_id == EV_VOL_UP) {
        uint32_t v = (g_vp.volume_pct <= 80u) ? (g_vp.volume_pct + 20u) : 100u;
        vp_apply_volume(v);
        return render_ui(ctx, ui);
    }
    if (event->event_id == EV_RESCAN) {
        scan_local_test_file();
        return render_ui(ctx, ui);
    }
    return CANOPUS_UI_ERR_ARGUMENT;
}

static int32_t ui_on_back(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)ctx;
    (void)ui;
    (void)user_data;
    if (g_vp.overlay) {
        g_vp.has_pending_play = 0u;
        request_graceful_exit();
        return 0;
    }
    return 1;
}

static void ui_on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
        vp_cancel_ui_cooldown();
(void)ctx;
    (void)user_data;
    /* Do NOT close QuickApp-owned playback just because Manager UI closed;
     * only close if no QuickApp caller owns it. */
    if (!g_vp.ipc_has_caller && g_vp.overlay) {
        close_video_overlay();
    }
    g_vp.ui_open = 0;
    g_vp.ui_ctx = 0;
}

static const struct canopus_ui_entry_v1 s_ui_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "视频播放服务",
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
 * Canopus module lifecycle
 * -------------------------------------------------------------------------- */
static int32_t vp_prepare(const struct canopus_context_v1 *ctx)
{
    vp_zero(&g_vp, (uint32_t)sizeof(g_vp));
    g_vp.ctx = ctx;
    g_vp.ipc_timer_id = -1;
    g_vp.ipc_enabled = 1u;
    g_vp.default_loop = 0u;
    g_vp.volume_pct = 80u;
    g_vp.rect_w = VP_SCREEN_W;
    g_vp.rect_h = VP_SCREEN_H;
    g_vp.prepared = 1u;
    vp_set_msg(0, "ready");
    return 0;
}

static int32_t vp_activate(const struct canopus_context_v1 *ctx)
{
    if (!g_vp.prepared) {
        (void)vp_prepare(ctx);
    }
    g_vp.ctx = ctx;
    if (ctx != 0 && ctx->ui != 0 && ctx->ui->set_entry != 0) {
        (void)ctx->ui->set_entry(ctx, &s_ui_entry);
    }
    if (g_vp.ipc_enabled) {
        vp_ipc_start_timer();
    }
    return 0;
}

static int32_t vp_deactivate(const struct canopus_context_v1 *ctx)
{
    vp_cancel_ui_cooldown();
    vp_ipc_stop_timer();
    g_vp.has_pending_play = 0u;
    close_video_overlay();
    vp_force_release_wakelock();
    if (g_reopen_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_reopen_timer);
        g_reopen_timer = 0;
    }
    g_reopen_cooling = 0u;
    if (ctx != 0 && ctx->ui != 0 && ctx->ui->set_entry != 0) {
        (void)ctx->ui->set_entry(ctx, 0);
    }
    g_vp.ui_open = 0;
    g_vp.ui_ctx = 0;
    return 0;
}

static int32_t vp_stop(const struct canopus_context_v1 *ctx)
{
    return vp_deactivate(ctx);
}

static int32_t vp_query(struct canopus_status_writer_v1 *writer)
{
    (void)writer;
    return 0;
}

static struct canopus_module_descriptor_v1 s_descriptor = {
    sizeof(struct canopus_module_descriptor_v1),
    CANOPUS_ABI_MAJOR,
    CANOPUS_ABI_MINOR,
    0u,
    VP_MODULE_ID,
    VP_MODULE_VERSION,
    "video-player-o65m",
    "",
    vp_prepare,
    vp_activate,
    vp_deactivate,
    vp_stop,
    vp_query,
    0,
    0,
};

static int vp_register_self(const struct canopus_context_v1 *ctx)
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
    (void)vp_register_self(ctx);
}

#ifdef CANOPUS_SUP_ET_REL_ENTRY
int module_initialize(void *modinfo);
int __attribute__((used)) module_initialize(void *modinfo)
{
    (void)modinfo;
    return vp_register_self(0);
}
#endif
