/*
 * core_motion_vg.inc.c — Embedded VelaMotion VG-Lite + Dynamic Pill Subsystem for o65m_core
 * Source: motion-vg-o65m v0.5.1 (unified into o65m_core v1.0.0)
 */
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
#ifndef CORE_STYLE_CJK_24
#define CORE_STYLE_CJK_24              0x61ba5290u /* MiSans-Demibold 24px full CJK (font_idx=0) */
#endif
#ifndef FW_GET_BATTERY_LEVEL
#define FW_GET_BATTERY_LEVEL           0x60f0485du /* Pure RAM read *(int32_t *)0x61bd5a08 (0..100%) */
#endif
#ifndef FW_LV_LABEL_SET_LONG_MODE
#define FW_LV_LABEL_SET_LONG_MODE      0x60aa41d1u /* LVGL v9 lv_label_set_long_mode(label, mode) */
#endif
#ifndef FW_LVX_EVENT_MGR
#define FW_LVX_EVENT_MGR               0x61a7cc04u /* RAM lvx_event_mgr struct (event 0x1f subscriber list) */
#endif
#ifndef FW_NOTIFY_EV1F_ORIG_CB
#define FW_NOTIFY_EV1F_ORIG_CB         0x60a2519du /* Stock event 0x1f notification popup subscriber callback */
#endif
#ifndef FW_LV_LL_GET_HEAD
#define FW_LV_LL_GET_HEAD              0x60a5e0f1u /* lv_ll_get_head(const lv_ll_t *ll) */
#endif
#ifndef FW_LV_LL_CLEAR
#define FW_LV_LL_CLEAR                 0x60a5e00du /* lv_ll_clear(lv_ll_t *ll, void (*free_cb)(void *)) */
#endif
#ifndef FW_LV_FREE
#define FW_LV_FREE                     0x60a61cf5u /* lv_free(void *p) */
#endif
#ifndef FW_NOTIFY_FREE_NODE_STRINGS
#define FW_NOTIFY_FREE_NODE_STRINGS    0x60f014c9u /* lvx_notification_free_node_strings(void *msg) */
#endif
#ifndef FW_SCREEN_TURN_ON
#define FW_SCREEN_TURN_ON              0x60f0bb01u /* Wake watch display for incoming island notification */
#endif
#ifndef FW_LV_ANIM_TIMER_PTR
#define FW_LV_ANIM_TIMER_PTR           0x61b8da6cu /* lv_global.anim_state.timer (lv_timer_t **) */
#endif
#ifndef FW_LV_ANIM_LL
#define FW_LV_ANIM_LL                  0x61b8da70u /* lv_global.anim_state.anim_ll (lv_ll_t *) */
#endif
#ifndef FW_LV_ANIM_TIMER_ORIG_CB
#define FW_LV_ANIM_TIMER_ORIG_CB       0x60a5c05du /* Stock LVGL anim_timer callback */
#endif
#ifndef FW_LV_ANIM_PATH_LINEAR
#define FW_LV_ANIM_PATH_LINEAR         0x60a5be51u /* lv_anim_path_linear */
#endif
#ifndef FW_LV_ANIM_PATH_EASE_OUT
#define FW_LV_ANIM_PATH_EASE_OUT       0x60a5c739u /* lv_anim_path_ease_out */
#endif
#ifndef FW_LV_ANIM_PATH_EASE_IN_OUT
#define FW_LV_ANIM_PATH_EASE_IN_OUT    0x60a5c775u /* lv_anim_path_ease_in_out */
#endif
#ifndef FW_LV_LL_GET_NEXT
#define FW_LV_LL_GET_NEXT              0x60a5e111u /* lv_ll_get_next(const lv_ll_t *, const void *) */
#endif
#ifndef FW_GET_ACTIVE_MUSIC_INFO
#define FW_GET_ACTIVE_MUSIC_INFO       0x609f9a6du /* Active phone/local music info struct (+0 state, +1 title, +0x41 artist) */
#endif
#ifndef FW_MEDIA_PLAYER_CONTROL
#define FW_MEDIA_PLAYER_CONTROL        0x609fc239u /* media_player_control(cmd, param): 1=play,2=pause,5=prev,6=next */
#endif
#ifndef FW_LV_INDEV_GET_POINT
#define FW_LV_INDEV_GET_POINT          0x60a0a921u /* lv_indev_get_point(indev, int32_t pt[2]) */
#endif
#ifndef FW_LV_INDEV_GET_GESTURE_DIR
#define FW_LV_INDEV_GET_GESTURE_DIR    0x60a0a961u /* lv_indev_get_gesture_dir(indev): 4=TOP, 8=BOTTOM */
#endif
#ifndef FW_APP_PAGE_MGR
#define FW_APP_PAGE_MGR                0x61a7cb30u /* lvx page mgr vtable (+4 = open_page(req_44b)) */
#endif
#ifndef FW_SCREEN_GET_BRIGHTNESS
#define FW_SCREEN_GET_BRIGHTNESS       0x60f0b38du /* Pure RAM read *(int32_t *)(0x61bd5d08+0xc4), 31..255 */
#endif
#ifndef FW_MEDIA_GET_VOLUME
#define FW_MEDIA_GET_VOLUME            0x609f9b15u /* Pure RAM read *(uint8_t *)(0x61b89da0+0x380) */
#endif
#ifndef FW_SYS_STATE_GET
#define FW_SYS_STATE_GET               0x60b52d4du /* sys_state_get(uint8_t out[8], uint32_t key): key 4 = mute (2=muted) */
#endif
#define MVG_NO_ISLAND_NOTIFY_PATH      "/data/no_island_notify"
#define MVG_NO_SPRING_ANIM_PATH        "/data/no_spring_anim"
#define MVG_NO_MEDIA_ISLAND_PATH       "/data/no_media_island"
#define MVG_NO_STATUS_ISLAND_PATH      "/data/no_status_island"
#define MVG_STYLE_WIDTH                1u
#define MVG_STYLE_CLIP_CORNER          13u
#define MVG_EVENT_PRESSED              1u
#define MVG_EVENT_RELEASED             8u
#define MVG_EVENT_GESTURE              13u
#define MVG_DIR_TOP                    4u
#define MVG_DIR_BOTTOM                 8u
#define MVG_PAGE_ID_MEDIA              0x00150000u /* com.xiaomi.wear.media */
#define MVG_PILL_BLUR_X0               24          /* 384px wide strip centered on 432px screen */
#define MVG_PILL_BLUR_W                384u
#define MVG_PILL_BLUR_H                300u
#define MVG_LABEL_LONG_WRAP            0u
#define MVG_MEDIA_CMD_PLAY             1u
#define MVG_MEDIA_CMD_PAUSE            2u
#define MVG_MEDIA_CMD_PREV             5u
#define MVG_MEDIA_CMD_NEXT             6u
#define MVG_MEDIA_STATE_PLAYING        2u
#define MVG_MEDIA_STATE_PAUSED         3u
typedef int32_t (*fn_get_battery_level_t)(void);
typedef void    (*fn_lv_label_set_long_mode_t)(void *, uint32_t);
typedef void    (*fn_lvx_event_cb_t)(void *);
typedef void   *(*fn_lv_ll_get_head_t)(const void *);
typedef void   *(*fn_lv_ll_get_next_t)(const void *, const void *);
typedef void    (*fn_lv_ll_clear_t)(void *, void *);
typedef void    (*fn_lv_free_t)(void *);
typedef int     (*fn_mvg_screen_turn_on_t)(const char *, uint32_t);
typedef void    (*fn_lv_timer_cb_t)(void *);
typedef int32_t (*fn_lv_anim_path_cb_t)(const void *);
typedef const uint8_t *(*fn_get_active_music_info_t)(void);
typedef void    (*fn_media_player_control_t)(uint32_t, uint32_t);
typedef void    (*fn_lv_indev_get_point_t)(const void *, int32_t *);
typedef uint32_t (*fn_lv_indev_get_gesture_dir_t)(const void *);
typedef int     (*fn_open_page_t)(void *);
typedef int32_t (*fn_screen_get_brightness_t)(void);
typedef uint32_t (*fn_media_get_volume_t)(void);
typedef void    (*fn_sys_state_get_t)(uint8_t *, uint32_t);

#define MVG_FRAME_MS                   16u   /* 60 FPS target */
#define MVG_IPC_POLL_MS                500u

#define MVG_ALIGN_TOP_LEFT             1u
#define MVG_ALIGN_TOP_MID              2u
#define MVG_ALIGN_TOP_RIGHT            3u
#define MVG_ALIGN_BOTTOM_LEFT          4u
#define MVG_ALIGN_BOTTOM_MID           5u
#define MVG_ALIGN_BOTTOM_RIGHT         6u
#define MVG_ALIGN_LEFT_MID             7u
#define MVG_ALIGN_RIGHT_MID            8u
#define MVG_ALIGN_CENTER               9u
#define MVG_FLAG_HIDDEN                1u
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
typedef void  (*fn_lvx_style_apply_t)(void *, const void *, uint32_t, uint32_t);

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

    /* Watch HyperIsland (3-state Compact / Banner / Expanded Card overlay) */
    void                            *pill_root;
    void                            *pill_box;
    void                            *pill_inner;
    void                            *pill_blur_img;
    void                            *pill_glint;
    void                            *pill_badge;
    void                            *pill_dot;
    void                            *pill_label;
    void                            *pill_body_scroll;
    void                            *pill_sub_label;
    void                            *pill_prog_bg;
    void                            *pill_prog_fill;
    void                            *pill_btn_pri;
    void                            *pill_btn_pri_lbl;
    void                            *pill_btn_mid;
    void                            *pill_btn_mid_lbl;
    void                            *pill_btn_cls;
    void                            *pill_btn_cls_lbl;
    void                            *pill_btn_x;
    void                            *pill_btn_x_lbl;
    uint8_t                          pill_is_media_mode;
    uint8_t                          pill_backdrop_valid;
    uint8_t                          pill_blur_dsc_idx;
    uint32_t                         pill_last_close_ms;
    uint8_t                          pill_media_playing;
    uint8_t                          pill_media_is_qa;
    uint8_t                          pill_is_status_toast;
    uint8_t                          pill_touch_active;
    uint8_t                          pill_swipe_consumed;
    int32_t                          pill_touch_y;
    uint32_t                         pill_last_media_tap_ms;
    uint32_t                         pill_qa_media_ms;
    void                            *pill_timer;
    o65m_spring_t                    pill_sp_w;
    o65m_spring_t                    pill_sp_h;
    o65m_spring_t                    pill_sp_y;
    uint32_t                         pill_last_ms;
    uint32_t                         pill_remaining_ms;
    uint32_t                         pill_state;      /* 0:hidden 1:compact 2:banner 3:expanded */
    uint32_t                         pill_closing;
    uint32_t                         pill_id_seq;
    uint32_t                         pill_active_id;
    uint32_t                         pill_accent_rgb;
    int32_t                          pill_progress;   /* -1:none, 0..100:% */
    int32_t                          pill_last_w;
    int32_t                          pill_last_h;
    int32_t                          pill_last_y;
    int32_t                          pill_last_prog;
    int8_t                           pill_last_exp;
    int8_t                           pill_last_show_prog;
    uint8_t                          pill_persistent;
    uint8_t                          pill_is_long_text;
    uint8_t                          pill_has_secondary;
    char                             pill_title_buf[64];
    char                             pill_header_buf[64];
    char                             pill_sub_buf[384];
    o65m_mvg_pill_cb_t               pill_cb;
    void                            *pill_cb_ud;

    /* Pure-RAM System Notification -> HyperIsland Interception (event 0x1f) */
    uint8_t                          sys_notify_island_enabled;
    uint8_t                          notify_hook_installed;
    uint8_t                          notify_in_cb;
    uint8_t                          notify_retry_ticks;
    uint32_t                         sys_notify_intercepted;
    void                           **notify_cb_slot;
    fn_lvx_event_cb_t                notify_orig_cb;

    /* Global LVGL Spring Curve RAM Hook (anim_state.timer @ 0x61b8da6c) */
    uint8_t                          spring_anim_enabled;
    uint8_t                          spring_hook_installed;
    uint8_t                          spring_in_cb;
    uint8_t                          spring_retry_ticks;
    uint32_t                         spring_upgraded_count;
    void                           **spring_timer_cb_slot;
    fn_lv_timer_cb_t                 spring_orig_timer_cb;

    /* HyperIsland 2.0 Live Media Activity Hub */
    uint8_t                          media_island_enabled;
    uint8_t                          media_dismissed;
    uint8_t                          media_idle_ticks;
    uint8_t                          media_last_state;
    char                             media_last_title[64];
    char                             media_last_artist[64];

    /* HyperIsland 2.0 System Status Pop-up (Mute / Volume / Brightness) */
    uint8_t                          status_island_enabled;
    uint8_t                          status_island_inited;
    uint8_t                          status_last_mute;
    int32_t                          status_last_bright;
    int32_t                          status_last_vol;

    /* VG-Lite hardware buffers & per-draw static path/matrix slots */
    vg_lite_buffer_t                 gpu_buf;
    uint32_t                         gpu_allocated;
    mvg_lv_image_dsc_t               img_dsc;
    vg_lite_buffer_t                 backdrop_buf;
    uint32_t                         backdrop_buf_allocated;
    mvg_lv_image_dsc_t               backdrop_dsc;
    vg_lite_buffer_t                 pill_blur_buf;
    uint32_t                         pill_blur_allocated;
    mvg_lv_image_dsc_t               pill_blur_dsc[2];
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
 * Watch HyperIsland (HyperOS SuperIsland + Dynamic Island 3-State Spring UI)
 *   - OLED Obsidian Glass (#090C12) + 1px luminous semantic rim + top glint
 *   - 3 states: Compact Island (204x46) <-> Highlight Banner (328x70)
 *               <-> Expanded Action Card (376x172)
 *   - Dual independent springs (width liquid, height bouncy) + zero-CPU idle
 * -------------------------------------------------------------------------- */
#define MVG_ISLAND_HIDDEN              0u
#define MVG_ISLAND_COMPACT             1u
#define MVG_ISLAND_BANNER              2u
#define MVG_ISLAND_EXPANDED            3u

#define MVG_PILL_LV_EVENT_CLICKED      7u

static int32_t mvg_get_battery_level(void)
{
    int32_t lvl = CALL_FW(fn_get_battery_level_t, FW_GET_BATTERY_LEVEL)();
    if (lvl < 0 || lvl > 100) return -1;
    return lvl;
}

static void mvg_str_copy(char *dst, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (!dst || cap == 0u) return;
    if (src) {
        while (src[i] && i + 1u < cap) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static uint32_t mvg_utf8_char_len(const char *s)
{
    uint8_t c;
    if (!s || !s[0]) return 0u;
    c = (uint8_t)s[0];
    if (c < 0x80u) return 1u;
    if ((c & 0xE0u) == 0xC0u) {
        return (s[1] != '\0') ? 2u : 1u;
    }
    if ((c & 0xF0u) == 0xE0u) {
        return (s[1] != '\0' && s[2] != '\0') ? 3u : 1u;
    }
    if ((c & 0xF8u) == 0xF0u) {
        return (s[1] != '\0' && s[2] != '\0' && s[3] != '\0') ? 4u : 1u;
    }
    return 1u;
}

/* UTF-8 safe single-line truncation: never splits multi-byte CJK/emoji, replaces CR/LF/TAB with space */
static uint32_t mvg_utf8_truncate_1line(char *dst, uint32_t cap, const char *src, uint32_t max_chars)
{
    uint32_t pos = 0u;
    uint32_t chars = 0u;
    const char *p = src;
    int last_space = 0;

    if (!dst || cap == 0u) return 0u;
    dst[0] = '\0';
    if (!src || !src[0]) return 0u;

    while (*p) {
        uint8_t c = (uint8_t)*p;
        if (c == '\r' || c == '\n' || c == '\t') {
            p++;
            if (!last_space && pos > 0u && chars < max_chars && pos + 5u < cap) {
                dst[pos++] = ' ';
                chars++;
                last_space = 1;
            }
            continue;
        }
        if ((c & 0xC0u) == 0x80u) {
            /* Stray continuation byte: skip safely */
            p++;
            continue;
        }
        {
            uint32_t clen = mvg_utf8_char_len(p);
            uint32_t k;
            if (chars >= max_chars || pos + clen + 4u >= cap) {
                /* Truncated: append "..." if room */
                if (pos + 3u < cap) {
                    dst[pos++] = '.';
                    dst[pos++] = '.';
                    dst[pos++] = '.';
                }
                break;
            }
            for (k = 0u; k < clen; k++) {
                dst[pos++] = p[k];
            }
            p += clen;
            chars++;
            last_space = (c == ' ');
        }
    }
    dst[pos] = '\0';
    return pos;
}

/* UTF-8 safe full-text copy preserving newlines for scrollable Expanded Card */
static uint32_t mvg_utf8_copy_full(char *dst, uint32_t cap, const char *src)
{
    uint32_t pos = 0u;
    const char *p = src;
    if (!dst || cap == 0u) return 0u;
    dst[0] = '\0';
    if (!src || !src[0]) return 0u;

    while (*p) {
        uint8_t c = (uint8_t)*p;
        if (c == '\r') {
            p++;
            continue;
        }
        if ((c & 0xC0u) == 0x80u) {
            p++;
            continue;
        }
        {
            uint32_t clen = mvg_utf8_char_len(p);
            uint32_t k;
            if (pos + clen + 4u >= cap) {
                if (pos + 3u < cap) {
                    dst[pos++] = '.';
                    dst[pos++] = '.';
                    dst[pos++] = '.';
                }
                break;
            }
            for (k = 0u; k < clen; k++) {
                dst[pos++] = p[k];
            }
            p += clen;
        }
    }
    dst[pos] = '\0';
    return pos;
}

static int mvg_str_contains_ci(const char *haystack, const char *needle)
{
    uint32_t i, j;
    if (!haystack || !needle || !needle[0]) return 0;
    for (i = 0u; haystack[i]; i++) {
        j = 0u;
        while (needle[j] && haystack[i + j]) {
            char a = haystack[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b) break;
            j++;
        }
        if (!needle[j]) return 1;
    }
    return 0;
}

static int mvg_str_eq(const char *a, const char *b)
{
    uint32_t i = 0u;
    if (!a || !b) return 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return a[i] == b[i];
}

static int mvg_text_is_long(const char *s)
{
    uint32_t i = 0u;
    if (!s) return 0;
    while (s[i]) {
        if (s[i] == '\n') return 1;
        i++;
        if (i > 36u) return 1;
    }
    return 0;
}

static void mvg_obj_set_visible(void *obj, int visible)
{
    if (!obj) return;
    if (visible) {
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(obj, MVG_FLAG_HIDDEN);
    } else {
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(obj, MVG_FLAG_HIDDEN);
    }
}

static void mvg_island_stop_timer(void)
{
    if (g_mvg.pill_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_mvg.pill_timer);
        g_mvg.pill_timer = (void *)0;
    }
}

static void mvg_close_pill(void)
{
    mvg_island_stop_timer();
    if (g_mvg.pill_root) {
        g_mvg.pill_last_close_ms = mvg_now_ms();
        CALL_FW(fn_lv_obj_delete_t, FW_LV_OBJ_DELETE)(g_mvg.pill_root);
        g_mvg.pill_root        = (void *)0;
        g_mvg.pill_box         = (void *)0;
        g_mvg.pill_inner       = (void *)0;
        g_mvg.pill_blur_img    = (void *)0;
        g_mvg.pill_glint       = (void *)0;
        g_mvg.pill_badge       = (void *)0;
        g_mvg.pill_dot         = (void *)0;
        g_mvg.pill_label       = (void *)0;
        g_mvg.pill_body_scroll = (void *)0;
        g_mvg.pill_sub_label   = (void *)0;
        g_mvg.pill_prog_bg     = (void *)0;
        g_mvg.pill_prog_fill   = (void *)0;
        g_mvg.pill_btn_pri     = (void *)0;
        g_mvg.pill_btn_pri_lbl = (void *)0;
        g_mvg.pill_btn_mid     = (void *)0;
        g_mvg.pill_btn_mid_lbl = (void *)0;
        g_mvg.pill_btn_cls     = (void *)0;
        g_mvg.pill_btn_cls_lbl = (void *)0;
        g_mvg.pill_btn_x       = (void *)0;
        g_mvg.pill_btn_x_lbl   = (void *)0;
    }
    g_mvg.pill_active_id = 0u;
    g_mvg.pill_cb = 0;
    g_mvg.pill_cb_ud = 0;
    g_mvg.pill_state         = MVG_ISLAND_HIDDEN;
    g_mvg.pill_closing       = 0u;
    g_mvg.pill_persistent    = 0u;
    g_mvg.pill_is_long_text  = 0u;
    g_mvg.pill_has_secondary = 0u;
    if (g_mvg.pill_blur_allocated) {
        (void)o65m_vg_lite_free(&g_mvg.pill_blur_buf);
        g_mvg.pill_blur_allocated = 0u;
    }
    g_mvg.pill_is_media_mode     = 0u;
    g_mvg.pill_blur_dsc_idx      = 0u;
    g_mvg.pill_media_is_qa       = 0u;
    g_mvg.pill_is_status_toast   = 0u;
    g_mvg.pill_touch_active      = 0u;
    g_mvg.pill_swipe_consumed    = 0u;
    g_mvg.pill_last_media_tap_ms = 0u;
    g_mvg.pill_progress          = -1;
    g_mvg.pill_last_w        = -1;
    g_mvg.pill_last_h        = -1;
    g_mvg.pill_last_y        = -9999;
    g_mvg.pill_last_prog     = -2;
    g_mvg.pill_last_exp      = -1;
    g_mvg.pill_last_show_prog = -1;
}

static void mvg_pill_tick(void *timer);

static void mvg_island_ensure_timer(void)
{
    if (!g_mvg.pill_timer) {
        g_mvg.pill_last_ms = mvg_now_ms();
        g_mvg.pill_timer = CALL_FW(fn_lv_timer_create_t, FW_LV_TIMER_CREATE)(
            mvg_pill_tick, MVG_FRAME_MS, (void *)0);
    }
}

static int32_t mvg_round_i32(float v)
{
    return (v >= 0.0f) ? (int32_t)(v + 0.5f) : (int32_t)(v - 0.5f);
}

static void mvg_render_pill_blur_rounded(uint8_t *dst, uint32_t dst_stride,
                                         const uint8_t *src_108x128,
                                         int32_t inner_x, int32_t inner_y,
                                         uint32_t bw, uint32_t bh, uint32_t ir);

static void mvg_island_apply_layout(int32_t w, int32_t h, int32_t y)
{
    int32_t iw, ih, r;
    int expanded = (g_mvg.pill_state == MVG_ISLAND_EXPANDED && h >= 120);
    int show_prog = (g_mvg.pill_progress >= 0 && h >= 56 && w >= 220);
    int child_align_changed;

    if (w < 88) w = 88;
    if (h < 32) h = 32;
    if (w == g_mvg.pill_last_w && h == g_mvg.pill_last_h &&
        y == g_mvg.pill_last_y && (int8_t)expanded == g_mvg.pill_last_exp &&
        g_mvg.pill_progress == g_mvg.pill_last_prog) {
        return;
    }
    child_align_changed = (h != g_mvg.pill_last_h ||
                           (int8_t)expanded != g_mvg.pill_last_exp ||
                           (int8_t)show_prog != g_mvg.pill_last_show_prog);
    g_mvg.pill_last_w         = w;
    g_mvg.pill_last_h         = h;
    g_mvg.pill_last_y         = y;
    g_mvg.pill_last_exp       = (int8_t)expanded;
    g_mvg.pill_last_prog      = g_mvg.pill_progress;
    g_mvg.pill_last_show_prog = (int8_t)show_prog;
    r = (h <= 76) ? (h / 2) : 32;

    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_mvg.pill_box, w, h);
    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_mvg.pill_box, MVG_ALIGN_TOP_MID, 0, y);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        g_mvg.pill_box, MVG_STYLE_RADIUS, (uint32_t)r, 0u);

    iw = (w > 2) ? (w - 2) : w;
    ih = (h > 2) ? (h - 2) : h;
    if (g_mvg.pill_inner) {
        int32_t ir = (r > 1) ? (r - 1) : r;
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_mvg.pill_inner, iw, ih);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_mvg.pill_inner, MVG_ALIGN_CENTER, 0, 0);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            g_mvg.pill_inner, MVG_STYLE_RADIUS, (uint32_t)ir, 0u);
        if (g_mvg.pill_blur_img && g_mvg.pill_blur_allocated && g_mvg.pill_blur_buf.memory) {
            int32_t inner_x = ((int32_t)MVG_SCREEN_W - iw) / 2;
            int32_t inner_y = y + 1;
            uint32_t bw = ((uint32_t)iw <= MVG_PILL_BLUR_W) ? (uint32_t)iw : MVG_PILL_BLUR_W;
            uint32_t bh = ((uint32_t)ih <= MVG_PILL_BLUR_H) ? (uint32_t)ih : MVG_PILL_BLUR_H;
            uint32_t br = (ir > 0) ? (uint32_t)ir : 0u;
            mvg_render_pill_blur_rounded((uint8_t *)g_mvg.pill_blur_buf.memory,
                                         (uint32_t)g_mvg.pill_blur_buf.stride,
                                         g_mvg.backdrop_bgra,
                                         inner_x, inner_y, bw, bh, br);
            mvg_dcache_clean_invalidate(g_mvg.pill_blur_buf.memory,
                                        (uint32_t)g_mvg.pill_blur_buf.stride * bh);
            g_mvg.pill_blur_dsc_idx ^= 1u;
            {
                mvg_lv_image_dsc_t *dsc = &g_mvg.pill_blur_dsc[g_mvg.pill_blur_dsc_idx];
                dsc->magic     = MVG_LV_IMG_MAGIC;
                dsc->cf        = MVG_LV_CF_ARGB8888;
                dsc->flags     = MVG_LV_IMG_FLAGS_ZERO_COPY;
                dsc->w         = (uint16_t)bw;
                dsc->h         = (uint16_t)bh;
                dsc->stride    = (uint16_t)g_mvg.pill_blur_buf.stride;
                dsc->data_size = (uint32_t)g_mvg.pill_blur_buf.stride * bh;
                dsc->data      = (const uint8_t *)g_mvg.pill_blur_buf.memory;
                CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(g_mvg.pill_blur_img, dsc);
                CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_mvg.pill_blur_img, (int32_t)bw, (int32_t)bh);
                CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_mvg.pill_blur_img, MVG_ALIGN_TOP_LEFT, 0, 0);
                CALL_FW(fn_lv_obj_invalidate_t, FW_LV_OBJ_INVALIDATE)(g_mvg.pill_blur_img);
            }
        }
    }
    if (g_mvg.pill_glint) {
        int32_t gw = iw - 72;
        if (gw < 24) gw = 24;
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_mvg.pill_glint, gw, 2);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_mvg.pill_glint, MVG_ALIGN_TOP_MID, 0, 2);
    }

    if (expanded) {
        int32_t scroll_h = g_mvg.pill_is_long_text ? 142 : 48;
        if (child_align_changed) {
            if (g_mvg.pill_badge) {
                CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_mvg.pill_badge, MVG_ALIGN_TOP_LEFT, 18, 16);
            }
            if (g_mvg.pill_label) {
                CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_mvg.pill_label, MVG_ALIGN_TOP_LEFT, 56, 16);
            }
        }
        mvg_obj_set_visible(g_mvg.pill_body_scroll, g_mvg.pill_sub_buf[0] != '\0');
        if (g_mvg.pill_body_scroll) {
            int32_t sw = (iw > 36) ? (iw - 36) : 200;
            if (show_prog && scroll_h > 40) scroll_h = 38;
            CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_mvg.pill_body_scroll, sw, scroll_h);
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_mvg.pill_body_scroll, MVG_ALIGN_TOP_LEFT, 18, 54);
        }
        mvg_obj_set_visible(g_mvg.pill_prog_bg, show_prog);
        if (show_prog && g_mvg.pill_prog_bg && g_mvg.pill_prog_fill) {
            int32_t pw = iw - 40;
            int32_t fw = (pw * g_mvg.pill_progress) / 100;
            if (g_mvg.pill_progress > 0 && fw < 6) fw = 6;
            CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_mvg.pill_prog_bg, pw, 5);
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_mvg.pill_prog_bg, MVG_ALIGN_TOP_MID, 0, 96);
            CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_mvg.pill_prog_fill, fw, 5);
        }
        mvg_obj_set_visible(g_mvg.pill_btn_pri, 1);
        mvg_obj_set_visible(g_mvg.pill_btn_mid, g_mvg.pill_is_media_mode ? 1 : 0);
        mvg_obj_set_visible(g_mvg.pill_btn_cls, 1);
        mvg_obj_set_visible(g_mvg.pill_btn_x, (g_mvg.pill_is_media_mode || g_mvg.pill_has_secondary) ? 1 : 0);
    } else {
        int32_t y_off = show_prog ? -4 : 0;
        if (child_align_changed) {
            if (g_mvg.pill_badge) {
                CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_mvg.pill_badge, MVG_ALIGN_LEFT_MID, 14, y_off);
            }
            if (g_mvg.pill_label) {
                CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_mvg.pill_label, MVG_ALIGN_LEFT_MID, 50, y_off);
            }
        }
        mvg_obj_set_visible(g_mvg.pill_body_scroll, 0);
        mvg_obj_set_visible(g_mvg.pill_btn_pri, 0);
        mvg_obj_set_visible(g_mvg.pill_btn_mid, 0);
        mvg_obj_set_visible(g_mvg.pill_btn_cls, 0);
        mvg_obj_set_visible(g_mvg.pill_btn_x, 0);
        mvg_obj_set_visible(g_mvg.pill_prog_bg, show_prog);
        if (show_prog && g_mvg.pill_prog_bg && g_mvg.pill_prog_fill) {
            int32_t pw = iw - 56;
            int32_t fw = (pw * g_mvg.pill_progress) / 100;
            if (g_mvg.pill_progress > 0 && fw < 6) fw = 6;
            CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_mvg.pill_prog_bg, pw, 4);
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_mvg.pill_prog_bg, MVG_ALIGN_BOTTOM_MID, 0, -8);
            CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_mvg.pill_prog_fill, fw, 4);
        }
    }
}

/* The compact viewport has ~145 px after the badge. Show live time here
 * because the secondary label only exists inside the expanded card. */
static void mvg_render_compact_label(void)
{
    const char *sub = g_mvg.pill_sub_buf;
    char compact[32];
    if (!g_mvg.pill_label) return;
    uint32_t i = 0u;
    while (i < 8u && sub[i]) {
        if (i == 2u || i == 5u) {
            if (sub[i] != ':') break;
        } else if (sub[i] < '0' || sub[i] > '9') break;
        i++;
    }
    if (!sub[i] && (i == 5u || i == 8u)) {
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.pill_label, sub);
    } else {
        (void)mvg_utf8_truncate_1line(compact, sizeof(compact), g_mvg.pill_title_buf, 5u);
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.pill_label, compact);
    }
}

static void mvg_island_set_state(uint32_t next_state)
{
    float tw, th, ty;
    g_mvg.pill_state = next_state;
    if (next_state == MVG_ISLAND_COMPACT) {
        tw = 208.0f; th = 46.0f; ty = 14.0f;
        g_mvg.pill_closing = 0u;
        mvg_render_compact_label();
    } else if (next_state == MVG_ISLAND_BANNER) {
        tw = 336.0f; th = 70.0f; ty = 16.0f;
        g_mvg.pill_closing = 0u;
        if (g_mvg.pill_label) {
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.pill_label, g_mvg.pill_title_buf);
        }
    } else if (next_state == MVG_ISLAND_EXPANDED) {
        tw = 336.0f;
        th = g_mvg.pill_is_long_text ? 268.0f :
             (g_mvg.pill_is_media_mode ? (g_mvg.pill_progress >= 0 ? 196.0f : 186.0f) : 172.0f);
        ty = 24.0f;
        g_mvg.pill_closing = 0u;
        if (g_mvg.pill_label && g_mvg.pill_header_buf[0]) {
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.pill_label, g_mvg.pill_header_buf);
        }
    } else {
        tw = 104.0f; th = 32.0f; ty = -54.0f;
        g_mvg.pill_closing = 1u;
    }
    o65m_spring_retarget(&g_mvg.pill_sp_w, tw);
    o65m_spring_retarget(&g_mvg.pill_sp_h, th);
    o65m_spring_retarget(&g_mvg.pill_sp_y, ty);
    mvg_island_ensure_timer();
}

static void mvg_pill_tick(void *timer)
{
    uint32_t now = mvg_now_ms();
    uint32_t elapsed;
    int aw, ah, ay;

    (void)timer;
    if (!g_mvg.pill_box) {
        mvg_close_pill();
        return;
    }
    elapsed = now - g_mvg.pill_last_ms;
    g_mvg.pill_last_ms = now;
    if (!elapsed) elapsed = MVG_FRAME_MS;
    if (elapsed > 100u) elapsed = 100u;

    /* Auto-transition for timed banners (never auto-dismiss while user is reading Expanded Card) */
    if (!g_mvg.pill_closing && g_mvg.pill_state == MVG_ISLAND_BANNER) {
        if (elapsed >= g_mvg.pill_remaining_ms) {
            if (g_mvg.pill_persistent) {
                mvg_island_set_state(MVG_ISLAND_COMPACT);
            } else {
                mvg_island_set_state(MVG_ISLAND_HIDDEN);
            }
        } else {
            g_mvg.pill_remaining_ms -= elapsed;
        }
    }

    aw = o65m_spring_step(&g_mvg.pill_sp_w, (float)elapsed * 0.001f);
    ah = o65m_spring_step(&g_mvg.pill_sp_h, (float)elapsed * 0.001f);
    ay = o65m_spring_step(&g_mvg.pill_sp_y, (float)elapsed * 0.001f);

    mvg_island_apply_layout(mvg_round_i32(g_mvg.pill_sp_w.value),
                            mvg_round_i32(g_mvg.pill_sp_h.value),
                            mvg_round_i32(g_mvg.pill_sp_y.value));

    if (!aw && !ah && !ay) {
        if (g_mvg.pill_closing || g_mvg.pill_state == MVG_ISLAND_HIDDEN) {
            mvg_close_pill();
        } else if (g_mvg.pill_state == MVG_ISLAND_COMPACT ||
                   g_mvg.pill_state == MVG_ISLAND_EXPANDED) {
            /* Zero-CPU idle once settled in Compact Island or Expanded Card */
            mvg_island_stop_timer();
        }
    }
}

static void *mvg_lv_indev_active(void)
{
    return *(void **)((uint8_t *)(uintptr_t)0x61b8d9b8u + 0x50u);
}

static void mvg_launch_system_music_app(void)
{
    uint8_t req[44];
    fn_open_page_t open_page = *(fn_open_page_t *)(uintptr_t)(FW_APP_PAGE_MGR + 4u);
    if (!open_page) return;
    mvg_zero(req, (uint32_t)sizeof(req));
    *(uint32_t *)(req + 4u) = MVG_PAGE_ID_MEDIA;
    (void)open_page(req);
}

static void mvg_island_handle_swipe(uint32_t dir)
{
    if (!g_mvg.pill_box) return;
    if (dir == MVG_DIR_BOTTOM) {
        if (g_mvg.pill_state == MVG_ISLAND_COMPACT || g_mvg.pill_state == MVG_ISLAND_BANNER || g_mvg.pill_closing) {
            mvg_island_set_state(MVG_ISLAND_EXPANDED);
            o65m_spring_impulse(&g_mvg.pill_sp_h, 240.0f);
            g_mvg.pill_swipe_consumed = 1u;
        }
    } else if (dir == MVG_DIR_TOP) {
        if (g_mvg.pill_state == MVG_ISLAND_EXPANDED) {
            mvg_island_set_state(g_mvg.pill_persistent ? MVG_ISLAND_COMPACT : MVG_ISLAND_HIDDEN);
            o65m_spring_impulse(&g_mvg.pill_sp_y, -160.0f);
            g_mvg.pill_swipe_consumed = 1u;
        } else if (g_mvg.pill_state == MVG_ISLAND_COMPACT || g_mvg.pill_state == MVG_ISLAND_BANNER) {
            if (g_mvg.pill_is_media_mode) g_mvg.media_dismissed = 1u;
            g_mvg.pill_cb = 0;
            g_mvg.pill_cb_ud = 0;
            mvg_island_set_state(MVG_ISLAND_HIDDEN);
            o65m_spring_impulse(&g_mvg.pill_sp_y, -260.0f);
            g_mvg.pill_swipe_consumed = 1u;
        }
    }
}

static void mvg_island_on_body_touch(void *lv_event)
{
    uint32_t code;
    void *indev;
    int32_t pt[2];

    if (!g_mvg.pill_box || !lv_event) return;
    code = CALL_FW(fn_lv_event_get_code_t, FW_LV_EVENT_GET_CODE)(lv_event);
    indev = mvg_lv_indev_active();
    if (!indev) return;

    if (code == MVG_EVENT_PRESSED) {
        pt[0] = 0; pt[1] = 0;
        CALL_FW(fn_lv_indev_get_point_t, FW_LV_INDEV_GET_POINT)(indev, pt);
        g_mvg.pill_touch_y = pt[1];
        g_mvg.pill_touch_active = 1u;
        g_mvg.pill_swipe_consumed = 0u;
    } else if (code == MVG_EVENT_GESTURE) {
        uint32_t dir = CALL_FW(fn_lv_indev_get_gesture_dir_t, FW_LV_INDEV_GET_GESTURE_DIR)(indev);
        if (dir == MVG_DIR_TOP || dir == MVG_DIR_BOTTOM) {
            mvg_island_handle_swipe(dir);
            g_mvg.pill_touch_active = 0u;
        }
    } else if (code == MVG_EVENT_RELEASED) {
        if (g_mvg.pill_touch_active && !g_mvg.pill_swipe_consumed) {
            int32_t dy;
            pt[0] = 0; pt[1] = 0;
            CALL_FW(fn_lv_indev_get_point_t, FW_LV_INDEV_GET_POINT)(indev, pt);
            dy = pt[1] - g_mvg.pill_touch_y;
            if (dy >= 24) {
                mvg_island_handle_swipe(MVG_DIR_BOTTOM);
            } else if (dy <= -24) {
                mvg_island_handle_swipe(MVG_DIR_TOP);
            }
        }
        g_mvg.pill_touch_active = 0u;
    }
}

static void mvg_island_on_body_click(void *lv_event)
{
    (void)lv_event;
    if (!g_mvg.pill_box) return;
    if (g_mvg.pill_swipe_consumed) {
        g_mvg.pill_swipe_consumed = 0u;
        return;
    }
    /* Interrupt an in-flight close animation smoothly, preserving spring velocity */
    if (g_mvg.pill_closing) {
        mvg_island_set_state(g_mvg.pill_persistent ? MVG_ISLAND_COMPACT : MVG_ISLAND_BANNER);
        return;
    }
    /* Double-tap music pill (<= 420 ms) -> launch system Music app or QuickApp player */
    if (g_mvg.pill_is_media_mode) {
        uint32_t now = mvg_now_ms();
        if (g_mvg.pill_last_media_tap_ms != 0u && (now - g_mvg.pill_last_media_tap_ms) <= 420u) {
            g_mvg.pill_last_media_tap_ms = 0u;
            if (g_mvg.pill_media_is_qa && g_mvg.pill_cb) {
                o65m_mvg_pill_cb_t cb = g_mvg.pill_cb;
                void *ud = g_mvg.pill_cb_ud;
                uint32_t pid = g_mvg.pill_active_id;
                mvg_island_set_state(MVG_ISLAND_COMPACT);
                cb(pid, O65M_MVG_PILL_EV_TAP, ud);
            } else {
                mvg_island_set_state(MVG_ISLAND_COMPACT);
                mvg_launch_system_music_app();
            }
            return;
        }
        g_mvg.pill_last_media_tap_ms = now;
    }
    if (g_mvg.pill_state == MVG_ISLAND_COMPACT || g_mvg.pill_state == MVG_ISLAND_BANNER) {
        mvg_island_set_state(MVG_ISLAND_EXPANDED);
    } else if (g_mvg.pill_state == MVG_ISLAND_EXPANDED) {
        if (g_mvg.pill_persistent) {
            mvg_island_set_state(MVG_ISLAND_COMPACT);
        } else {
            mvg_island_set_state(MVG_ISLAND_HIDDEN);
        }
    }
}

static void mvg_render_pill_blur_rounded(uint8_t *dst, uint32_t dst_stride,
                                         const uint8_t *src_108x128,
                                         int32_t inner_x, int32_t inner_y,
                                         uint32_t bw, uint32_t bh, uint32_t ir)
{
    uint32_t y, x;
    uint32_t r2;
    uint32_t lim_out, lim_in, span;
    if (bw > MVG_PILL_BLUR_W) bw = MVG_PILL_BLUR_W;
    if (bh > MVG_PILL_BLUR_H) bh = MVG_PILL_BLUR_H;
    if (ir > bw / 2u) ir = bw / 2u;
    if (ir > bh / 2u) ir = bh / 2u;
    r2      = ir * 2u;
    lim_out = (r2 + 1u) * (r2 + 1u);
    lim_in  = (r2 > 1u) ? (r2 - 1u) * (r2 - 1u) : 0u;
    span    = (lim_out > lim_in) ? (lim_out - lim_in) : 1u;

    for (y = 0u; y < bh; y++) {
        int32_t full_y = inner_y + (int32_t)y;
        uint32_t ady = 0u;
        uint32_t sy0, sy1, fy, iy;
        const uint8_t *row0, *row1;
        uint8_t *drow = dst + y * dst_stride;

        if (full_y < 0) full_y = 0;
        if (full_y >= (int32_t)MVG_SCREEN_H) full_y = (int32_t)MVG_SCREEN_H - 1;
        sy0  = (uint32_t)full_y >> 2;
        if (sy0 >= O65M_FG_DEFAULT_H) sy0 = O65M_FG_DEFAULT_H - 1u;
        sy1  = (sy0 + 1u < O65M_FG_DEFAULT_H) ? (sy0 + 1u) : (O65M_FG_DEFAULT_H - 1u);
        fy   = (uint32_t)full_y & 3u;
        iy   = 4u - fy;
        row0 = src_108x128 + sy0 * O65M_FG_DEFAULT_W * 4u;
        row1 = src_108x128 + sy1 * O65M_FG_DEFAULT_W * 4u;

        if (y < ir) {
            ady = r2 - (y * 2u + 1u);
        } else if (y >= bh - ir) {
            ady = (y * 2u + 1u) - (bh - ir) * 2u;
        }

        for (x = 0u; x < bw; x++) {
            uint8_t alpha = 255u;
            int32_t full_x;
            uint32_t sx0, sx1, fx, ix;
            const uint8_t *p00, *p10, *p01, *p11;
            uint32_t w00, w10, w01, w11, b, g, r;

            if (ady > 0u) {
                uint32_t adx = 0u;
                if (x < ir) {
                    adx = r2 - (x * 2u + 1u);
                } else if (x >= bw - ir) {
                    adx = (x * 2u + 1u) - (bw - ir) * 2u;
                }
                if (adx > 0u) {
                    uint32_t d2 = adx * adx + ady * ady;
                    if (d2 >= lim_out) {
                        drow[x * 4u + 0u] = 0u;
                        drow[x * 4u + 1u] = 0u;
                        drow[x * 4u + 2u] = 0u;
                        drow[x * 4u + 3u] = 0u;
                        continue;
                    }
                    if (d2 > lim_in) {
                        alpha = (uint8_t)((255u * (lim_out - d2)) / span);
                    }
                }
            }

            full_x = inner_x + (int32_t)x;
            if (full_x < 0) full_x = 0;
            if (full_x >= (int32_t)MVG_SCREEN_W) full_x = (int32_t)MVG_SCREEN_W - 1;
            sx0 = (uint32_t)full_x >> 2;
            if (sx0 >= O65M_FG_DEFAULT_W) sx0 = O65M_FG_DEFAULT_W - 1u;
            sx1 = (sx0 + 1u < O65M_FG_DEFAULT_W) ? (sx0 + 1u) : (O65M_FG_DEFAULT_W - 1u);
            fx  = (uint32_t)full_x & 3u;
            ix  = 4u - fx;
            p00 = row0 + sx0 * 4u;
            p10 = row0 + sx1 * 4u;
            p01 = row1 + sx0 * 4u;
            p11 = row1 + sx1 * 4u;
            w00 = ix * iy; w10 = fx * iy; w01 = ix * fy; w11 = fx * fy;
            b = (p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11) >> 4;
            g = (p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11) >> 4;
            r = (p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11) >> 4;
            /* Obsidian frosted glass tint: 52% blurred scene + 48% #090C12, premultiplied for AA corners */
            {
                uint32_t out_b = (b * 133u + 0x12u * 123u) >> 8;
                uint32_t out_g = (g * 133u + 0x0Cu * 123u) >> 8;
                uint32_t out_r = (r * 133u + 0x09u * 123u) >> 8;
                if (alpha < 255u) {
                    out_b = (out_b * alpha) / 255u;
                    out_g = (out_g * alpha) / 255u;
                    out_r = (out_r * alpha) / 255u;
                }
                drow[x * 4u + 0u] = (uint8_t)out_b;
                drow[x * 4u + 1u] = (uint8_t)out_g;
                drow[x * 4u + 2u] = (uint8_t)out_r;
                drow[x * 4u + 3u] = alpha;
            }
        }
    }
}

static void mvg_island_set_progress(int32_t progress_pct)
{
    if (progress_pct > 100) progress_pct = 100;
    if (progress_pct < -1) progress_pct = -1;
    if (progress_pct == g_mvg.pill_progress) return;
    g_mvg.pill_progress = progress_pct;
    if (g_mvg.pill_box && g_mvg.pill_state != MVG_ISLAND_HIDDEN) {
        mvg_island_apply_layout(mvg_round_i32(g_mvg.pill_sp_w.value),
                                mvg_round_i32(g_mvg.pill_sp_h.value),
                                mvg_round_i32(g_mvg.pill_sp_y.value));
    }
}

static void mvg_island_on_primary_click(void *lv_event)
{
    if (g_mvg.pill_is_media_mode || !g_mvg.pill_box || g_mvg.pill_closing) return;
    o65m_mvg_pill_cb_t cb = g_mvg.pill_cb;
    void *ud = g_mvg.pill_cb_ud;
    uint32_t pid = g_mvg.pill_active_id;
    (void)lv_event;

    if (cb) {
        g_mvg.pill_cb = 0;
        g_mvg.pill_cb_ud = 0;
        mvg_close_pill();
        cb(pid, O65M_MVG_PILL_EV_TAP, ud);
    } else if (g_mvg.pill_persistent) {
        mvg_island_set_state(MVG_ISLAND_COMPACT);
    } else {
        mvg_island_set_state(MVG_ISLAND_HIDDEN);
    }
}

static void mvg_island_on_close_click(void *lv_event)
{
    (void)lv_event;
    if (!g_mvg.pill_box || g_mvg.pill_closing) return;
    if (g_mvg.pill_is_media_mode) {
        /* Next Track in media mode */
        CALL_FW(fn_media_player_control_t, FW_MEDIA_PLAYER_CONTROL)(MVG_MEDIA_CMD_NEXT, 0u);
        return;
    }
    if (g_mvg.pill_has_secondary && g_mvg.pill_cb) {
        o65m_mvg_pill_cb_t cb = g_mvg.pill_cb;
        void *ud = g_mvg.pill_cb_ud;
        uint32_t pid = g_mvg.pill_active_id;
        g_mvg.pill_cb = 0;
        g_mvg.pill_cb_ud = 0;
        mvg_close_pill();
        cb(pid, O65M_MVG_PILL_EV_SECONDARY, ud);
        return;
    }
    g_mvg.pill_cb = 0;
    g_mvg.pill_cb_ud = 0;
    mvg_island_set_state(MVG_ISLAND_HIDDEN);
}

static void mvg_island_on_media_prev(void *lv_event)
{
    (void)lv_event;
    CALL_FW(fn_media_player_control_t, FW_MEDIA_PLAYER_CONTROL)(MVG_MEDIA_CMD_PREV, 0u);
}

static void mvg_island_on_media_playpause(void *lv_event)
{
    (void)lv_event;
    if (g_mvg.pill_media_playing) {
        g_mvg.pill_media_playing = 0u;
        CALL_FW(fn_media_player_control_t, FW_MEDIA_PLAYER_CONTROL)(MVG_MEDIA_CMD_PAUSE, 0u);
        if (g_mvg.pill_btn_mid_lbl) {
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.pill_btn_mid_lbl, "播放");
        }
    } else {
        g_mvg.pill_media_playing = 1u;
        CALL_FW(fn_media_player_control_t, FW_MEDIA_PLAYER_CONTROL)(MVG_MEDIA_CMD_PLAY, 0u);
        if (g_mvg.pill_btn_mid_lbl) {
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.pill_btn_mid_lbl, "暂停");
        }
    }
}

static void mvg_island_on_media_dismiss(void *lv_event)
{
    (void)lv_event;
    if (!g_mvg.pill_is_media_mode) {
        g_mvg.pill_cb = 0;
        g_mvg.pill_cb_ud = 0;
        mvg_island_set_state(MVG_ISLAND_HIDDEN);
        return;
    }
    g_mvg.media_dismissed = 1u;
    mvg_island_set_state(MVG_ISLAND_HIDDEN);
}

static int32_t mvg_show_island_ex(const char *banner_text, const char *expanded_header,
                                  const char *full_body, uint32_t duration_ms,
                                  uint32_t accent_rgb, int32_t progress_pct,
                                  uint8_t persistent, o65m_mvg_pill_cb_t cb, void *user_data)
{
    void *top, *box, *inner, *glint, *badge, *dot, *lbl, *scroll, *sub, *pbg, *pfill;
    void *bpri, *bpri_lbl, *bcls, *bcls_lbl;

    if (!banner_text || !banner_text[0]) banner_text = "超级岛";
    if (!expanded_header || !expanded_header[0]) expanded_header = banner_text;
    if (!accent_rgb) accent_rgb = 0x38BDF8u;
    if (progress_pct > 100) progress_pct = 100;
    if (progress_pct < -1) progress_pct = -1;
    if (!persistent) {
        if (duration_ms < 1000u) duration_ms = 2600u;
        if (duration_ms > 15000u) duration_ms = 15000u;
    } else {
        duration_ms = 2600u;
    }

    /* If a pill is already on screen, LVGL has not yet flushed its removal to the HW
     * framebuffer; re-capturing immediately after mvg_close_pill() would bake the old
     * black capsule into backdrop_bgra. Reuse the clean backdrop captured before the first pill. */
    uint32_t since_close = mvg_now_ms() - g_mvg.pill_last_close_ms;
    uint8_t reuse_backdrop = (g_mvg.pill_backdrop_valid &&
                              (g_mvg.pill_root != (void *)0 || since_close < 150u)) ? 1u : 0u;
    mvg_close_pill();
    top = CALL_FW(fn_lv_layer_top_t, FW_LV_LAYER_TOP)((void *)0);
    if (!top) return -1;

    /* Capture live frosted glass backdrop behind the floating capsule BEFORE creating pill_box */
    {
        uint8_t have_blur = 0u;
        if (g_fg.sys_hook_enabled && !g_core.conflict_fg) {
            int32_t cap_ok = 0;
            if (reuse_backdrop) {
                cap_ok = 1;
                g_mvg.pill_backdrop_valid = 1u;
            } else {
                o65m_fg_params_t bp;
                o65m_fg_params_default(&bp);
                bp.radius = 6u;
                bp.rim_highlight = 0u;
                bp.dark_lift = 0u;
                if (fg_api_capture_and_blur(g_mvg.backdrop_bgra, O65M_FG_DEFAULT_W, O65M_FG_DEFAULT_H, &bp) == 0) {
                    cap_ok = 1;
                    g_mvg.pill_backdrop_valid = 1u;
                }
            }
            if (cap_ok) {
                mvg_zero(&g_mvg.pill_blur_buf, (uint32_t)sizeof(g_mvg.pill_blur_buf));
                g_mvg.pill_blur_buf.width    = MVG_PILL_BLUR_W;
                g_mvg.pill_blur_buf.height   = MVG_PILL_BLUR_H;
                g_mvg.pill_blur_buf.format   = VG_LITE_BGRA8888;
                g_mvg.pill_blur_buf.mem_mode = VG_LITE_LINEAR;
                if (o65m_vg_lite_allocate(&g_mvg.pill_blur_buf) == VG_LITE_SUCCESS &&
                    g_mvg.pill_blur_buf.memory && g_mvg.pill_blur_buf.stride >= (int32_t)(MVG_PILL_BLUR_W * 4u)) {
                    g_mvg.pill_blur_allocated = 1u;
                    mvg_render_pill_blur_rounded((uint8_t *)g_mvg.pill_blur_buf.memory,
                                                 (uint32_t)g_mvg.pill_blur_buf.stride,
                                                 g_mvg.backdrop_bgra,
                                                 ((int32_t)MVG_SCREEN_W - 102) / 2, 15,
                                                 102u, 30u, 15u);
                    mvg_dcache_clean_invalidate(g_mvg.pill_blur_buf.memory,
                                                (uint32_t)g_mvg.pill_blur_buf.stride * 30u);
                    mvg_zero(g_mvg.pill_blur_dsc, (uint32_t)sizeof(g_mvg.pill_blur_dsc));
                    g_mvg.pill_blur_dsc_idx          = 0u;
                    g_mvg.pill_blur_dsc[0].magic     = MVG_LV_IMG_MAGIC;
                    g_mvg.pill_blur_dsc[0].cf        = MVG_LV_CF_ARGB8888;
                    g_mvg.pill_blur_dsc[0].flags     = MVG_LV_IMG_FLAGS_ZERO_COPY;
                    g_mvg.pill_blur_dsc[0].w         = 102u;
                    g_mvg.pill_blur_dsc[0].h         = 30u;
                    g_mvg.pill_blur_dsc[0].stride    = (uint16_t)g_mvg.pill_blur_buf.stride;
                    g_mvg.pill_blur_dsc[0].data_size = (uint32_t)g_mvg.pill_blur_buf.stride * 30u;
                    g_mvg.pill_blur_dsc[0].data      = (const uint8_t *)g_mvg.pill_blur_buf.memory;
                    have_blur = 1u;
                } else if (g_mvg.pill_blur_allocated) {
                    (void)o65m_vg_lite_free(&g_mvg.pill_blur_buf);
                    g_mvg.pill_blur_allocated = 0u;
                }
            }
        }
        (void)have_blur;
    }

    (void)mvg_utf8_truncate_1line(g_mvg.pill_title_buf, sizeof(g_mvg.pill_title_buf), banner_text, 10u);
    (void)mvg_utf8_truncate_1line(g_mvg.pill_header_buf, sizeof(g_mvg.pill_header_buf), expanded_header, 11u);
    (void)mvg_utf8_copy_full(g_mvg.pill_sub_buf, sizeof(g_mvg.pill_sub_buf),
                             (full_body && full_body[0]) ? full_body : "点击收起或关闭");

    g_mvg.pill_is_long_text = (progress_pct < 0 && mvg_text_is_long(g_mvg.pill_sub_buf)) ? 1u : 0u;
    g_mvg.pill_accent_rgb   = accent_rgb & 0xFFFFFFu;
    g_mvg.pill_progress     = progress_pct;
    g_mvg.pill_persistent   = persistent;
    g_mvg.pill_cb           = cb;
    g_mvg.pill_cb_ud        = user_data;

    /* 1. Outer 1px luminous semantic rim */
    box = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(top, (const void *)0);
    if (!box) return -2;
    g_mvg.pill_root = box;
    g_mvg.pill_box  = box;
    CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(box);
    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(box, 104, 32);
    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(box, MVG_ALIGN_TOP_MID, 0, -54);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(box, MVG_STYLE_RADIUS, 16u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(box, MVG_STYLE_BG_COLOR, g_mvg.pill_accent_rgb, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(box, MVG_STYLE_BG_OPA, 96u, 0u);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(box, MVG_FLAG_SCROLLABLE);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(box, MVG_FLAG_CLICKABLE);
    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
        box, mvg_island_on_body_touch, MVG_EVENT_PRESSED, (void *)0);
    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
        box, mvg_island_on_body_touch, MVG_EVENT_RELEASED, (void *)0);
    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
        box, mvg_island_on_body_touch, MVG_EVENT_GESTURE, (void *)0);
    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
        box, mvg_island_on_body_click, MVG_PILL_LV_EVENT_CLICKED, (void *)0);

    /* 2. Inner OLED obsidian / live frosted glass body */
    inner = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(box, (const void *)0);
    if (!inner) { mvg_close_pill(); return -3; }
    g_mvg.pill_inner = inner;
    CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(inner);
    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(inner, 102, 30);
    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(inner, MVG_ALIGN_CENTER, 0, 0);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(inner, MVG_STYLE_RADIUS, 15u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(inner, MVG_STYLE_CLIP_CORNER, 1u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(inner, MVG_STYLE_BG_COLOR, 0x090C12u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        inner, MVG_STYLE_BG_OPA, g_mvg.pill_blur_allocated ? 0u : 244u, 0u);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(inner, MVG_FLAG_SCROLLABLE);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(inner, MVG_FLAG_CLICKABLE);
    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
        inner, mvg_island_on_body_touch, MVG_EVENT_PRESSED, (void *)0);
    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
        inner, mvg_island_on_body_touch, MVG_EVENT_RELEASED, (void *)0);
    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
        inner, mvg_island_on_body_touch, MVG_EVENT_GESTURE, (void *)0);
    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
        inner, mvg_island_on_body_click, MVG_PILL_LV_EVENT_CLICKED, (void *)0);

    if (g_mvg.pill_blur_allocated) {
        void *bimg = CALL_FW(fn_lv_image_create_t, FW_LV_IMAGE_CREATE)(inner, (const void *)0);
        if (bimg) {
            g_mvg.pill_blur_img = bimg;
            CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(bimg, &g_mvg.pill_blur_dsc[0]);
            CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(bimg, 102, 30);
            CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(bimg, MVG_FLAG_CLICKABLE);
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(bimg, MVG_ALIGN_TOP_LEFT, 0, 0);
        }
    }

    /* 3. Top liquid-glass specular catchlight */
    glint = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(inner, (const void *)0);
    if (glint) {
        g_mvg.pill_glint = glint;
        CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(glint);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(glint, MVG_STYLE_RADIUS, 1u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(glint, MVG_STYLE_BG_COLOR, 0xFFFFFFu, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(glint, MVG_STYLE_BG_OPA, 42u, 0u);
    }

    /* 4. Left semantic glowing badge (halo + core dot) */
    badge = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(inner, (const void *)0);
    if (badge) {
        g_mvg.pill_badge = badge;
        CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(badge);
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(badge, 26, 26);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(badge, MVG_STYLE_RADIUS, 13u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(badge, MVG_STYLE_BG_COLOR, g_mvg.pill_accent_rgb, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(badge, MVG_STYLE_BG_OPA, 58u, 0u);
        dot = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(badge, (const void *)0);
        if (dot) {
            g_mvg.pill_dot = dot;
            CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(dot);
            CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(dot, 12, 12);
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(dot, MVG_ALIGN_CENTER, 0, 0);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(dot, MVG_STYLE_RADIUS, 6u, 0u);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(dot, MVG_STYLE_BG_COLOR, g_mvg.pill_accent_rgb, 0u);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(dot, MVG_STYLE_BG_OPA, 255u, 0u);
        }
    }

    /* 5. Primary title (MiSans-Demibold 24px full CJK) */
    lbl = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(inner, (const void *)0);
    if (!lbl) { mvg_close_pill(); return -4; }
    g_mvg.pill_label = lbl;
    CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(lbl, (const void *)(uintptr_t)CORE_STYLE_CJK_24, 255u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(lbl, MVG_STYLE_TEXT_COLOR, 0xFFFFFFu, 0u);
    CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(lbl, g_mvg.pill_title_buf);

    /* 6. Scrollable body container + wrapped full-text label (shown in Expanded Card) */
    scroll = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(inner, (const void *)0);
    if (scroll) {
        g_mvg.pill_body_scroll = scroll;
        CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(scroll);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(scroll, MVG_STYLE_BG_OPA, 0u, 0u);
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(scroll, MVG_FLAG_SCROLLABLE);
        mvg_obj_set_visible(scroll, 0);

        sub = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(scroll, (const void *)0);
        if (sub) {
            g_mvg.pill_sub_label = sub;
            CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(sub, (const void *)(uintptr_t)CORE_STYLE_CJK_24, 255u, 0u);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(sub, MVG_STYLE_TEXT_COLOR, 0xDCE6F2u, 0u);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(sub, MVG_STYLE_WIDTH, 336u, 0u);
            CALL_FW(fn_lv_label_set_long_mode_t, FW_LV_LABEL_SET_LONG_MODE)(sub, MVG_LABEL_LONG_WRAP);
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(sub, g_mvg.pill_sub_buf);
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(sub, MVG_ALIGN_TOP_LEFT, 0, 0);
        }
    }

    /* 7. Slim semantic progress bar (battery / countdown) */
    pbg = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(inner, (const void *)0);
    if (pbg) {
        g_mvg.pill_prog_bg = pbg;
        CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(pbg);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(pbg, MVG_STYLE_RADIUS, 2u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(pbg, MVG_STYLE_BG_COLOR, 0xFFFFFFu, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(pbg, MVG_STYLE_BG_OPA, 36u, 0u);
        mvg_obj_set_visible(pbg, 0);
        pfill = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(pbg, (const void *)0);
        if (pfill) {
            g_mvg.pill_prog_fill = pfill;
            CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(pfill);
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(pfill, MVG_ALIGN_LEFT_MID, 0, 0);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(pfill, MVG_STYLE_RADIUS, 2u, 0u);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(pfill, MVG_STYLE_BG_COLOR, g_mvg.pill_accent_rgb, 0u);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(pfill, MVG_STYLE_BG_OPA, 242u, 0u);
        }
    }

    /* 8. Expanded Card in-place action buttons */
    bpri = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(inner, (const void *)0);
    if (bpri) {
        g_mvg.pill_btn_pri = bpri;
        CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(bpri);
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(bpri, 142, 44);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(bpri, MVG_ALIGN_BOTTOM_LEFT, 16, -14);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bpri, MVG_STYLE_RADIUS, 22u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bpri, MVG_STYLE_BG_COLOR, g_mvg.pill_accent_rgb, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bpri, MVG_STYLE_BG_OPA, 72u, 0u);
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(bpri, MVG_FLAG_CLICKABLE);
        CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            bpri, mvg_island_on_primary_click, MVG_PILL_LV_EVENT_CLICKED, (void *)0);
        mvg_obj_set_visible(bpri, 0);
        bpri_lbl = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(bpri, (const void *)0);
        if (bpri_lbl) {
            g_mvg.pill_btn_pri_lbl = bpri_lbl;
            CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(bpri_lbl, (const void *)(uintptr_t)CORE_STYLE_CJK_24, 255u, 0u);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bpri_lbl, MVG_STYLE_TEXT_COLOR, 0xFFFFFFu, 0u);
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(bpri_lbl, cb ? "打开" : "收起");
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(bpri_lbl, MVG_ALIGN_CENTER, 0, 0);
        }
    }

    bcls = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(inner, (const void *)0);
    if (bcls) {
        g_mvg.pill_btn_cls = bcls;
        CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(bcls);
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(bcls, 142, 44);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(bcls, MVG_ALIGN_BOTTOM_RIGHT, -16, -14);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bcls, MVG_STYLE_RADIUS, 22u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bcls, MVG_STYLE_BG_COLOR, 0x1E2634u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bcls, MVG_STYLE_BG_OPA, 220u, 0u);
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(bcls, MVG_FLAG_CLICKABLE);
        CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            bcls, mvg_island_on_close_click, MVG_PILL_LV_EVENT_CLICKED, (void *)0);
        mvg_obj_set_visible(bcls, 0);
        bcls_lbl = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(bcls, (const void *)0);
        if (bcls_lbl) {
            g_mvg.pill_btn_cls_lbl = bcls_lbl;
            CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(bcls_lbl, (const void *)(uintptr_t)CORE_STYLE_CJK_24, 255u, 0u);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bcls_lbl, MVG_STYLE_TEXT_COLOR, 0xD0DCE8u, 0u);
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(bcls_lbl, "关闭");
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(bcls_lbl, MVG_ALIGN_CENTER, 0, 0);
        }
    }

    /* 9. Launch independent X/Y/W/H spring morph */
    o65m_spring_init(&g_mvg.pill_sp_w, 104.0f, O65M_SPRING_LIQUID);
    o65m_spring_init(&g_mvg.pill_sp_h, 32.0f,  O65M_SPRING_LIQUID);
    o65m_spring_init(&g_mvg.pill_sp_y, -54.0f, O65M_SPRING_LIQUID);
    g_mvg.pill_sp_w.stiffness = 280.0f;
    g_mvg.pill_sp_w.damping   = 26.0f;
    g_mvg.pill_sp_w.epsilon   = 0.25f;
    g_mvg.pill_sp_h.stiffness = 280.0f;
    g_mvg.pill_sp_h.damping   = 26.0f;
    g_mvg.pill_sp_h.epsilon   = 0.25f;
    g_mvg.pill_sp_y.stiffness = 280.0f;
    g_mvg.pill_sp_y.damping   = 26.0f;
    g_mvg.pill_sp_y.epsilon   = 0.25f;
    o65m_spring_impulse(&g_mvg.pill_sp_w, 320.0f);
    o65m_spring_impulse(&g_mvg.pill_sp_y, 180.0f);

    g_mvg.pill_remaining_ms = duration_ms;
    mvg_island_set_state(MVG_ISLAND_BANNER);
    if (!g_mvg.pill_timer) {
        mvg_close_pill();
        return -5;
    }

    g_mvg.pill_id_seq++;
    if (g_mvg.pill_id_seq == 0u) g_mvg.pill_id_seq = 1u;
    g_mvg.pill_active_id = g_mvg.pill_id_seq;
    return (int32_t)g_mvg.pill_active_id;
}

static int32_t mvg_show_island(const char *title, const char *subtitle,
                               uint32_t duration_ms, uint32_t accent_rgb,
                               int32_t progress_pct, uint8_t persistent,
                               o65m_mvg_pill_cb_t cb, void *user_data)
{
    return mvg_show_island_ex(title, title, subtitle, duration_ms, accent_rgb,
                              progress_pct, persistent, cb, user_data);
}

static void mvg_island_configure_mini_window(const char *pri_label, const char *sec_label,
                                             uint8_t start_expanded)
{
    if (!g_mvg.pill_box || !g_mvg.pill_inner) return;
    if (pri_label && pri_label[0] != '\0' && g_mvg.pill_btn_pri_lbl) {
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.pill_btn_pri_lbl, pri_label);
    }
    if (sec_label && sec_label[0] != '\0') {
        /* Leave room for the 32px close target on the right. */
        (void)mvg_utf8_truncate_1line(g_mvg.pill_header_buf, sizeof(g_mvg.pill_header_buf),
                                       g_mvg.pill_title_buf, 8u);
        g_mvg.pill_has_secondary = 1u;
        if (g_mvg.pill_btn_cls_lbl) {
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.pill_btn_cls_lbl, sec_label);
        }
        /* Create compact top-right 'x' dismiss button so user has Primary + Secondary + Dismiss */
        if (!g_mvg.pill_btn_x) {
            void *bx = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(g_mvg.pill_inner, (const void *)0);
            if (bx) {
                void *bxl;
                g_mvg.pill_btn_x = bx;
                CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(bx);
                CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(bx, 32, 32);
                CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(bx, MVG_ALIGN_TOP_RIGHT, -14, 14);
                CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bx, MVG_STYLE_RADIUS, 16u, 0u);
                CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bx, MVG_STYLE_BG_COLOR, 0x1E2634u, 0u);
                CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bx, MVG_STYLE_BG_OPA, 210u, 0u);
                CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(bx, MVG_FLAG_CLICKABLE);
                CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
                    bx, mvg_island_on_media_dismiss, MVG_PILL_LV_EVENT_CLICKED, (void *)0);
                mvg_obj_set_visible(bx, 0);
                bxl = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(bx, (const void *)0);
                if (bxl) {
                    g_mvg.pill_btn_x_lbl = bxl;
                    CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(bxl, (const void *)(uintptr_t)CORE_STYLE_CJK_24, 255u, 0u);
                    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bxl, MVG_STYLE_TEXT_COLOR, 0xA8B8CCu, 0u);
                    CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(bxl, "×");
                    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(bxl, MVG_ALIGN_CENTER, 0, -1);
                }
            }
        }
    }
    if (start_expanded) {
        mvg_island_set_state(MVG_ISLAND_EXPANDED);
    }
}

/* --------------------------------------------------------------------------
 * Pure-RAM System Notification -> Watch HyperIsland Interception
 *   - Hooks lvx_event_mgr (0x61a7cc04) subscriber callback for event 0x1f
 *     (stock callback 0x60a2519d). Zero flash patch, cleanly restorable.
 *   - Intercepts ONLY op_type == 7 (new incoming reminder) for non-focus
 *     notifications. Focus notifications & delete/update events pass straight
 *     through to stock 0x60a2519d untouched.
 *   - Notification is already persisted in stock Notification Center before
 *     event 0x1f is dispatched; on success we free msg_list cleanly via the
 *     exact stock sequence (free_node_strings + lv_ll_clear + lv_free).
 *   - Fail-safe: on any null/invalid pointer or LVGL failure, forwards to
 *     stock 0x60a2519d without freeing msg_list.
 * -------------------------------------------------------------------------- */
static int mvg_ptr_valid(const void *p)
{
    uintptr_t a = (uintptr_t)p;
    return (a >= (uintptr_t)0x10000000u && a < (uintptr_t)0xE0000000u);
}

static uint32_t mvg_notify_accent_rgb(const char *app_id, const char *app_name)
{
    if (mvg_str_contains_ci(app_id, "tencent.mm") || mvg_str_contains_ci(app_name, "微信")) {
        return 0x34D399u; /* WeChat Emerald */
    }
    if (mvg_str_contains_ci(app_id, "mobileqq") || mvg_str_contains_ci(app_name, "QQ")) {
        return 0x38BDF8u; /* QQ Sky Blue */
    }
    if (mvg_str_contains_ci(app_id, "alipay") || mvg_str_contains_ci(app_name, "支付宝")) {
        return 0x1677FFu; /* Alipay Blue */
    }
    if (mvg_str_contains_ci(app_id, "dingtalk") || mvg_str_contains_ci(app_id, "wework") ||
        mvg_str_contains_ci(app_id, "lark") || mvg_str_contains_ci(app_name, "钉钉") ||
        mvg_str_contains_ci(app_name, "飞书") || mvg_str_contains_ci(app_name, "企业微信")) {
        return 0x60A5FAu; /* Work Blue */
    }
    if (mvg_str_contains_ci(app_id, "meituan") || mvg_str_contains_ci(app_id, "ele") ||
        mvg_str_contains_ci(app_name, "美团") || mvg_str_contains_ci(app_name, "饿了么")) {
        return 0xFBBF24u; /* Delivery Amber */
    }
    if (mvg_str_contains_ci(app_id, "calendar") || mvg_str_contains_ci(app_id, "incall") ||
        mvg_str_contains_ci(app_name, "日历") || mvg_str_contains_ci(app_name, "电话")) {
        return 0xFB7185u; /* Alert Rose */
    }
    return 0x38BDF8u; /* Default HyperOS Cyan */
}

static void mvg_on_sys_notify_event(void *ev)
{
    fn_lvx_event_cb_t orig = g_mvg.notify_orig_cb
        ? g_mvg.notify_orig_cb
        : (fn_lvx_event_cb_t)(uintptr_t)FW_NOTIFY_EV1F_ORIG_CB;
    uint8_t *param;
    void *msg_list;
    uint8_t *msg;
    const char *app_name = "";
    const char *title    = "";
    const char *body     = "";
    const char *sub_text = "";
    const char *app_id   = "";
    static char hdr_buf[64];
    static char banner_buf[64];
    static char full_buf[384];
    static char short_lead[32];
    static char short_body[40];
    uint32_t pos = 0u;
    uint32_t accent;
    int32_t rc;

    if (g_mvg.notify_in_cb || !g_mvg.sys_notify_island_enabled || !mvg_ptr_valid(ev)) {
        orig(ev);
        return;
    }

    param = *(uint8_t **)((uint8_t *)ev + 0x08u);
    if (!mvg_ptr_valid(param) || param[0] != 7u) {
        orig(ev);
        return;
    }

    msg_list = *(void **)(param + 0x14u);
    if (!mvg_ptr_valid(msg_list)) {
        orig(ev);
        return;
    }

    msg = (uint8_t *)CALL_FW(fn_lv_ll_get_head_t, FW_LV_LL_GET_HEAD)(msg_list);
    if (!mvg_ptr_valid(msg)) {
        orig(ev);
        return;
    }

    /* Preserve stock HyperOS Focus Notifications (msg[0x52] != 0) */
    if (msg[0x52u] != 0u) {
        orig(ev);
        return;
    }

    {
        const char *p_app  = *(const char **)(msg + 0x0Cu);
        const char *p_tit  = *(const char **)(msg + 0x10u);
        const char *p_body = *(const char **)(msg + 0x14u);
        const char *p_sub  = *(const char **)(msg + 0x1Cu);
        const char *p_id   = *(const char **)(msg + 0x20u);
        if (mvg_ptr_valid(p_app))  app_name = p_app;
        if (mvg_ptr_valid(p_tit))  title    = p_tit;
        if (mvg_ptr_valid(p_body)) body     = p_body;
        if (mvg_ptr_valid(p_sub))  sub_text = p_sub;
        if (mvg_ptr_valid(p_id))   app_id   = p_id;
    }

    if (!body[0] && sub_text[0]) body = sub_text;
    if (!app_name[0] && !title[0] && !body[0]) {
        orig(ev);
        return;
    }

    g_mvg.notify_in_cb = 1u;

    /* Build Expanded Card header ("App · Title" or Title/App) */
    hdr_buf[0] = '\0';
    if (app_name[0] && title[0] && !mvg_str_eq(app_name, title)) {
        pos = mvg_utf8_truncate_1line(hdr_buf, sizeof(hdr_buf), app_name, 5u);
        pos = mvg_append_str(hdr_buf, pos, sizeof(hdr_buf), " · ");
        (void)mvg_utf8_truncate_1line(hdr_buf + pos, sizeof(hdr_buf) - pos, title, 8u);
    } else if (title[0]) {
        (void)mvg_utf8_truncate_1line(hdr_buf, sizeof(hdr_buf), title, 14u);
    } else if (app_name[0]) {
        (void)mvg_utf8_truncate_1line(hdr_buf, sizeof(hdr_buf), app_name, 14u);
    } else {
        mvg_str_copy(hdr_buf, sizeof(hdr_buf), "系统通知");
    }

    /* Build 1-line truncated Banner summary ("Sender: First 8-10 chars...") */
    banner_buf[0] = '\0';
    if (body[0]) {
        const char *lead = title[0] ? title : (app_name[0] ? app_name : "通知");
        (void)mvg_utf8_truncate_1line(short_lead, sizeof(short_lead), lead, 4u);
        (void)mvg_utf8_truncate_1line(short_body, sizeof(short_body), body, 9u);
        pos = mvg_append_str(banner_buf, 0u, sizeof(banner_buf), short_lead);
        pos = mvg_append_str(banner_buf, pos, sizeof(banner_buf), ": ");
        (void)mvg_append_str(banner_buf, pos, sizeof(banner_buf), short_body);
    } else {
        mvg_str_copy(banner_buf, sizeof(banner_buf), hdr_buf);
    }

    /* Copy full text (up to 383 bytes, UTF-8 safe) BEFORE freeing msg_list */
    if (body[0]) {
        (void)mvg_utf8_copy_full(full_buf, sizeof(full_buf), body);
    } else {
        mvg_str_copy(full_buf, sizeof(full_buf), hdr_buf);
    }

    accent = mvg_notify_accent_rgb(app_id, app_name);
    rc = mvg_show_island_ex(banner_buf, hdr_buf, full_buf, 4500u, accent, -1, 0u,
                            (o65m_mvg_pill_cb_t)0, (void *)0);
    g_mvg.notify_in_cb = 0u;

    if (rc > 0) {
        /* Wake screen cleanly & free msg_list via exact stock sequence (zero leak) */
        (void)CALL_FW(fn_mvg_screen_turn_on_t, FW_SCREEN_TURN_ON)("o65m_island", 26u);
        CALL_FW(fn_lv_ll_clear_t, FW_LV_LL_CLEAR)(msg_list, (void *)(uintptr_t)FW_NOTIFY_FREE_NODE_STRINGS);
        CALL_FW(fn_lv_ll_clear_t, FW_LV_LL_CLEAR)(msg_list, (void *)0);
        CALL_FW(fn_lv_free_t, FW_LV_FREE)(msg_list);
        *(void **)(param + 0x14u) = (void *)0;
        g_mvg.sys_notify_intercepted++;
    } else {
        /* Fail-safe: LVGL busy/OOM -> let stock popup handle & free msg_list */
        orig(ev);
    }
}

static int32_t mvg_notify_hook_install(void)
{
    uint8_t *mgr;
    uint8_t *bhead;
    uint8_t *b;
    uint32_t biter = 0u;

    if (g_mvg.notify_hook_installed) return 0;
    mgr = (uint8_t *)(uintptr_t)FW_LVX_EVENT_MGR;
    if (*(uint32_t *)mgr == 0u) return -1;

    bhead = mgr + 0x04u;
    b = *(uint8_t **)(mgr + 0x08u);
    while (b && b != bhead && mvg_ptr_valid(b) && biter < 64u) {
        uint32_t ev_id = *(uint32_t *)(b + 0x08u);
        if (ev_id == 0x1Fu) {
            uint8_t *shead = b + 0x14u;
            uint8_t *s = *(uint8_t **)(b + 0x18u);
            uint32_t siter = 0u;
            while (s && s != shead && mvg_ptr_valid(s) && siter < 32u) {
                uint8_t removed = s[0x0Cu];
                uint32_t cb_val = *(uint32_t *)(s + 0x10u);
                if (removed == 0u && cb_val == FW_NOTIFY_EV1F_ORIG_CB) {
                    g_mvg.notify_cb_slot = (void **)(s + 0x10u);
                    g_mvg.notify_orig_cb = (fn_lvx_event_cb_t)(uintptr_t)FW_NOTIFY_EV1F_ORIG_CB;
                    *g_mvg.notify_cb_slot = (void *)mvg_on_sys_notify_event;
                    __asm__ volatile("" ::: "memory");
                    g_mvg.notify_hook_installed = 1u;
                    return 0;
                }
                s = *(uint8_t **)(s + 0x04u);
                siter++;
            }
            return -2;
        }
        b = *(uint8_t **)(b + 0x04u);
        biter++;
    }
    return -3;
}

static void mvg_notify_hook_remove(void)
{
    if (g_mvg.notify_hook_installed && g_mvg.notify_cb_slot && g_mvg.notify_orig_cb) {
        if (*g_mvg.notify_cb_slot == (void *)mvg_on_sys_notify_event) {
            *g_mvg.notify_cb_slot = (void *)g_mvg.notify_orig_cb;
            __asm__ volatile("" ::: "memory");
        }
    }
    g_mvg.notify_hook_installed = 0u;
    g_mvg.notify_cb_slot        = (void **)0;
}

/* --------------------------------------------------------------------------
 * HyperIsland 2.0: Live Media Activity Island (Phone BT + Local Watch Music)
 *   - Compact persistent island (216x46) while music plays -> Tap to expand
 *     3-button Media Control Card (Prev / Play-Pause / Next) via verified
 *     media_player_control (0x609fc239).
 *   - Zero new timers; polls get_active_music_info (0x609f9a6d) inside the
 *     existing 500ms foreground tick only when screen_on != 0.
 * -------------------------------------------------------------------------- */
static void mvg_format_media_buffers(const char *song_title, const char *artist,
                                     uint8_t is_playing,
                                     char *out_banner, uint32_t banner_cap,
                                     char *out_hdr, uint32_t hdr_cap,
                                     char *out_sub, uint32_t sub_cap)
{
    if (!song_title || !song_title[0]) song_title = "正在播放音乐";

    /* Watch MiSans font lacks U+266A ('♪') / U+2016 ('‖'), which render as tofu boxes;
     * the native purple pill_dot already indicates media mode. */
    (void)mvg_utf8_truncate_1line(out_banner, banner_cap, song_title, 10u);
    (void)mvg_utf8_truncate_1line(out_hdr, hdr_cap, song_title, 10u);

    if (artist && artist[0]) {
        uint32_t pos = mvg_utf8_truncate_1line(out_sub, sub_cap, artist, 12u);
        (void)mvg_append_str(out_sub, pos, sub_cap, is_playing ? " · 正在播放" : " · 已暂停");
    } else {
        mvg_str_copy(out_sub, sub_cap, is_playing ? "媒体活态岛 · 点击顶部收起" : "媒体已暂停 · 点击播放");
    }
}

static void mvg_refresh_media_island_text(const char *title, const char *artist, uint8_t is_playing)
{
    static char m_b[64];
    static char m_h[64];
    static char m_s[96];

    mvg_format_media_buffers(title, artist, is_playing,
                             m_b, sizeof(m_b), m_h, sizeof(m_h), m_s, sizeof(m_s));
    mvg_str_copy(g_mvg.pill_title_buf, sizeof(g_mvg.pill_title_buf), m_b);
    mvg_str_copy(g_mvg.pill_header_buf, sizeof(g_mvg.pill_header_buf), m_h);
    mvg_str_copy(g_mvg.pill_sub_buf, sizeof(g_mvg.pill_sub_buf), m_s);
    g_mvg.pill_media_playing = is_playing ? 1u : 0u;

    if (g_mvg.pill_label) {
        if (g_mvg.pill_state == MVG_ISLAND_COMPACT) {
            mvg_render_compact_label();
        } else {
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(
                g_mvg.pill_label,
                (g_mvg.pill_state == MVG_ISLAND_EXPANDED) ? g_mvg.pill_header_buf : g_mvg.pill_title_buf);
        }
    }
    if (g_mvg.pill_sub_label) {
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.pill_sub_label, g_mvg.pill_sub_buf);
    }
    if (g_mvg.pill_body_scroll) {
        mvg_obj_set_visible(g_mvg.pill_body_scroll,
                            (g_mvg.pill_state == MVG_ISLAND_EXPANDED && g_mvg.pill_sub_buf[0] != '\0'));
    }
    if (g_mvg.pill_btn_mid_lbl) {
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(
            g_mvg.pill_btn_mid_lbl, is_playing ? "暂停" : "播放");
    }
}

static int32_t mvg_show_media_island_ex(const char *song_title, const char *artist,
                                        uint8_t is_playing, int32_t progress_pct,
                                        uint32_t accent_rgb, uint8_t start_expanded,
                                        uint8_t is_qa, o65m_mvg_pill_cb_t cb, void *user_data)
{
    static char m_banner[64];
    static char m_hdr[64];
    static char m_sub[96];
    int32_t rc;
    void *bmid, *bmid_lbl;

    if (!accent_rgb) accent_rgb = 0xA78BFAu;
    mvg_format_media_buffers(song_title, artist, is_playing,
                             m_banner, sizeof(m_banner),
                             m_hdr, sizeof(m_hdr),
                             m_sub, sizeof(m_sub));

    rc = mvg_show_island_ex(m_banner, m_hdr, m_sub, 2600u, accent_rgb, progress_pct, 1u,
                            cb, user_data);
    if (rc <= 0 || !g_mvg.pill_inner) return rc;

    g_mvg.pill_is_media_mode = 1u;
    g_mvg.pill_media_playing = is_playing ? 1u : 0u;
    g_mvg.pill_media_is_qa   = is_qa ? 1u : 0u;
    if (is_qa) g_mvg.pill_qa_media_ms = mvg_now_ms();

    /* Reconfigure bottom row to 3 tactile media buttons: [上一首] [暂停/播放] [下一首] */
    if (g_mvg.pill_btn_pri) {
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_mvg.pill_btn_pri, 94, 44);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_mvg.pill_btn_pri, MVG_ALIGN_BOTTOM_LEFT, 14, -14);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            g_mvg.pill_btn_pri, MVG_STYLE_BG_COLOR, 0x1E2634u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            g_mvg.pill_btn_pri, MVG_STYLE_BG_OPA, 220u, 0u);
        CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            g_mvg.pill_btn_pri, mvg_island_on_media_prev, MVG_PILL_LV_EVENT_CLICKED, (void *)0);
        if (g_mvg.pill_btn_pri_lbl) {
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.pill_btn_pri_lbl, "上一首");
        }
    }

    bmid = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(g_mvg.pill_inner, (const void *)0);
    if (bmid) {
        g_mvg.pill_btn_mid = bmid;
        CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(bmid);
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(bmid, 102, 44);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(bmid, MVG_ALIGN_BOTTOM_MID, 0, -14);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bmid, MVG_STYLE_RADIUS, 22u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bmid, MVG_STYLE_BG_COLOR, 0xA78BFAu, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bmid, MVG_STYLE_BG_OPA, 96u, 0u);
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(bmid, MVG_FLAG_CLICKABLE);
        CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            bmid, mvg_island_on_media_playpause, MVG_PILL_LV_EVENT_CLICKED, (void *)0);
        mvg_obj_set_visible(bmid, 0);
        bmid_lbl = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(bmid, (const void *)0);
        if (bmid_lbl) {
            g_mvg.pill_btn_mid_lbl = bmid_lbl;
            CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(bmid_lbl, (const void *)(uintptr_t)CORE_STYLE_CJK_24, 255u, 0u);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bmid_lbl, MVG_STYLE_TEXT_COLOR, 0xFFFFFFu, 0u);
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(bmid_lbl, is_playing ? "暂停" : "播放");
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(bmid_lbl, MVG_ALIGN_CENTER, 0, 0);
        }
    }

    if (g_mvg.pill_btn_cls) {
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_mvg.pill_btn_cls, 94, 44);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(g_mvg.pill_btn_cls, MVG_ALIGN_BOTTOM_RIGHT, -14, -14);
        if (g_mvg.pill_btn_cls_lbl) {
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.pill_btn_cls_lbl, "下一首");
        }
    }

    {
        void *bx = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(g_mvg.pill_inner, (const void *)0);
        if (bx) {
            void *bxl;
            g_mvg.pill_btn_x = bx;
            CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(bx);
            CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(bx, 32, 32);
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(bx, MVG_ALIGN_TOP_RIGHT, -14, 14);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bx, MVG_STYLE_RADIUS, 16u, 0u);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bx, MVG_STYLE_BG_COLOR, 0x1E2634u, 0u);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bx, MVG_STYLE_BG_OPA, 210u, 0u);
            CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(bx, MVG_FLAG_CLICKABLE);
            CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
                bx, mvg_island_on_media_dismiss, MVG_PILL_LV_EVENT_CLICKED, (void *)0);
            mvg_obj_set_visible(bx, 0);
            bxl = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(bx, (const void *)0);
            if (bxl) {
                g_mvg.pill_btn_x_lbl = bxl;
                CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(bxl, (const void *)(uintptr_t)CORE_STYLE_CJK_24, 255u, 0u);
                CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(bxl, MVG_STYLE_TEXT_COLOR, 0xD0DCE8u, 0u);
                CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(bxl, "×");
                CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(bxl, MVG_ALIGN_CENTER, 0, 0);
            }
        }
    }

    if (start_expanded) {
        mvg_island_set_state(MVG_ISLAND_EXPANDED);
    } else {
        mvg_island_set_state(MVG_ISLAND_COMPACT);
    }
    return rc;
}

static int32_t mvg_show_media_island(const char *song_title, const char *artist,
                                     uint8_t is_playing, uint8_t start_expanded)
{
    return mvg_show_media_island_ex(song_title, artist, is_playing, -1, 0xA78BFAu,
                                    start_expanded, 0u, (o65m_mvg_pill_cb_t)0, (void *)0);
}

static int32_t mvg_show_or_update_qa_media_island(const char *song_title, const char *artist,
                                                  uint8_t is_playing, int32_t progress_pct,
                                                  uint32_t accent_rgb,
                                                  o65m_mvg_pill_cb_t cb, void *user_data)
{
    if (g_mvg.pill_is_media_mode && g_mvg.pill_media_is_qa &&
        g_mvg.pill_state != MVG_ISLAND_HIDDEN && !g_mvg.pill_closing) {
        mvg_refresh_media_island_text(song_title, artist, is_playing);
        mvg_island_set_progress(progress_pct);
        g_mvg.pill_cb = cb;
        g_mvg.pill_cb_ud = user_data;
        g_mvg.pill_qa_media_ms = mvg_now_ms();
        return (int32_t)g_mvg.pill_active_id;
    }
    return mvg_show_media_island_ex(song_title, artist, is_playing, progress_pct,
                                    accent_rgb, 0u, 1u, cb, user_data);
}

static void mvg_poll_system_status_island(void)
{
    int32_t bright;
    int32_t vol;
    /* FW_SYS_STATE_GET (0x60b52d4c) writes 8 bytes via `stm.w r4, {r0, r1}`,
     * which faults with UNALIGNED UsageFault on Cortex-M55 if not 4-byte aligned. */
    uint8_t mute_buf[8] __attribute__((aligned(4)));
    uint8_t muted;

    if (!g_mvg.status_island_enabled || !g_mvg.screen_on || g_mvg.overlay_root) return;

    bright = CALL_FW(fn_screen_get_brightness_t, FW_SCREEN_GET_BRIGHTNESS)();
    vol    = (int32_t)CALL_FW(fn_media_get_volume_t, FW_MEDIA_GET_VOLUME)();
    mvg_zero(mute_buf, (uint32_t)sizeof(mute_buf));
    CALL_FW(fn_sys_state_get_t, FW_SYS_STATE_GET)(mute_buf, 4u);
    muted = (mute_buf[0] == 2u) ? 1u : 0u;

    if (!g_mvg.status_island_inited) {
        g_mvg.status_last_bright   = bright;
        g_mvg.status_last_vol      = vol;
        g_mvg.status_last_mute     = muted;
        g_mvg.status_island_inited = 1u;
        return;
    }

    /* Do not interrupt an Expanded Card the user is actively reading */
    if (g_mvg.pill_state == MVG_ISLAND_EXPANDED && !g_mvg.pill_is_status_toast) {
        g_mvg.status_last_bright = bright;
        g_mvg.status_last_vol    = vol;
        g_mvg.status_last_mute   = muted;
        return;
    }

    if (muted != g_mvg.status_last_mute) {
        g_mvg.status_last_mute = muted;
        if (mvg_show_island(muted ? "已开启静音" : "已关闭静音",
                            muted ? "静音模式 · 来电与通知仅振动" : "响铃模式已恢复",
                            2000u, muted ? 0xF59E0Bu : 0x34D399u, -1, 0u,
                            (o65m_mvg_pill_cb_t)0, (void *)0) > 0) {
            g_mvg.pill_is_status_toast = 1u;
        }
        return;
    }

    if (bright >= 31 && bright <= 255) {
        int32_t diff = bright - g_mvg.status_last_bright;
        if (diff < 0) diff = -diff;
        if (diff >= 6) {
            static char br_txt[32];
            int32_t pct = ((bright - 31) * 100) / (255 - 31);
            uint32_t pos;
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            g_mvg.status_last_bright = bright;
            pos = mvg_append_str(br_txt, 0u, sizeof(br_txt), "屏幕亮度 ");
            pos = mvg_append_u32(br_txt, pos, sizeof(br_txt), (uint32_t)pct);
            (void)mvg_append_str(br_txt, pos, sizeof(br_txt), "%");
            if (mvg_show_island(br_txt, "HyperOS 超级岛 · 亮度调节",
                                2000u, 0xFBBF24u, pct, 0u,
                                (o65m_mvg_pill_cb_t)0, (void *)0) > 0) {
                g_mvg.pill_is_status_toast = 1u;
            }
            return;
        }
    }

    if (vol != g_mvg.status_last_vol && vol >= 0 && vol <= 100) {
        static char vol_txt[32];
        int32_t pct = (vol <= 15) ? ((vol * 100) / 15) : vol;
        uint32_t pos;
        if (pct > 100) pct = 100;
        g_mvg.status_last_vol = vol;
        pos = mvg_append_str(vol_txt, 0u, sizeof(vol_txt), "媒体音量 ");
        pos = mvg_append_u32(vol_txt, pos, sizeof(vol_txt), (uint32_t)pct);
        (void)mvg_append_str(vol_txt, pos, sizeof(vol_txt), "%");
        if (mvg_show_island(vol_txt, "HyperOS 超级岛 · 音量调节",
                            2000u, 0x38BDF8u, pct, 0u,
                            (o65m_mvg_pill_cb_t)0, (void *)0) > 0) {
            g_mvg.pill_is_status_toast = 1u;
        }
    }
}

static void mvg_poll_media_live_island(void)
{
    const uint8_t *info;
    uint8_t state;
    const char *title;
    const char *artist;

    if (!g_mvg.media_island_enabled || !g_mvg.screen_on || g_mvg.overlay_root) return;
    /* Preserve active QuickApp media island until dismissed or stale (> 10 min) */
    if (g_mvg.pill_is_media_mode && g_mvg.pill_media_is_qa &&
        g_mvg.pill_state != MVG_ISLAND_HIDDEN) {
        if ((mvg_now_ms() - g_mvg.pill_qa_media_ms) < 600000u) return;
    }
    info = CALL_FW(fn_get_active_music_info_t, FW_GET_ACTIVE_MUSIC_INFO)();
    if (!mvg_ptr_valid(info)) return;

    state  = info[0];
    title  = (const char *)(info + 1u);
    artist = (const char *)(info + 0x41u);

    if (state == MVG_MEDIA_STATE_PLAYING && title[0] != '\0') {
        int track_changed = !mvg_str_eq(g_mvg.media_last_title, title) ||
                            !mvg_str_eq(g_mvg.media_last_artist, artist);
        g_mvg.media_idle_ticks = 0u;
        if (track_changed) {
            g_mvg.media_dismissed = 0u;
            mvg_str_copy(g_mvg.media_last_title, sizeof(g_mvg.media_last_title), title);
            mvg_str_copy(g_mvg.media_last_artist, sizeof(g_mvg.media_last_artist), artist);
        }
        g_mvg.media_last_state = state;

        if (!g_mvg.media_dismissed) {
            if (g_mvg.pill_state == MVG_ISLAND_HIDDEN) {
                /* Auto-show (or auto-restore after a transient notification finishes!) */
                (void)mvg_show_media_island(title, artist, 1u, 0u);
            } else if (g_mvg.pill_is_media_mode && (track_changed || !g_mvg.pill_media_playing)) {
                mvg_refresh_media_island_text(title, artist, 1u);
            }
        }
    } else if (state == MVG_MEDIA_STATE_PAUSED) {
        int meta_changed = (title[0] != '\0') &&
                           (!mvg_str_eq(g_mvg.media_last_title, title) ||
                            !mvg_str_eq(g_mvg.media_last_artist, artist));
        if (meta_changed) {
            mvg_str_copy(g_mvg.media_last_title, sizeof(g_mvg.media_last_title), title);
            mvg_str_copy(g_mvg.media_last_artist, sizeof(g_mvg.media_last_artist), artist);
        }
        g_mvg.media_last_state = state;
        g_mvg.media_idle_ticks = 0u;
        if (g_mvg.pill_is_media_mode && (g_mvg.pill_media_playing || meta_changed)) {
            mvg_refresh_media_island_text(
                title[0] ? title : g_mvg.media_last_title,
                artist[0] ? artist : g_mvg.media_last_artist,
                0u);
        }
    } else {
        /* Stopped / disconnected: auto-dismiss Media Live Island after 3s (6 ticks) */
        g_mvg.media_last_state = state;
        if (g_mvg.pill_is_media_mode && g_mvg.pill_state != MVG_ISLAND_HIDDEN) {
            g_mvg.media_idle_ticks++;
            if (g_mvg.media_idle_ticks >= 6u) {
                g_mvg.media_idle_ticks = 0u;
                mvg_island_set_state(MVG_ISLAND_HIDDEN);
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * Global System LVGL Spring Curve RAM Hook (anim_state.timer @ 0x61b8da6c)
 *   - Upgrades stock single-shot UI transitions (linear / ease_out / ease_in_out,
 *     120..900 ms, repeat_cnt <= 1) to a silky critically-damped HyperOS 4
 *     exponential spring curve: f(u) = 1 - (1 - u)^4.
 *   - Strictly monotonic in [0, 1] -> 100% safe for opacity (0..255), size,
 *     scroll, and translation without wrap/clip glitches.
 *   - Never touches lv_anim_path_step (sprite frames) or infinite spinners.
 *   - Zero extra timers, zero idle CPU; restores timer_cb & active path_cbs
 *     cleanly on toggle OFF or module deactivate/unload.
 * -------------------------------------------------------------------------- */
static int32_t mvg_hyperos4_spring_path_cb(const void *a_ptr)
{
    const uint8_t *a = (const uint8_t *)a_ptr;
    int32_t start_v, end_v, duration, act_time;
    float u, v, v2, p;

    if (!mvg_ptr_valid(a)) return 0;
    start_v  = *(const int32_t *)(a + 0x24u);
    end_v    = *(const int32_t *)(a + 0x2Cu);
    duration = *(const int32_t *)(a + 0x30u);
    act_time = *(const int32_t *)(a + 0x34u);

    if (duration <= 0 || act_time >= duration) return end_v;
    if (act_time <= 0) return start_v;

    u  = (float)act_time / (float)duration;
    v  = 1.0f - u;
    v2 = v * v;
    /* HyperOS 4 snappy critically-damped spring feel: 1 - (1-u)^4 */
    p  = 1.0f - (v2 * v2);
    if (p < 0.0f) p = 0.0f;
    if (p > 1.0f) p = 1.0f;

    return start_v + (int32_t)((float)(end_v - start_v) * p + ((end_v >= start_v) ? 0.5f : -0.5f));
}

static void mvg_on_lv_anim_timer(void *timer)
{
    fn_lv_timer_cb_t orig = g_mvg.spring_orig_timer_cb
        ? g_mvg.spring_orig_timer_cb
        : (fn_lv_timer_cb_t)(uintptr_t)FW_LV_ANIM_TIMER_ORIG_CB;

    if (!g_mvg.spring_in_cb && g_mvg.spring_anim_enabled) {
        void *ll = (void *)(uintptr_t)FW_LV_ANIM_LL;
        uint8_t *a = (uint8_t *)CALL_FW(fn_lv_ll_get_head_t, FW_LV_LL_GET_HEAD)(ll);
        uint32_t iter = 0u;

        g_mvg.spring_in_cb = 1u;
        while (mvg_ptr_valid(a) && iter < 64u) {
            uint32_t pcb = *(uint32_t *)(a + 0x20u);
            if (pcb == FW_LV_ANIM_PATH_LINEAR ||
                pcb == FW_LV_ANIM_PATH_EASE_OUT ||
                pcb == FW_LV_ANIM_PATH_EASE_IN_OUT) {
                int32_t dur    = *(int32_t *)(a + 0x30u);
                int32_t startv = *(int32_t *)(a + 0x24u);
                int32_t endv   = *(int32_t *)(a + 0x2Cu);
                uint16_t rep   = *(uint16_t *)(a + 0x44u);
                if (dur >= 120 && dur <= 900 && rep <= 1u && startv != endv) {
                    *(fn_lv_anim_path_cb_t *)(a + 0x20u) = mvg_hyperos4_spring_path_cb;
                    g_mvg.spring_upgraded_count++;
                }
            }
            a = (uint8_t *)CALL_FW(fn_lv_ll_get_next_t, FW_LV_LL_GET_NEXT)(ll, a);
            iter++;
        }
        g_mvg.spring_in_cb = 0u;
    }

    orig(timer);
}

static int32_t mvg_spring_hook_install(void)
{
    uint8_t *timer;
    uint32_t cur_cb;

    if (g_mvg.spring_hook_installed) return 0;
    timer = *(uint8_t **)(uintptr_t)FW_LV_ANIM_TIMER_PTR;
    if (!mvg_ptr_valid(timer)) return -1;

    cur_cb = *(uint32_t *)(timer + 0x08u);
    if (cur_cb != FW_LV_ANIM_TIMER_ORIG_CB) return -2;

    g_mvg.spring_timer_cb_slot = (void **)(timer + 0x08u);
    g_mvg.spring_orig_timer_cb = (fn_lv_timer_cb_t)(uintptr_t)FW_LV_ANIM_TIMER_ORIG_CB;
    *g_mvg.spring_timer_cb_slot = (void *)mvg_on_lv_anim_timer;
    __asm__ volatile("" ::: "memory");
    g_mvg.spring_hook_installed = 1u;
    return 0;
}

static void mvg_spring_hook_remove(void)
{
    void *ll = (void *)(uintptr_t)FW_LV_ANIM_LL;
    uint8_t *a;
    uint32_t iter = 0u;

    /* 1. Restore anim_timer->timer_cb first */
    if (g_mvg.spring_hook_installed && g_mvg.spring_timer_cb_slot && g_mvg.spring_orig_timer_cb) {
        if (*g_mvg.spring_timer_cb_slot == (void *)mvg_on_lv_anim_timer) {
            *g_mvg.spring_timer_cb_slot = (void *)g_mvg.spring_orig_timer_cb;
            __asm__ volatile("" ::: "memory");
        }
    }
    /* 2. Restore any in-flight lv_anim_t still referencing our path_cb (zero dangling ptr on unload!) */
    a = (uint8_t *)CALL_FW(fn_lv_ll_get_head_t, FW_LV_LL_GET_HEAD)(ll);
    while (mvg_ptr_valid(a) && iter < 64u) {
        if (*(void **)(a + 0x20u) == (void *)mvg_hyperos4_spring_path_cb) {
            *(uint32_t *)(a + 0x20u) = FW_LV_ANIM_PATH_EASE_OUT;
        }
        a = (uint8_t *)CALL_FW(fn_lv_ll_get_next_t, FW_LV_LL_GET_NEXT)(ll, a);
        iter++;
    }
    __asm__ volatile("" ::: "memory");
    g_mvg.spring_hook_installed = 0u;
    g_mvg.spring_timer_cb_slot  = (void **)0;
}


static int32_t mvg_api_show_pill(const char *text, uint32_t duration_ms)
{
    int32_t rc = mvg_show_island(text ? text : "VelaMotion", "",
                                 duration_ms, 0x38BDF8u, -1, 0u,
                                 (o65m_mvg_pill_cb_t)0, (void *)0);
    return (rc > 0) ? 0 : rc;
}

static int32_t mvg_api_show_pill_ex(const o65m_mvg_pill_opts_t *opts)
{
    if (!opts || !opts->title) return -1;
    return mvg_show_island(opts->title, opts->subtitle,
                           opts->duration_ms,
                           opts->accent_rgb ? opts->accent_rgb : 0x38BDF8u,
                           -1,
                           (opts->duration_ms == 0u) ? 1u : 0u,
                           opts->cb, opts->user_data);
}

static int32_t mvg_api_update_pill_text(uint32_t pill_id,
                                        const char *title, const char *subtitle)
{
    if (pill_id == 0u || pill_id != g_mvg.pill_active_id || !g_mvg.pill_label) {
        return -1;
    }
    if (title && title[0]) {
        (void)mvg_utf8_truncate_1line(g_mvg.pill_title_buf, sizeof(g_mvg.pill_title_buf), title, 14u);
        (void)mvg_utf8_truncate_1line(g_mvg.pill_header_buf, sizeof(g_mvg.pill_header_buf),
                                       title, g_mvg.pill_has_secondary ? 8u : 10u);
        if (g_mvg.pill_state != MVG_ISLAND_COMPACT)
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.pill_label,
                g_mvg.pill_state == MVG_ISLAND_EXPANDED ? g_mvg.pill_header_buf : g_mvg.pill_title_buf);
    }
    if (subtitle && g_mvg.pill_sub_label) {
        mvg_str_copy(g_mvg.pill_sub_buf, sizeof(g_mvg.pill_sub_buf), subtitle);
        CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.pill_sub_label, g_mvg.pill_sub_buf);
    }
    if (g_mvg.pill_state == MVG_ISLAND_COMPACT) mvg_render_compact_label();
    return 0;
}

static int32_t mvg_api_dismiss_pill(uint32_t pill_id)
{
    if (pill_id != 0u && pill_id != g_mvg.pill_active_id) return -1;
    g_mvg.pill_cb = 0;
    g_mvg.pill_cb_ud = 0;
    mvg_island_set_state(MVG_ISLAND_HIDDEN);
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

static int32_t core_render_ui(const struct canopus_context_v1 *, struct canopus_ui_context_v1 *);

static void mvg_on_close_tap(void *event)
{
    if (CALL_FW(fn_lv_event_get_code_t, FW_LV_EVENT_GET_CODE)(event) == MVG_EVENT_CLICKED) {
        mvg_close_demo();
        if (g_mvg.ui_open && g_mvg.ui_ctx) (void)core_render_ui(g_mvg.ctx, g_mvg.ui_ctx);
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
                lbl, (const void *)(uintptr_t)CORE_STYLE_CJK_24, 255u, 0u);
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
                        static char disc_msg[40];
                        int32_t lvl = mvg_get_battery_level();
                        uint32_t pos = mvg_append_str(disc_msg, 0u, sizeof(disc_msg), "已断开充电");
                        if (lvl >= 0) {
                            pos = mvg_append_str(disc_msg, pos, sizeof(disc_msg), " ");
                            pos = mvg_append_u32(disc_msg, pos, sizeof(disc_msg), (uint32_t)lvl);
                            (void)mvg_append_str(disc_msg, pos, sizeof(disc_msg), "%");
                        }
                        if (mvg_show_island(disc_msg, "当前剩余电量", 2200u, 0xFBBF24u,
                                            lvl, 0u, (o65m_mvg_pill_cb_t)0, (void *)0) > 0) {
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
            static char chg_msg[40];
            int32_t lvl = mvg_get_battery_level();
            uint32_t pos = mvg_append_str(chg_msg, 0u, sizeof(chg_msg),
                                          (lvl >= 100) ? "电量已充满 " : "正在充电 ");
            if (lvl >= 0) {
                pos = mvg_append_u32(chg_msg, pos, sizeof(chg_msg), (uint32_t)lvl);
                (void)mvg_append_str(chg_msg, pos, sizeof(chg_msg), "%");
            }
            if (mvg_show_island(chg_msg, "HyperOS 超级岛 · 5秒后自动收起", 5000u, 0x34D399u,
                                lvl, 0u, (o65m_mvg_pill_cb_t)0, (void *)0) > 0) {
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
                    if (mvg_show_island(hr_msg, "建议放慢节奏 · 稍作休息", 3200u, 0xFB7185u,
                                        -1, 0u, (o65m_mvg_pill_cb_t)0, (void *)0) > 0) {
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


static void mvg_subsys_ensure_init(const struct canopus_context_v1 *ctx)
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
        g_mvg.sys_events_enabled        = 0u;
        /* Pure-RAM System Notification -> HyperIsland interception: default ON (zero polling) */
        g_mvg.sys_notify_island_enabled = 1u;
        /* Pure-RAM Global LVGL Spring Curve Hook: default ON (zero extra timer) */
        g_mvg.spring_anim_enabled       = 1u;
        /* HyperIsland 2.0 Live Media Activity Hub: default ON (piggybacks 500ms fg tick) */
        g_mvg.media_island_enabled      = 1u;
        /* HyperIsland 2.0 System Status Pop-up (Mute / Volume / Brightness): default ON */
        g_mvg.status_island_enabled     = 1u;
        if (ctx && ctx->fs && ctx->fs->open && ctx->fs->close) {
            int32_t kfd = ctx->fs->open(ctx, MVG_NO_EVENTS_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_mvg.sys_events_enabled = 0u;
            }
            kfd = ctx->fs->open(ctx, MVG_NO_ISLAND_NOTIFY_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_mvg.sys_notify_island_enabled = 0u;
            }
            kfd = ctx->fs->open(ctx, MVG_NO_SPRING_ANIM_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_mvg.spring_anim_enabled = 0u;
            }
            kfd = ctx->fs->open(ctx, MVG_NO_MEDIA_ISLAND_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_mvg.media_island_enabled = 0u;
            }
            kfd = ctx->fs->open(ctx, MVG_NO_STATUS_ISLAND_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_mvg.status_island_enabled = 0u;
            }
        }
        g_mvg.initialized        = 1u;
    }
    g_mvg.ctx = ctx;
}

static void mvg_subsys_activate(const struct canopus_context_v1 *ctx)
{
    mvg_subsys_ensure_init(ctx);
    mvg_publish_abi();
    if (g_mvg.sys_events_enabled) {
        mvg_uorb_open_all();
    }
    if (g_mvg.sys_notify_island_enabled) {
        g_mvg.notify_retry_ticks = 0u;
        (void)mvg_notify_hook_install();
    }
    if (g_mvg.spring_anim_enabled) {
        g_mvg.spring_retry_ticks = 0u;
        (void)mvg_spring_hook_install();
    }
}

static void mvg_subsys_deactivate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    mvg_spring_hook_remove();
    mvg_notify_hook_remove();
    mvg_close_demo();
    mvg_close_pill();
    mvg_uorb_close_all();
    mvg_unpublish_abi();
}

static void mvg_subsys_tick(const struct canopus_context_v1 *ctx)
{
    if (g_mvg.sys_notify_island_enabled && !g_mvg.notify_hook_installed &&
        g_mvg.notify_retry_ticks < 60u) {
        g_mvg.notify_retry_ticks++;
        if ((g_mvg.notify_retry_ticks & 3u) == 0u) {
            (void)mvg_notify_hook_install();
        }
    }
    if (g_mvg.spring_anim_enabled && !g_mvg.spring_hook_installed &&
        g_mvg.spring_retry_ticks < 60u) {
        g_mvg.spring_retry_ticks++;
        if ((g_mvg.spring_retry_ticks & 3u) == 0u) {
            (void)mvg_spring_hook_install();
        }
    }
    mvg_poll_system_status_island();
    mvg_poll_media_live_island();
    mvg_poll_ipc(ctx, 0, (void *)0);
}
