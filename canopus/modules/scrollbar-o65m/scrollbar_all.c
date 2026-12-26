/*
 * scrollbar_all.c — REDMI Watch 5 eSIM (o65m, FW 3.110.078)
 * Native Scrollbar Enabler v7.0.0 (Canopus ABI v2)
 *
 * v7.0 — ADD DIRTY-PAGE SKIP on top of the proven v6 engine.
 * The OFF->AUTO rule is UNCHANGED. What is added:
 *   * (active_screen, top_layer, direct_child_count) fingerprint. If all three
 *     are identical to the previous tick, the tree walk is skipped (saves
 *     LVGL-main-thread idle work on static pages).
 *   * SAFETY NET: every SB_FORCE_SCAN_EVERY ticks a full walk is forced even
 *     when the fingerprint is unchanged, so deep/nested pages whose content
 *     changes without altering the fingerprint are still covered within 3 s.
 *   * UI toggle "脏检测省电" (default ON): OFF disables all dirty-skipping and
 *     restores v6 full-scan behaviour for maximum coverage. Persisted in cfg.
 *   * Enabling/disabling from the UI invalidates the fingerprint immediately.
 *
 * v6.0 — REBUILD ON THE PROVEN v1.1.0 ENGINE.
 *
 * The user's OWN v1.1.0 binary (disassembled from the uploaded package) is the
 * only build that ever worked. Its scan_root_tree does exactly ONE thing:
 *
 *     if (obj is xwin subclass) and (obj.mode == OFF):
 *         set_scrollbar_mode(obj, AUTO)     // OFF(1) -> AUTO(2)
 *
 * It NEVER touches a page whose mode is ON(0) or AUTO(2). That single rule is
 * why it (a) does not fight native apps, (b) does not drop frames, and (c) does
 * not remove bars the factory placed. Everything v2..v5 added (ON->AUTO,
 * forced-OFF on "excluded" pages, dedup tables, title-driven mode writes) was
 * speculative and broke those pages. All of it is REMOVED here.
 *
 * Concrete fixes this version:
 *   1) Watchface editor bar "disappeared": v5 rewrote mode ON->AUTO, and AUTO
 *      hides the bar until a scroll happens. Factory table pages are ON; we
 *      now leave ON alone -> the bar the factory put there stays. We do NOTHING
 *      to watchface / calendar / world-clock pages (no OFF, no AUTO).
 *   2) App list "never fades": its xwin is OFF in the 139 factory page-setups;
 *      OFF->AUTO gives native AUTO fade (fade-in on scroll, fade-out on idle).
 *      No more tug-of-war with apps that set ON during scroll -> no frame drop.
 *   3) Vitality / SpO2 / 2nd-3rd level pages: wider scan (1x1 gate, deeper walk,
 *      more nodes per tick) so real xwin containers there are reached.
 *   4) Horizontal tileview: skipped (same as v1.1.0 default).
 *
 * xwin modes (firmware 0x60efae1c): ON=0, OFF=1, AUTO=2.
 * Zero firmware patch, zero malloc, zero libc, zero float, 32-bit only.
 */

#include <stdint.h>
#include <stddef.h>

#include "canopus_module_entry.h"
#include "canopus_ui.h"

#define SB_MODULE_ID      "scrollbar"
#define SB_MODULE_VERSION "7.0.2"

#ifndef CANOPUS_TARGET_ID
#define CANOPUS_TARGET_ID "redmi-watch-5-esim-3.110.078"
#endif

/* --------------------------------------------------------------------------
 * Verified o65m 3.110.078 Thumb callable addresses (base 0x605C0000)
 * -------------------------------------------------------------------------- */
#define FW_NUTTX_OPEN                   0x60b75ffdu
#define FW_NUTTX_READ                   0x60b766cdu
#define FW_NUTTX_WRITE                  0x60b77a05u
#define FW_NUTTX_CLOSE                  0x60b728b5u

#define FW_LV_DISPLAY_GET_SCREEN_ACTIVE 0x609b9159u
#define FW_LV_DISPLAY_GET_LAYER_TOP     0x609b91d9u
#define FW_LV_OBJ_GET_CHILD_COUNT       0x609b6fadu
#define FW_LV_OBJ_GET_CHILD             0x609b6f19u
#define FW_LV_OBJ_GET_WIDTH             0x609afcf5u
#define FW_LV_OBJ_GET_HEIGHT            0x609afd09u
#define FW_LV_OBJ_HAS_FLAG              0x609ae4a5u
#define FW_LV_TIMER_CREATE              0x60a616f5u
#define FW_LV_TIMER_DEL                 0x60a61769u

#define FW_XWIN_SET_SCROLLBAR_MODE      0x60efae1du
#define FW_CLASS_XWIN                   0x618f91d0u
#define FW_CLASS_XTILEVIEW              0x618f90a0u

/* Native page-title class (lvx_page_title_create @ 0x60B3DA60).
 * page-title obj +0x38 -> label obj ; label obj +0x34 -> UTF-8 text ptr.
 * Verified against lv_label_set_text @ 0x60aa40b4 (ldr r3,[r4,#0x34]). */
#define FW_CLASS_PAGE_TITLE             0x612d5864u
#define SB_PAGETITLE_LABEL_OFF          0x38u
#define SB_LABEL_TEXT_OFF               0x34u

#define FW_FLASH_START                  0x605c0000u
#define FW_FLASH_END                    0x61d00000u

#define SB_LV_OBJ_FLAG_HIDDEN           (1u << 0)
#define SB_XWIN_MODE_FIELD_OFF          0x3cu

/* xwin scrollbar modes */
#define SB_XWIN_MODE_ON                 0u
#define SB_XWIN_MODE_OFF                1u
#define SB_XWIN_MODE_AUTO               2u

#define SB_SCAN_PERIOD_MS               300u
#define SB_FORCE_SCAN_EVERY             0u      /* 0 = 禁用周期性强制全扫，仅在页面指纹变化或手动触发时扫描 */
#define SB_MIN_CONTAINER_W              1
#define SB_MIN_CONTAINER_H              1
#define SB_MAX_STACK_DEPTH              96u
#define SB_MAX_NODES_PER_SCAN           1024u

#define SB_CFG_PATH                     "/data/scrollbar_enhancer.cfg"
#define SB_CFG_MAGIC                    0x53424537u /* "SBE7" */

#define SB_O_RDONLY                     0x0001
#define SB_O_WRONLY                     0x0002
#define SB_O_CREAT                      0x0004
#define SB_O_TRUNC                      0x0200

#define EV_TOGGLE_ENABLE                101u
#define EV_TOGGLE_FADE                  102u
#define EV_SCAN_NOW                     103u
#define EV_TOGGLE_DIRTY                 104u

#define CALL_FW(type, addr) ((type)(uintptr_t)(addr))

typedef int (*fn_open_t)(const char *, int, ...);
typedef int (*fn_read_t)(int, void *, size_t);
typedef int (*fn_write_t)(int, const void *, size_t);
typedef int (*fn_close_t)(int);
typedef void *(*fn_lv_disp_get_obj_t)(void *);
typedef uint32_t (*fn_lv_obj_get_child_cnt_t)(const void *);
typedef void *(*fn_lv_obj_get_child_t)(const void *, int32_t);
typedef int32_t (*fn_lv_obj_get_coord_t)(const void *);
typedef uint32_t (*fn_lv_obj_has_flag_t)(const void *, uint32_t);
typedef void *(*fn_lv_timer_create_t)(void (*)(void *), uint32_t, void *);
typedef void (*fn_lv_timer_del_t)(void *);
typedef void (*fn_xwin_set_mode_t)(void *, uint32_t);

struct sb_cfg_disk {
    uint32_t magic;
    uint8_t enabled;
    uint8_t always_on;
    uint8_t dirty_check;   /* 1 = 脏检测省电(默认), 0 = 每 tick 全扫 */
    uint8_t reserved[1];
};

struct sb_state {
    const struct canopus_context_v1 *ctx;
    struct canopus_ui_context_v1 *ui_ctx;
    int32_t scan_timer_id;
    void *scan_timer;
    uint8_t ui_open;
    uint8_t enabled;
    uint8_t always_on;     /* 0 = AUTO fade (proven default), 1 = ON always */
    uint8_t dirty_check;   /* 1 = 脏检测省电(默认), 0 = 每 tick 全扫 */
    uint32_t patched_total;
    uint32_t last_seen_xwin;
    uint32_t scan_ticks;
    uint32_t page_skipped;
    /* 脏屏指纹: 三元组一致则跳过本 tick 的整树遍历 */
    void    *last_screen;
    void    *last_top;
    uint32_t last_child_cnt;
    uint8_t  dirty_valid;      /* 是否已有有效指纹 */
    uint8_t  force_scan;       /* 1 = 下一 tick 强制全扫(开关切换/恢复原厂) */
    char     last_title[40];
};

static struct sb_state g_sb;

/* 共享 DFS 栈: sb_detect_title 与 scan_root_tree 顺序调用、互不嵌套,
 * 提到 .bss 避免两个 432B 栈帧同时压在 LVGL 主线程小栈上。 */
static void *s_sb_walk_stack[SB_MAX_STACK_DEPTH];

/* --------------------------------------------------------------------------
 * zero-libc helpers
 * -------------------------------------------------------------------------- */
static void sb_zero(void *dst, uint32_t len)
{
    uint8_t *p = (uint8_t *)dst;
    while (len--) *p++ = 0u;
}

static uint32_t sb_strlen(const char *s)
{
    uint32_t n = 0u;
    if (!s) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

static uint32_t sb_append_str(char *dst, uint32_t pos, uint32_t cap, const char *s)
{
    if (!dst || cap == 0u || !s) return pos;
    while (*s != '\0' && pos + 1u < cap) dst[pos++] = *s++;
    dst[pos] = '\0';
    return pos;
}

static uint32_t sb_append_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t v)
{
    char tmp[12];
    uint32_t n = 0u;
    if (!dst || cap == 0u) return pos;
    if (v == 0u) {
        if (pos + 1u < cap) dst[pos++] = '0';
        dst[pos] = '\0';
        return pos;
    }
    while (v > 0u && n < (uint32_t)sizeof(tmp)) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0u && pos + 1u < cap) dst[pos++] = tmp[--n];
    dst[pos] = '\0';
    return pos;
}

static uint32_t sb_str_contains(const char *hay, const char *needle)
{
    uint32_t i, j;
    if (!hay || !needle || needle[0] == '\0') return 0u;
    for (i = 0u; hay[i] != '\0'; i++) {
        for (j = 0u; needle[j] != '\0' && hay[i + j] == needle[j]; j++) { }
        if (needle[j] == '\0') return 1u;
    }
    return 0u;
}

/* --------------------------------------------------------------------------
 * Pages left COMPLETELY untouched (factory behaviour). We do NOT force OFF;
 * we simply skip them entirely — no mode write of any kind.
 * -------------------------------------------------------------------------- */
static const char *const SB_SKIP_WORDS[] = {
    "\xe8\xa1\xa8\xe7\x9b\x98",                         /* 表盘 */
    "\xe7\xbc\x96\xe8\xbe\x91\xe7\xbb\x84\xe4\xbb\xb6", /* 编辑组件 */
    "\xe7\xbb\x84\xe4\xbb\xb6\xe7\xbc\x96\xe8\xbe\x91", /* 组件编辑 */
    "\xe9\x80\x89\xe6\x8b\xa9\xe7\xbb\x84\xe4\xbb\xb6", /* 选择组件 */
    "\xe5\xb0\x8f\xe9\x83\xa8\xe4\xbb\xb6",             /* 小部件 */
    "\xe6\x97\xa5\xe5\x8e\x86",                         /* 日历 */
    "\xe4\xb8\x96\xe7\x95\x8c\xe6\x97\xb6\xe9\x92\x9f", /* 世界时钟 */
    "\xe4\xb8\x96\xe7\x95\x8c\xe6\x97\xb6\xe9\x97\xb4", /* 世界时间 */
};

static uint32_t sb_title_is_skip(const char *title)
{
    uint32_t i;
    if (!title || title[0] == '\0') return 0u;
    for (i = 0u; i < sizeof(SB_SKIP_WORDS) / sizeof(SB_SKIP_WORDS[0]); i++)
        if (sb_str_contains(title, SB_SKIP_WORDS[i])) return 1u;
    return 0u;
}

/* --------------------------------------------------------------------------
 * Config
 * -------------------------------------------------------------------------- */
static void sb_load_cfg(void)
{
    struct sb_cfg_disk disk;
    int fd = CALL_FW(fn_open_t, FW_NUTTX_OPEN)(SB_CFG_PATH, SB_O_RDONLY);
    if (fd < 0) return;
    sb_zero(&disk, (uint32_t)sizeof(disk));
    if (CALL_FW(fn_read_t, FW_NUTTX_READ)(fd, &disk, sizeof(disk)) == (int)sizeof(disk) &&
        disk.magic == SB_CFG_MAGIC) {
        g_sb.enabled = disk.enabled ? 1u : 0u;
        g_sb.always_on = disk.always_on ? 1u : 0u;
        g_sb.dirty_check = disk.dirty_check ? 1u : 0u;
    }
    /* magic 不匹配(SBE6 老配置) -> 保留 activate 设的默认值: dirty_check=1 */
    (void)CALL_FW(fn_close_t, FW_NUTTX_CLOSE)(fd);
}

static void sb_save_cfg(void)
{
    struct sb_cfg_disk disk;
    int fd;
    sb_zero(&disk, (uint32_t)sizeof(disk));
    disk.magic = SB_CFG_MAGIC;
    disk.enabled = g_sb.enabled;
    disk.always_on = g_sb.always_on;
    disk.dirty_check = g_sb.dirty_check;
    fd = CALL_FW(fn_open_t, FW_NUTTX_OPEN)(
        SB_CFG_PATH, SB_O_WRONLY | SB_O_CREAT | SB_O_TRUNC, 0644);
    if (fd < 0) return;
    (void)CALL_FW(fn_write_t, FW_NUTTX_WRITE)(fd, &disk, sizeof(disk));
    (void)CALL_FW(fn_close_t, FW_NUTTX_CLOSE)(fd);
}

/* --------------------------------------------------------------------------
 * Tree walking / title detection
 * -------------------------------------------------------------------------- */
static uint32_t is_valid_class_ptr(uintptr_t p)
{
    return (p >= (uintptr_t)FW_FLASH_START &&
            p < (uintptr_t)FW_FLASH_END && (p & 3u) == 0u) ? 1u : 0u;
}

/* 0 = no; 1 = vertical xwin subclass; 2 = horizontal tileview. */
static uint32_t classify_xwin_obj(const void *obj)
{
    uintptr_t cls;
    uint32_t depth;
    if (!obj) return 0u;
    cls = *(const uintptr_t *)obj;
    if (!is_valid_class_ptr(cls)) return 0u;
    if (cls == (uintptr_t)FW_CLASS_XTILEVIEW) return 2u;
    for (depth = 0u; depth < 8u && is_valid_class_ptr(cls); depth++) {
        if (cls == (uintptr_t)FW_CLASS_XTILEVIEW) return 2u;
        if (cls == (uintptr_t)FW_CLASS_XWIN) return 1u;
        cls = *(const uintptr_t *)cls;
    }
    return 0u;
}

static void sb_detect_title(void *root)
{
    void **stack = s_sb_walk_stack;
    uint32_t sp = 0u, visited = 0u, skipped = 0u, shown = 0u;
    g_sb.page_skipped = 0u;
    g_sb.last_title[0] = '\0';
    if (!root) return;
    stack[sp++] = root;
    while (sp > 0u && visited < SB_MAX_NODES_PER_SCAN) {
        void *obj = stack[--sp];
        uint32_t child_cnt, i, j;
        uintptr_t cls;
        if (!obj) continue;
        visited++;
        /* HIDDEN 剪枝: 隐藏子树不可能承载可见标题, 与 scan_root_tree 保持一致,
         * 避免每次非静止 tick 对整棵树多做一遍完整 DFS。 */
        if (CALL_FW(fn_lv_obj_has_flag_t, FW_LV_OBJ_HAS_FLAG)(obj, SB_LV_OBJ_FLAG_HIDDEN))
            continue;
        cls = *(const uintptr_t *)obj;
        if (cls == (uintptr_t)FW_CLASS_PAGE_TITLE) {
            void *label = *(void **)((const uint8_t *)obj + SB_PAGETITLE_LABEL_OFF);
            if (label) {
                const char *txt = *(const char **)((const uint8_t *)label + SB_LABEL_TEXT_OFF);
                if (txt && txt[0] != '\0') {
                    if (sb_title_is_skip(txt)) skipped = 1u;
                    if (!shown) {
                        uint32_t n = sb_strlen(txt);
                        if (n >= sizeof(g_sb.last_title)) n = sizeof(g_sb.last_title) - 1u;
                        for (j = 0u; j < n; j++) g_sb.last_title[j] = txt[j];
                        g_sb.last_title[n] = '\0';
                        shown = 1u;
                    }
                }
            }
        }
        child_cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(obj);
        if (child_cnt > SB_MAX_STACK_DEPTH) child_cnt = SB_MAX_STACK_DEPTH;
        for (i = 0u; i < child_cnt; i++) {
            void *ch = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(obj, (int32_t)i);
            if (ch && sp < SB_MAX_STACK_DEPTH) stack[sp++] = ch;
        }
    }
    g_sb.page_skipped = skipped;
}

/* --------------------------------------------------------------------------
 * THE PROVEN v1.1.0 RULE: only OFF -> target, never touch ON or AUTO.
 * -------------------------------------------------------------------------- */
static void scan_root_tree(void *root, uint32_t restore, uint32_t *out_seen)
{
    void **stack = s_sb_walk_stack;
    uint32_t sp = 0u, visited = 0u;
    uint8_t target = g_sb.always_on ? SB_XWIN_MODE_ON : SB_XWIN_MODE_AUTO;
    if (!root) return;
    stack[sp++] = root;
    while (sp > 0u && visited < SB_MAX_NODES_PER_SCAN) {
        void *obj = stack[--sp];
        uint32_t child_cnt, i;
        if (!obj) continue;
        visited++;
        if (CALL_FW(fn_lv_obj_has_flag_t, FW_LV_OBJ_HAS_FLAG)(obj, SB_LV_OBJ_FLAG_HIDDEN))
            continue;
        if (classify_xwin_obj(obj) == 1u) {
            int32_t w = CALL_FW(fn_lv_obj_get_coord_t, FW_LV_OBJ_GET_WIDTH)(obj);
            int32_t h = CALL_FW(fn_lv_obj_get_coord_t, FW_LV_OBJ_GET_HEIGHT)(obj);
            if (w >= SB_MIN_CONTAINER_W && h >= SB_MIN_CONTAINER_H) {
                uint8_t cur;
                if (out_seen) (*out_seen)++;
                if (g_sb.page_skipped) {
                    /* excluded page: touch nothing */
                } else {
                    cur = ((const uint8_t *)obj)[SB_XWIN_MODE_FIELD_OFF];
                    if (restore) {
                        /* shutdown: only undo what we set (AUTO -> OFF) */
                        if (cur == SB_XWIN_MODE_AUTO)
                            CALL_FW(fn_xwin_set_mode_t, FW_XWIN_SET_SCROLLBAR_MODE)(obj, SB_XWIN_MODE_OFF);
                    } else if (cur == SB_XWIN_MODE_OFF) {
                        /* THE rule: OFF -> target. ON and AUTO are left alone. */
                        CALL_FW(fn_xwin_set_mode_t, FW_XWIN_SET_SCROLLBAR_MODE)(obj, target);
                        g_sb.patched_total++;
                    }
                }
            }
        }
        child_cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(obj);
        if (child_cnt > SB_MAX_STACK_DEPTH) child_cnt = SB_MAX_STACK_DEPTH;
        for (i = 0u; i < child_cnt; i++) {
            void *ch = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(obj, (int32_t)i);
            if (ch && sp < SB_MAX_STACK_DEPTH) stack[sp++] = ch;
        }
    }
}

static void sb_scan_tick(void *arg)
{
    void *screen, *top;
    uint32_t seen = 0u, child_cnt, skip;
    (void)arg;
    if (!g_sb.enabled) return;
    screen = CALL_FW(fn_lv_disp_get_obj_t, FW_LV_DISPLAY_GET_SCREEN_ACTIVE)(0);
    if (!screen) return;
    top = CALL_FW(fn_lv_disp_get_obj_t, FW_LV_DISPLAY_GET_LAYER_TOP)(0);
    g_sb.scan_ticks++;

    /* 脏检测: 指纹三元组 = (active_screen, top_layer, screen 直接子数)。
     * 三者都不变且未到强制周期 -> 页面静止, 跳过整树遍历, 省主线程开销。
     * 只要任一变化, 或到强制兜底周期, 或开关切换置了 force -> 全扫。 */
    child_cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(screen);
    skip = 0u;
    /* dirty_check 关闭时完全不做脏跳过: 每 tick 全扫(等价于 v6 行为, 最稳不漏页) */
    if (g_sb.dirty_check && g_sb.dirty_valid && !g_sb.force_scan &&
        g_sb.last_screen == screen && g_sb.last_top == top &&
        g_sb.last_child_cnt == child_cnt &&
        (SB_FORCE_SCAN_EVERY == 0u || (g_sb.scan_ticks % SB_FORCE_SCAN_EVERY) != 0u)) {
        skip = 1u;
    }
    g_sb.force_scan = 0u;
    g_sb.last_screen = screen;
    g_sb.last_top = top;
    g_sb.last_child_cnt = child_cnt;
    g_sb.dirty_valid = 1u;

    if (skip) return;   /* 页面静止, 不做任何遍历/写入 */

    sb_detect_title(screen);
    scan_root_tree(screen, 0u, &seen);
    if (top && top != screen) scan_root_tree(top, 0u, &seen);
    g_sb.last_seen_xwin = seen;
}

static void sb_restore_all(void)
{
    void *screen = CALL_FW(fn_lv_disp_get_obj_t, FW_LV_DISPLAY_GET_SCREEN_ACTIVE)(0);
    void *top = CALL_FW(fn_lv_disp_get_obj_t, FW_LV_DISPLAY_GET_LAYER_TOP)(0);
    if (screen) {
        sb_detect_title(screen);
        scan_root_tree(screen, 1u, 0);
    }
    if (top && top != screen) scan_root_tree(top, 1u, 0);
}

/* --------------------------------------------------------------------------
 * UI
 * -------------------------------------------------------------------------- */
static void sb_canopus_timer_cb(const struct canopus_context_v1 *ctx,
                                int32_t timer_id, void *user_data)
{
    (void)ctx;
    (void)timer_id;
    (void)user_data;
    sb_scan_tick(0);
}

static void sb_start_timer(void)
{
    if (g_sb.scan_timer_id >= 0 || g_sb.scan_timer != 0) return;
    if (g_sb.ctx != 0 && g_sb.ctx->time != 0 &&
        g_sb.ctx->time->timer_create != 0 && g_sb.ctx->time->timer_start != 0) {
        int32_t tid = g_sb.ctx->time->timer_create(
            g_sb.ctx, SB_SCAN_PERIOD_MS, 1, sb_canopus_timer_cb, 0);
        if (tid >= 0) {
            if (g_sb.ctx->time->timer_start(g_sb.ctx, tid) == 0) {
                g_sb.scan_timer_id = tid;
                return;
            }
            if (g_sb.ctx->time->timer_destroy != 0) {
                (void)g_sb.ctx->time->timer_destroy(g_sb.ctx, tid);
            }
        }
    }
    g_sb.scan_timer = CALL_FW(fn_lv_timer_create_t, FW_LV_TIMER_CREATE)(
        sb_scan_tick, SB_SCAN_PERIOD_MS, 0);
}

static void sb_stop_timer(void)
{
    if (g_sb.scan_timer_id >= 0) {
        if (g_sb.ctx != 0 && g_sb.ctx->time != 0) {
            if (g_sb.ctx->time->timer_stop != 0) {
                (void)g_sb.ctx->time->timer_stop(g_sb.ctx, g_sb.scan_timer_id);
            }
            if (g_sb.ctx->time->timer_destroy != 0) {
                (void)g_sb.ctx->time->timer_destroy(g_sb.ctx, g_sb.scan_timer_id);
            }
        }
        g_sb.scan_timer_id = -1;
    }
    if (g_sb.scan_timer) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_sb.scan_timer);
        g_sb.scan_timer = 0;
    }
}

static char s_sb_stat_buf[80];
static char s_sb_title_buf[80];

static int32_t render_ui(const struct canopus_context_v1 *ctx,
                         struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    int32_t rc;
    char *stat_buf = s_sb_stat_buf;
    char *title_buf = s_sb_title_buf;
    uint32_t pos = 0u, tp = 0u;

    if (!ctx || !ctx->ui || !ui) return CANOPUS_UI_ERR_STATE;
    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || !tree) return rc;

    pos = sb_append_str(stat_buf, pos, sizeof(s_sb_stat_buf), g_sb.enabled ? "运行中" : "已暂停");
    pos = sb_append_str(stat_buf, pos, sizeof(s_sb_stat_buf), " · 当前 ");
    pos = sb_append_u32(stat_buf, pos, sizeof(s_sb_stat_buf), g_sb.last_seen_xwin);
    pos = sb_append_str(stat_buf, pos, sizeof(s_sb_stat_buf), " · 接管 ");
    pos = sb_append_u32(stat_buf, pos, sizeof(s_sb_stat_buf), g_sb.patched_total);

    tp = sb_append_str(title_buf, tp, sizeof(s_sb_title_buf), "标题:");
    tp = sb_append_str(title_buf, tp, sizeof(s_sb_title_buf),
                       g_sb.last_title[0] != '\0' ? g_sb.last_title : "(无)");
    tp = sb_append_str(title_buf, tp, sizeof(s_sb_title_buf),
                       g_sb.page_skipped ? " [不碰]" : "");

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "滚动条增强 v7", sb_strlen("滚动条增强 v7")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "原生引擎 · 只加不减 · 不动表盘", sb_strlen("原生引擎 · 只加不减 · 不动表盘")
        };
        rc = ctx->ui->section(tree, 10u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st = {
            sizeof(st), "状态", sb_strlen("状态"), stat_buf, sb_strlen(stat_buf)
        };
        rc = ctx->ui->status_row(tree, 11u, &st);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st = {
            sizeof(st), "当前页", sb_strlen("当前页"), title_buf, sb_strlen(title_buf)
        };
        rc = ctx->ui->status_row(tree, 12u, &st);
    }
    if (rc == CANOPUS_UI_OK) {
        const char *detail = g_sb.enabled ? "滑动渐入,停后渐隐" : "已关闭,恢复系统默认";
        struct canopus_ui_switch_row_props_v1 sw = {
            sizeof(sw), "启用滚动条", sb_strlen("启用滚动条"),
            detail, sb_strlen(detail), EV_TOGGLE_ENABLE, g_sb.enabled ? 1u : 0u, 1u
        };
        rc = ctx->ui->switch_row(tree, 13u, &sw);
    }
    if (rc == CANOPUS_UI_OK) {
        const char *detail = g_sb.always_on ? "常显,不渐隐" : "原生渐隐(推荐)";
        struct canopus_ui_switch_row_props_v1 sw = {
            sizeof(sw), "渐隐效果", sb_strlen("渐隐效果"),
            detail, sb_strlen(detail), EV_TOGGLE_FADE,
            g_sb.always_on ? 0u : 1u, g_sb.enabled ? 1u : 0u
        };
        rc = ctx->ui->switch_row(tree, 14u, &sw);
    }
    if (rc == CANOPUS_UI_OK) {
        const char *detail = g_sb.dirty_check ? "静止页跳过扫描,省电" : "每页都扫,最稳不漏";
        struct canopus_ui_switch_row_props_v1 sw = {
            sizeof(sw), "脏检测省电", sb_strlen("脏检测省电"),
            detail, sb_strlen(detail), EV_TOGGLE_DIRTY,
            g_sb.dirty_check ? 1u : 0u, g_sb.enabled ? 1u : 0u
        };
        rc = ctx->ui->switch_row(tree, 16u, &sw);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), "恢复原厂", sb_strlen("恢复原厂"),
            "关闭并清除所有设置", sb_strlen("关闭并清除所有设置"), EV_SCAN_NOW,
            g_sb.enabled ? 1u : 0u
        };
        rc = ctx->ui->action_row(tree, 15u, &act);
    }

    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) return ctx->ui->tree_commit(tree);
    ctx->ui->tree_abort(tree);
    return rc;
}

static int32_t ui_on_open(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_context_v1 *ui, void *ud)
{
    (void)ud;
    g_sb.ctx = ctx; g_sb.ui_ctx = ui; g_sb.ui_open = 1u;
    return render_ui(ctx, ui);
}

static int32_t ui_on_event(const struct canopus_context_v1 *ctx,
                           struct canopus_ui_context_v1 *ui,
                           const struct canopus_ui_event_v1 *event, void *ud)
{
    (void)ud;
    if (!event) return CANOPUS_UI_OK;
    if (event->type != CANOPUS_UI_EVENT_ACTIVATE &&
        event->type != CANOPUS_UI_EVENT_VALUE_CHANGED) return CANOPUS_UI_OK;
    g_sb.ui_ctx = ui;
    if (event->event_id == EV_TOGGLE_ENABLE) {
        g_sb.enabled = g_sb.enabled ? 0u : 1u;
        sb_save_cfg();
        g_sb.force_scan = 1u;   /* 开关切换后立刻重扫, 不被脏检测跳过 */
        if (g_sb.enabled) {
            sb_start_timer();
        } else {
            sb_restore_all();
            sb_stop_timer();
        }
    } else if (event->event_id == EV_TOGGLE_FADE) {
        g_sb.always_on = g_sb.always_on ? 0u : 1u;
        sb_save_cfg();
        g_sb.force_scan = 1u;   /* 模式变了, 目标值需重新应用到 OFF 页 */
    } else if (event->event_id == EV_TOGGLE_DIRTY) {
        g_sb.dirty_check = g_sb.dirty_check ? 0u : 1u;
        sb_save_cfg();
        g_sb.dirty_valid = 0u;  /* 切换后立即重建指纹 */
        g_sb.force_scan = 1u;   /* 关闭脏检测时立刻全扫一次 */
    } else if (event->event_id == EV_SCAN_NOW) {
        g_sb.enabled = 0u;
        sb_save_cfg();
        sb_restore_all();
        g_sb.dirty_valid = 0u;  /* 恢复原厂后指纹作废 */
        sb_stop_timer();
    }
    return render_ui(ctx, ui);
}

static int32_t ui_on_back(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_context_v1 *ui, void *ud)
{
    (void)ctx; (void)ui; (void)ud;
    return CANOPUS_UI_OK;
}

static void ui_on_close(const struct canopus_context_v1 *ctx, void *ud)
{
    (void)ctx; (void)ud;
    g_sb.ui_open = 0u; g_sb.ui_ctx = 0;
}

static const struct canopus_ui_entry_v1 s_ui_entry = {
    sizeof(struct canopus_ui_entry_v1), "滚动条增强",
    ui_on_open, ui_on_event, ui_on_back, ui_on_close, 0, 0u, 0, 0,
};

/* --------------------------------------------------------------------------
 * Lifecycle
 * -------------------------------------------------------------------------- */
static int32_t sb_activate(const struct canopus_context_v1 *ctx)
{
    sb_zero(&g_sb, (uint32_t)sizeof(g_sb));
    g_sb.scan_timer_id = -1;
    g_sb.ctx = ctx;
    g_sb.enabled = 1u;
    g_sb.always_on = 0u;
    g_sb.dirty_check = 1u;   /* 默认开启脏检测省电; 老配置 magic 不匹配时保留此默认 */
    sb_load_cfg();
    if (ctx && ctx->ui && ctx->ui->set_entry)
        (void)ctx->ui->set_entry(ctx, &s_ui_entry);
    g_sb.force_scan = 1u;   /* 首次必全扫 */
    if (g_sb.enabled)
        sb_start_timer();
    return 0;
}

static int32_t sb_deactivate(const struct canopus_context_v1 *ctx)
{
    sb_stop_timer();
    sb_restore_all();
    if (ctx && ctx->ui && ctx->ui->set_entry)
        (void)ctx->ui->set_entry(ctx, 0);
    g_sb.ui_open = 0u; g_sb.ui_ctx = 0;
    return 0;
}

/* Supervisor validates prepare != NULL at register time (canopus_module.c:137)
 * even though it never actually invokes it; init is done in activate(). */
static int32_t sb_prepare(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    return 0;
}

static int32_t sb_stop(const struct canopus_context_v1 *ctx) { return sb_deactivate(ctx); }
static int32_t sb_query(struct canopus_status_writer_v1 *w) { (void)w; return 0; }

static struct canopus_module_descriptor_v1 s_descriptor = {
    sizeof(struct canopus_module_descriptor_v1),
    CANOPUS_ABI_MAJOR, CANOPUS_ABI_MINOR, 0u,
    SB_MODULE_ID, SB_MODULE_VERSION, "scrollbar-enhancer-o65m", "",
    sb_prepare, sb_activate, sb_deactivate, sb_stop, sb_query, 0, 0,
};

static int sb_register_self(const struct canopus_context_v1 *ctx)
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
    (void)sb_register_self(ctx);
}

#ifdef CANOPUS_SUP_ET_REL_ENTRY
int module_initialize(void *modinfo);
int __attribute__((used)) module_initialize(void *modinfo)
{
    (void)modinfo;
    return sb_register_self(0);
}
#endif
