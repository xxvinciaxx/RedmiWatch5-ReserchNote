/*
 * cpu_freq.c (v2.0.0) — Standalone Native cpufreq_qos CPU Frequency Module
 * Target: REDMI Watch 5 eSIM (miwear.watch.o65m, FW 3.110.078)
 *
 * 100% standalone Canopus module — zero firmware ui_boost.wasm required:
 *   - Supports 200 / 250 / 500 MHz (native kernel cpufreq_qos, 100% eSIM-safe).
 *   - Legacy 333 MHz config entries in `/data/cpu_freq_mode` map cleanly to 250 MHz.
 *   - Two trigger policies persisted to `/data/cpu_freq_mode`:
 *       * dynamic (default): native 1.8 s pre-boost on screen wake, then releases to 200 MHz.
 *       * always: holds selected tier for the entire screen-on session via cpufreq_qos,
 *         releasing immediately on CANOPUS_BUS_TOPIC_SCREEN screen-off / AOD or module stop.
 *   - Foreground LVGL timer (`ctx->time->timer_create`, NOT background) suspends
 *     automatically during screen-off (0 wakes) and acts as a wake fallback + deadline guard.
 *   - Reads live `/proc/dvfs/clk_ap_main` ("Freq" key first).
 */

#include "canopus_module_entry.h"
#include "canopus_ui.h"
#include "canopus_target_config.h"
#include "canopus_veneer.h"

#define CPU_FREQ_MODULE_ID      "cpu_freq"
#define CPU_FREQ_MODULE_VERSION "2.0.0"

/* Verified NuttX VFS open() flags on o65m (NOT Linux values). */
#define NUTTX_O_RDONLY 0x0001
#define NUTTX_O_WRONLY 0x0002
#define NUTTX_O_CREAT  0x0004
#define NUTTX_O_TRUNC  0x0020

#define CFG_PATH       "/data/cpu_freq_mode"
#define CLK_AP_PATH    "/proc/dvfs/clk_ap_main"

#define FG_TIMER_PERIOD_MS 250u
#define FG_WAKE_GAP_MS     1200u
#define NATIVE_HOLD_MS     1800u

/* Verified o65m FW 3.110.078 Thumb cpufreq_qos kernel APIs (vela_ap.bin) */
#define FW_CPUFREQ_POLICY_GET      0x605cf779u
#define FW_CPUFREQ_QOS_ADD_REQ     0x605cf89du
#define FW_CPUFREQ_QOS_UPDATE_REQ  0x605cf8f5u
#define FW_CPUFREQ_QOS_REMOVE_REQ  0x605cf925u

typedef void *(*fn_cpufreq_policy_get_t)(void);
typedef void *(*fn_cpufreq_qos_add_t)(void *, uint32_t, uint32_t);
typedef int (*fn_cpufreq_qos_upd_t)(void *, uint32_t, uint32_t);
typedef int (*fn_cpufreq_qos_rmv_t)(void *);

enum {
    TIER_200 = 200u,
    TIER_250 = 250u,
    TIER_500 = 500u,
};

enum {
    POLICY_DYNAMIC = 0u,
    POLICY_ALWAYS  = 1u,
};

enum {
    EV_TIER_200 = 1u,
    EV_TIER_250 = 2u,
    EV_TIER_500 = 4u,
    EV_POLICY   = 5u,
    EV_REFRESH  = 6u,
};

static struct {
    uint32_t tier_mhz;
    uint32_t policy;
    uint32_t live_mhz;
    uint8_t  screen_on;
    int32_t  fg_timer_id;
    int32_t  screen_sub_id;
    uint32_t last_fg_ms;
    void    *qos_req;
    uint32_t qos_mhz;
    uint32_t qos_deadline_ms;
    uint32_t native_boosts;
} s_state = {
    TIER_500,
    POLICY_DYNAMIC,
    0u,
    1u,
    -1,
    -1,
    0u,
    0,
    TIER_200,
    0u,
    0u,
};

typedef int (*nuttx_open_fn)(const char *, int, ...);

static int sys_open(const char *path, int oflag, int mode)
{
    nuttx_open_fn fn = (nuttx_open_fn)(uintptr_t)CANOPUS_SUP_NUTTX_OPEN;
    return fn(path, oflag, mode);
}

static uint32_t str_len(const char *s)
{
    uint32_t n = 0u;
    while (s[n] != '\0') n++;
    return n;
}

static uint32_t append_str(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    while (src[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = src[i++];
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static uint32_t append_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
{
    char digits[12];
    uint32_t n = 0u;
    do {
        digits[n++] = (char)('0' + (val % 10u));
        val /= 10u;
    } while (val != 0u);
    while (n > 0u && pos + 1u < cap) {
        dst[pos++] = digits[--n];
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static int str_contains(const char *hay, uint32_t hay_len, const char *needle)
{
    uint32_t nlen = str_len(needle);
    uint32_t i, j;
    if (nlen == 0u || hay_len < nlen) return 0;
    for (i = 0u; i + nlen <= hay_len; i++) {
        int ok = 1;
        for (j = 0u; j < nlen; j++) {
            if (hay[i + j] != needle[j]) {
                ok = 0;
                break;
            }
        }
        if (ok) return 1;
    }
    return 0;
}

static int parse_first_u32(const char *buf, uint32_t len, uint32_t *out)
{
    uint32_t i = 0u;
    while (i < len && (buf[i] < '0' || buf[i] > '9')) i++;
    if (i >= len) return 0;
    {
        uint32_t v = 0u;
        while (i < len && buf[i] >= '0' && buf[i] <= '9') {
            v = v * 10u + (uint32_t)(buf[i] - '0');
            i++;
        }
        *out = v;
        return 1;
    }
}

static int parse_key_u32(const char *buf, uint32_t len, const char *key, uint32_t *out)
{
    uint32_t klen = str_len(key);
    uint32_t i, j;
    if (klen == 0u || len < klen) return 0;
    for (i = 0u; i + klen < len; i++) {
        int ok = 1;
        for (j = 0u; j < klen; j++) {
            if (buf[i + j] != key[j]) {
                ok = 0;
                break;
            }
        }
        if (!ok) continue;
        return parse_first_u32(buf + i + klen, len - (i + klen), out);
    }
    return 0;
}

static int read_small_file(const char *path, char *buf, uint32_t cap)
{
    int fd;
    uint32_t total = 0u;
    if (cap < 2u) return -1;
    fd = sys_open(path, NUTTX_O_RDONLY, 0);
    if (fd < 0) return -1;
    while (total + 1u < cap) {
        int n = canopus_fw_read(fd, buf + total, cap - 1u - total);
        if (n <= 0) break;
        total += (uint32_t)n;
    }
    (void)canopus_fw_close(fd);
    buf[total] = '\0';
    return (int)total;
}

static int write_small_file(const char *path, const char *data, uint32_t len)
{
    int fd = sys_open(path, NUTTX_O_WRONLY | NUTTX_O_CREAT | NUTTX_O_TRUNC, 0644);
    uint32_t off = 0u;
    if (fd < 0) return -1;
    while (off < len) {
        int w = canopus_fw_write(fd, data + off, len - off);
        if (w <= 0) {
            (void)canopus_fw_close(fd);
            return -1;
        }
        off += (uint32_t)w;
    }
    (void)canopus_fw_close(fd);
    return 0;
}

static void load_config(void)
{
    char buf[96];
    int n = read_small_file(CFG_PATH, buf, sizeof(buf));
    uint32_t v = 0u;
    if (n <= 0) {
        s_state.tier_mhz = TIER_500;
        s_state.policy = POLICY_DYNAMIC;
        return;
    }
    if (parse_first_u32(buf, (uint32_t)n, &v)) {
        if (v == TIER_200 || v == TIER_250 || v == TIER_500) {
            s_state.tier_mhz = v;
        } else if (v == 333u) {
            /* Legacy eSIM-unsafe 333 MHz entry from ui_boost -> map to eSIM-safe 250 MHz */
            s_state.tier_mhz = TIER_250;
        }
    }
    s_state.policy = str_contains(buf, (uint32_t)n, "always") ? POLICY_ALWAYS : POLICY_DYNAMIC;
}

static void save_config(void)
{
    char buf[48];
    uint32_t pos = 0u;
    pos = append_u32(buf, pos, sizeof(buf), s_state.tier_mhz);
    pos = append_str(buf, pos, sizeof(buf),
                     s_state.policy == POLICY_ALWAYS ? " always\n" : " dynamic\n");
    (void)write_small_file(CFG_PATH, buf, pos);
}

static uint32_t now_monotonic_ms(const struct canopus_context_v1 *ctx)
{
    if (ctx != 0 && ctx->time != 0 && ctx->time->monotonic_ms != 0) {
        return ctx->time->monotonic_ms(ctx);
    }
    return 0u;
}

static void native_qos_release(void)
{
    if (s_state.qos_req != 0) {
        fn_cpufreq_qos_rmv_t rmv = (fn_cpufreq_qos_rmv_t)(uintptr_t)FW_CPUFREQ_QOS_REMOVE_REQ;
        (void)rmv(s_state.qos_req);
        s_state.qos_req = 0;
    }
    s_state.qos_mhz = TIER_200;
    s_state.qos_deadline_ms = 0u;
}

static void native_qos_set(uint32_t mhz, uint32_t now_ms, uint32_t hold_ms)
{
    uint32_t min_khz;
    if (mhz != TIER_250 && mhz != TIER_500) {
        native_qos_release();
        return;
    }
    min_khz = mhz * 1000u;
    if (s_state.qos_req != 0) {
        if (s_state.qos_mhz != mhz) {
            fn_cpufreq_qos_upd_t upd = (fn_cpufreq_qos_upd_t)(uintptr_t)FW_CPUFREQ_QOS_UPDATE_REQ;
            if (upd(s_state.qos_req, min_khz, 500000u) == 0) {
                s_state.qos_mhz = mhz;
                s_state.native_boosts++;
            }
        }
    } else {
        fn_cpufreq_policy_get_t get_pol = (fn_cpufreq_policy_get_t)(uintptr_t)FW_CPUFREQ_POLICY_GET;
        fn_cpufreq_qos_add_t add = (fn_cpufreq_qos_add_t)(uintptr_t)FW_CPUFREQ_QOS_ADD_REQ;
        void *pol = get_pol();
        if (pol != 0) {
            void *req = add(pol, min_khz, 500000u);
            if (req != 0) {
                s_state.qos_req = req;
                s_state.qos_mhz = mhz;
                s_state.native_boosts++;
            }
        }
    }
    if (s_state.qos_req != 0) {
        s_state.qos_deadline_ms = (hold_ms > 0u) ? (now_ms + hold_ms) : 0u;
    }
}

static void apply_active_policy(const struct canopus_context_v1 *ctx, int is_wake)
{
    if (!s_state.screen_on || (s_state.tier_mhz != TIER_250 && s_state.tier_mhz != TIER_500)) {
        native_qos_release();
        return;
    }
    if (s_state.policy == POLICY_ALWAYS) {
        native_qos_set(s_state.tier_mhz, now_monotonic_ms(ctx), 0u);
    } else if (is_wake) {
        native_qos_set(s_state.tier_mhz, now_monotonic_ms(ctx), NATIVE_HOLD_MS);
    }
}

/*
 * Foreground LVGL timer callback:
 * Suspends automatically while screen is OFF (0 wakes). Handles wake fallback
 * detection, continuous always-on enforcement while awake, and bounded 1.8 s
 * dynamic pre-boost expiration.
 */
static void on_fg_tick(const struct canopus_context_v1 *ctx, int32_t timer_id, void *user_data)
{
    uint32_t now;
    (void)timer_id;
    (void)user_data;
    if (ctx == 0 || ctx->time == 0 || ctx->time->monotonic_ms == 0) return;
    now = ctx->time->monotonic_ms(ctx);
    if (s_state.last_fg_ms != 0u && (now - s_state.last_fg_ms) >= FG_WAKE_GAP_MS) {
        s_state.screen_on = 1u;
        apply_active_policy(ctx, 1);
    } else if (s_state.policy == POLICY_ALWAYS) {
        if (s_state.screen_on && (s_state.tier_mhz == TIER_250 || s_state.tier_mhz == TIER_500)) {
            if (s_state.qos_req == 0 || s_state.qos_mhz != s_state.tier_mhz ||
                s_state.qos_deadline_ms != 0u) {
                native_qos_set(s_state.tier_mhz, now, 0u);
            }
        } else if (s_state.qos_req != 0) {
            native_qos_release();
        }
    } else if (s_state.qos_req != 0 && s_state.qos_deadline_ms != 0u &&
               (int32_t)(now - s_state.qos_deadline_ms) >= 0) {
        native_qos_release();
    }
    s_state.last_fg_ms = now;
}

static void on_screen_state(const struct canopus_context_v1 *ctx, const char *topic,
                            const void *payload, uint32_t len, void *user_data)
{
    uint8_t st;
    (void)topic;
    (void)user_data;
    if (payload == 0 || len < 1u) return;
    st = ((const uint8_t *)payload)[0];
    if (st == CANOPUS_SCREEN_ON) {
        s_state.screen_on = 1u;
        apply_active_policy(ctx, 1);
    } else {
        /* Release native cpufreq_qos immediately on screen-off / AOD so sleep
         * never leaks a 250/500 MHz vote across suspend. */
        s_state.screen_on = 0u;
        native_qos_release();
    }
}

static void start_fg_wake_timer(const struct canopus_context_v1 *ctx)
{
    if (ctx == 0) return;
    if (s_state.screen_sub_id < 0 && ctx->bus != 0 && ctx->bus->subscribe != 0) {
        s_state.screen_sub_id = ctx->bus->subscribe(
            ctx, CANOPUS_BUS_TOPIC_SCREEN, on_screen_state, 0);
    }
    if (ctx->time == 0 || ctx->time->timer_create == 0 ||
        ctx->time->timer_start == 0) {
        return;
    }
    if (s_state.fg_timer_id >= 0) return;
    s_state.last_fg_ms = now_monotonic_ms(ctx);
    s_state.fg_timer_id = ctx->time->timer_create(ctx, FG_TIMER_PERIOD_MS, 1, on_fg_tick, 0);
    if (s_state.fg_timer_id >= 0) {
        (void)ctx->time->timer_start(ctx, s_state.fg_timer_id);
    }
}

static void stop_fg_wake_timer(const struct canopus_context_v1 *ctx)
{
    if (s_state.screen_sub_id >= 0) {
        if (ctx != 0 && ctx->bus != 0 && ctx->bus->unsubscribe != 0) {
            (void)ctx->bus->unsubscribe(ctx, s_state.screen_sub_id);
        }
        s_state.screen_sub_id = -1;
    }
    if (s_state.fg_timer_id >= 0) {
        if (ctx != 0 && ctx->time != 0) {
            if (ctx->time->timer_stop != 0) {
                (void)ctx->time->timer_stop(ctx, s_state.fg_timer_id);
            }
            if (ctx->time->timer_destroy != 0) {
                (void)ctx->time->timer_destroy(ctx, s_state.fg_timer_id);
            }
        }
        s_state.fg_timer_id = -1;
    }
    s_state.last_fg_ms = 0u;
    s_state.screen_on = 0u;
    native_qos_release();
}

static void refresh_telemetry(void)
{
    char buf[160];
    int n;
    uint32_t raw = 0u;

    s_state.live_mhz = 0u;
    n = read_small_file(CLK_AP_PATH, buf, sizeof(buf));
    if (n > 0 && (parse_key_u32(buf, (uint32_t)n, "Freq", &raw) ||
                  parse_first_u32(buf, (uint32_t)n, &raw))) {
        if (raw >= 1000000u) {
            s_state.live_mhz = (raw + 500000u) / 1000000u;
        } else if (raw >= 1000u) {
            s_state.live_mhz = (raw + 500u) / 1000u;
        } else {
            s_state.live_mhz = raw;
        }
    }
}

static void trigger_haptic(const struct canopus_context_v1 *ctx)
{
    if (ctx != 0 && ctx->haptics != 0 && ctx->haptics->vibrate_preset != 0) {
        (void)ctx->haptics->vibrate_preset(ctx, CANOPUS_HAPTIC_CLICK);
    }
}

static int32_t add_status(const struct canopus_context_v1 *ctx, struct canopus_ui_tree_v1 *tree,
                          uint32_t key, const char *label, const char *value)
{
    struct canopus_ui_status_row_props_v1 props = {
        sizeof(props), label, str_len(label), value, str_len(value)
    };
    return ctx->ui->status_row(tree, key, &props);
}

static int32_t add_radio(const struct canopus_context_v1 *ctx, struct canopus_ui_tree_v1 *tree,
                         uint32_t key, const char *label, const char *detail,
                         uint32_t event_id, int selected)
{
    uint32_t flags = CANOPUS_UI_NODE_FLAG_ENABLED | CANOPUS_UI_NODE_FLAG_VISIBLE |
                     (selected ? CANOPUS_UI_NODE_FLAG_SELECTED : 0u);
    struct canopus_ui_component_props_v1 props = {
        sizeof(props), label, str_len(label), detail, str_len(detail),
        event_id, flags, 0, 0, 0, 1, 0u
    };
    return ctx->ui->component(tree, key, CANOPUS_UI_NODE_RADIO_ROW, &props);
}

static int32_t add_action(const struct canopus_context_v1 *ctx, struct canopus_ui_tree_v1 *tree,
                          uint32_t key, const char *label, const char *detail, uint32_t event_id)
{
    struct canopus_ui_action_row_props_v1 props = {
        sizeof(props), label, str_len(label), detail, str_len(detail), event_id, 1u
    };
    return ctx->ui->action_row(tree, key, &props);
}

static int32_t render(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    char live_str[32];
    char engine_str[40];
    uint32_t pos;
    int32_t rc;

    if (s_state.live_mhz > 0u) {
        pos = 0u;
        pos = append_u32(live_str, pos, sizeof(live_str), s_state.live_mhz);
        (void)append_str(live_str, pos, sizeof(live_str), " MHz");
    } else {
        (void)append_str(live_str, 0u, sizeof(live_str), "读取失败");
    }

    pos = 0u;
    if (s_state.qos_req != 0) {
        pos = append_str(engine_str, pos, sizeof(engine_str), "原生QoS (");
        pos = append_u32(engine_str, pos, sizeof(engine_str), s_state.qos_mhz);
        (void)append_str(engine_str, pos, sizeof(engine_str),
                         s_state.policy == POLICY_ALWAYS ? "M 常驻)" : "M 生效)");
    } else {
        (void)append_str(engine_str, 0u, sizeof(engine_str), "原生QoS (200M 待机)");
    }

    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK) return rc;

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "CPU 频率", str_len("CPU 频率")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }

    /* Section 1: Live Status */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "实时状态 v2.0.0", str_len("实时状态 v2.0.0")
        };
        rc = ctx->ui->section(tree, 2u, &sec);
    }
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 3u, "当前 AP 频率", live_str);
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 4u, "调频引擎", engine_str);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    /* Section 2: Wake Frequency Tier Selection */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "唤醒频率档位", str_len("唤醒频率档位")
        };
        rc = ctx->ui->section(tree, 5u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_radio(ctx, tree, 6u, "200 MHz 原厂", "650mV · 省电/支持eSIM",
                       EV_TIER_200, s_state.tier_mhz == TIER_200);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_radio(ctx, tree, 7u, "250 MHz 均衡", "700mV · 流畅/支持eSIM",
                       EV_TIER_250, s_state.tier_mhz == TIER_250);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_radio(ctx, tree, 9u, "500 MHz 满血", "800mV · 默认/支持eSIM",
                       EV_TIER_500, s_state.tier_mhz == TIER_500);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    /* Section 3: Trigger Policy & Manual Refresh */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "触发策略", str_len("触发策略")
        };
        rc = ctx->ui->section(tree, 10u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        const char *detail = (s_state.policy == POLICY_ALWAYS)
            ? "亮屏持续锁定档位，息屏即释放"
            : "亮屏预提频1.8s，静止自动回落";
        struct canopus_ui_switch_row_props_v1 sw = {
            sizeof(sw), "亮屏常驻高频", str_len("亮屏常驻高频"),
            detail, str_len(detail),
            EV_POLICY, s_state.policy == POLICY_ALWAYS ? 1u : 0u, 1u
        };
        rc = ctx->ui->switch_row(tree, 11u, &sw);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 12u, "刷新当前频率", "重新读取 /proc/dvfs", EV_REFRESH);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree); /* page */
    if (rc == CANOPUS_UI_OK) return ctx->ui->tree_commit(tree);
    ctx->ui->tree_abort(tree);
    return rc;
}

static int32_t on_open(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui,
                       void *user_data)
{
    (void)user_data;
    load_config();
    refresh_telemetry();
    return render(ctx, ui);
}

static int32_t on_event(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui,
                        const struct canopus_ui_event_v1 *event, void *user_data)
{
    int changed = 0;
    (void)user_data;

    if (event->type != CANOPUS_UI_EVENT_ACTIVATE &&
        event->type != CANOPUS_UI_EVENT_VALUE_CHANGED) {
        return CANOPUS_UI_OK;
    }

    switch (event->event_id) {
    case EV_TIER_200:
        s_state.tier_mhz = TIER_200;
        changed = 1;
        break;
    case EV_TIER_250:
        s_state.tier_mhz = TIER_250;
        changed = 1;
        break;
    case EV_TIER_500:
        s_state.tier_mhz = TIER_500;
        changed = 1;
        break;
    case EV_POLICY:
        s_state.policy = (s_state.policy == POLICY_ALWAYS) ? POLICY_DYNAMIC : POLICY_ALWAYS;
        changed = 1;
        break;
    case EV_REFRESH:
        break;
    default:
        return CANOPUS_UI_ERR_ARGUMENT;
    }

    if (changed) {
        s_state.screen_on = 1u;
        save_config();
        apply_active_policy(ctx, 1);
        trigger_haptic(ctx);
    }
    refresh_telemetry();
    return render(ctx, ui);
}

static int32_t on_back(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui,
                       void *user_data)
{
    (void)ctx;
    (void)ui;
    (void)user_data;
    return 1;
}

static void on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)ctx;
    (void)user_data;
}

/* Keep label < CANOPUS_UI_ENTRY_LABEL_MAX (24 bytes UTF-8). */
static const struct canopus_ui_entry_v1 s_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "CPU 频率调节",
    on_open,
    on_event,
    on_back,
    on_close,
    0,
    0,
    0,
    0,
};

static int32_t mod_prepare(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    load_config();
    return 0;
}

static int32_t mod_activate(const struct canopus_context_v1 *ctx)
{
    int32_t rc;
    if (ctx->ui == 0) return -1;
    load_config();
    s_state.screen_on = 1u;
    rc = ctx->ui->set_entry(ctx, &s_entry);
    if (rc == 0) {
        start_fg_wake_timer(ctx);
        apply_active_policy(ctx, 1);
    }
    return rc;
}

static int32_t mod_deactivate(const struct canopus_context_v1 *ctx)
{
    stop_fg_wake_timer(ctx);
    if (ctx->ui != 0) {
        (void)ctx->ui->set_entry(ctx, 0);
    }
    return 0;
}

static int32_t mod_stop(const struct canopus_context_v1 *ctx)
{
    return mod_deactivate(ctx);
}

static int32_t mod_query(struct canopus_status_writer_v1 *writer)
{
    (void)writer;
    return 0;
}

static const struct canopus_module_descriptor_v1 s_descriptor = {
    sizeof(struct canopus_module_descriptor_v1),
    CANOPUS_ABI_MAJOR,
    CANOPUS_ABI_MINOR,
    0u,
    CPU_FREQ_MODULE_ID,
    CPU_FREQ_MODULE_VERSION,
    "o65m-cpu-freq",
    CANOPUS_TARGET_ID,
    mod_prepare,
    mod_activate,
    mod_deactivate,
    mod_stop,
    mod_query,
    0,
    0,
};

CANOPUS_MODULE_ENTRY(s_descriptor)
