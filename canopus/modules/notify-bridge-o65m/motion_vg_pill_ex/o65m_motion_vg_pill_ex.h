/*
 * o65m_motion_vg_pill_ex.h — Backward-compatible Dynamic Pill v1.1 ABI extension
 * for motion-vg-o65m (o65m_mvg_api_v1_t).
 *
 * Merge these definitions into o65m_motion_vg.h (append the 3 function pointers
 * to the end of o65m_mvg_api_v1_t so older callers remain binary-compatible).
 */
#ifndef O65M_MOTION_VG_PILL_EX_H
#define O65M_MOTION_VG_PILL_EX_H

#include <stddef.h>
#include <stdint.h>

enum {
    O65M_MVG_PILL_EV_TAP     = 1u,
    O65M_MVG_PILL_EV_DISMISS = 2u,
    O65M_MVG_PILL_EV_EXPIRED = 3u,
};

typedef void (*o65m_mvg_pill_cb_t)(uint32_t pill_id, uint32_t event, void *user_data);

typedef struct {
    const char        *title;       /* Required UTF-8 headline */
    const char        *subtitle;    /* Optional UTF-8 second line / timer text */
    uint32_t           duration_ms; /* 0 = persistent Dynamic Island until tap/dismiss */
    uint32_t           accent_rgb;  /* 0 = default Liquid Glass blue (0x58C8FF) */
    o65m_mvg_pill_cb_t cb;          /* Executed on LVGL UI thread */
    void              *user_data;
} o65m_mvg_pill_opts_t;

/*
 * Extended ABI view matching o65m_mvg_api_v1_t + v1.1 pill_ex tail.
 * Callers discover `/tmp/motion_vg.abi` and check o65m_mvg_has_pill_ex(api).
 */
typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t struct_size;

    void *draw_vmot;
    void *draw_capsule;
    int32_t (*show_pill)(const char *text, uint32_t duration_ms);
    uint32_t (*get_last_frame_us)(void);
    uint32_t (*has_frosted_glass)(void);
    void *show_breath_viz;
    void *show_gauge_viz;

    /* Added in v1.1 (notify-bridge integration) */
    int32_t (*show_pill_ex)(const o65m_mvg_pill_opts_t *opts);
    int32_t (*update_pill_text)(uint32_t pill_id, const char *title, const char *subtitle);
    int32_t (*dismiss_pill)(uint32_t pill_id);
} o65m_mvg_api_v1_pill_ex_t;

static inline int o65m_mvg_has_pill_ex(const o65m_mvg_api_v1_pill_ex_t *api)
{
    if (!api) return 0;
    if (api->struct_size < (uint32_t)sizeof(o65m_mvg_api_v1_pill_ex_t)) return 0;
    return api->show_pill_ex != 0 &&
           api->update_pill_text != 0 &&
           api->dismiss_pill != 0;
}

#endif /* O65M_MOTION_VG_PILL_EX_H */
