/*
 * core_notify_bridge.inc.c — Embedded Delegated QuickApp Notification & Pill Bridge for o65m_core
 * Source: notify-bridge-o65m v0.1.1 (unified into o65m_core v1.0.0 with direct C call to mvg_api_show_pill_ex)
 */
#ifndef FW_NUTTX_OPENDIR
#define FW_NUTTX_OPENDIR        UINT32_C(0x605F5D05)
#endif
#ifndef FW_NUTTX_READDIR
#define FW_NUTTX_READDIR        UINT32_C(0x605F5D6D)
#endif
#ifndef FW_NUTTX_CLOSEDIR
#define FW_NUTTX_CLOSEDIR       UINT32_C(0x605F5D41)
#endif
#ifndef FW_NUTTX_CLOCK_GETTIME
#define FW_NUTTX_CLOCK_GETTIME  UINT32_C(0x605C0475)
#endif
#ifndef FW_SCREEN_TURN_ON
#define FW_SCREEN_TURN_ON       UINT32_C(0x60F0BB01)
#endif
#ifndef FW_QUICKAPP_LAUNCH_APP
#define FW_QUICKAPP_LAUNCH_APP  UINT32_C(0x60A49E85)
#endif

#ifndef CALL_FW
#define CALL_FW(fn_t, addr) ((fn_t)(uintptr_t)(addr))
#endif

typedef void *(*fn_opendir_t)(const char *path);
typedef const uint8_t *(*fn_readdir_t)(void *dirp);
typedef int (*fn_closedir_t)(void *dirp);
typedef int (*fn_clock_gettime_t)(uint32_t clk_id, void *ts);
typedef int (*fn_screen_turn_on_t)(const char *tag, uint32_t source);
typedef int (*fn_quickapp_launch_app_t)(const char *pkg_name, const uint8_t *fp_20b);

/* NuttX ARMv8-M o65m timespec: 64-bit tv_sec + 32-bit tv_nsec (12 bytes) */
typedef struct {
    int64_t tv_sec;
    int32_t tv_nsec;
} nb_timespec_t;

/* --------------------------------------------------------------------------
 * Constants & Quotas
 * -------------------------------------------------------------------------- */
#define NB_VERSION_STR          "0.1.3"
#define NB_QA_FILES_ROOT        "/data/quickapp/files"
#define NB_GLOBAL_IPC_DIR       "/data/canopus/m.o65m_core"
#define NB_CMD_FILENAME         "notify_cmd.json"
#define NB_STATUS_FILENAME      "notify_status.json"
#define NB_ACTION_FILENAME      "notify_action.json"
#define NB_PERSIST_PATH         "notify_schedules.json"
#define NB_PERSIST_TMP          "notify_schedules.tmp"
#define NB_MVG_ABI_PATH         "/tmp/motion_vg.abi"

#define NB_POLL_MS              500u
#define NB_SCAN_DIV             8u      /* Check QA root stat every ~4.0s */
#define NB_SCAN_SAFETY_DIV      60u     /* Unconditional fallback full scan every ~30.0s */
#define NB_LIVE_REFRESH_DIV     2u      /* Live pill countdown tick ~1.0s */
#define NB_SEND_COOLDOWN_MS     1500u
#define NB_DT_DIR               4u

#define NB_MAX_TASKS            16u
#define NB_MAX_PER_PKG          4u
#define NB_MAX_PKG_TRACK        16u
#define NB_IPC_BUF_SIZE         2048u

#define NB_PKG_MAX              64u
#define NB_ID_MAX               36u
#define NB_TITLE_MAX            48u
#define NB_BODY_MAX             96u
#define NB_URI_MAX              96u
#define NB_PARAMS_MAX           256u

enum {
    NB_ERR_OK       = 0,
    NB_ERR_PARSE    = 1,
    NB_ERR_COOLDOWN = 2,
    NB_ERR_FULL     = 3,
    NB_ERR_NOTFOUND = 4,
    NB_ERR_STORAGE  = 5,
    NB_ERR_BLOCKED  = 6
};

enum {
    NB_KIND_NONE      = 0u,
    NB_KIND_SCHEDULE  = 1u,
    NB_KIND_LIVE_DOWN = 2u,
    NB_KIND_LIVE_UP   = 3u,
    NB_KIND_LIVE_TEXT = 4u,
    NB_KIND_LEASE     = 5u
};

enum {
    EV_TEST_PILL = 200,
    EV_CLEAR_ALL = 201
};

typedef struct {
    uint8_t  in_use;
    uint8_t  kind;
    uint8_t  wake;
    uint8_t  vibrate;
    uint8_t  fired;
    uint32_t duration_ms;
    uint32_t accent_rgb;
    int64_t  start_at;
    int64_t  fire_at;
    char     pkg[NB_PKG_MAX];
    char     id[NB_ID_MAX];
    char     title[NB_TITLE_MAX];
    char     body[NB_BODY_MAX];
    char     finish_title[NB_TITLE_MAX];
    char     finish_body[NB_BODY_MAX];
    char     action_uri[NB_URI_MAX];
    char     action_params[NB_PARAMS_MAX];
} nb_task_t;

typedef struct {
    uint8_t  in_use;
    uint32_t last_seq;
    uint32_t last_send_ms;
    char     pkg[NB_PKG_MAX];
} nb_pkg_state_t;

typedef struct {
    const struct canopus_context_v1 *ctx;
    uint8_t        prepared;
    int32_t        poll_timer_id;
    uint32_t       tick_count;
    uint32_t       qa_root_mtime;
    uint8_t        qa_root_stat_valid;
    uint32_t       action_seq;
    uint32_t       fired_count;
    uint32_t       tap_count;
    int32_t        active_pill_id;
    int32_t        active_pill_task_idx;
    uint8_t        pill_is_live;
    uint32_t       pill_open_ms;
    uint32_t       pill_timeout_ms;
    uint8_t        persist_dirty;
    nb_task_t      tasks[NB_MAX_TASKS];
    nb_pkg_state_t pkgs[NB_MAX_PKG_TRACK];
    /* Snapshot of last displayed pill target for tap-to-launch */
    char           tap_pkg[NB_PKG_MAX];
    char           tap_id[NB_ID_MAX];
    char           tap_uri[NB_URI_MAX];
    char           tap_params[NB_PARAMS_MAX];
    char           tap_sec_uri[NB_URI_MAX];
    char           tap_sec_params[NB_PARAMS_MAX];
    uint8_t        tap_sec_cancel_task;
} nb_state_t;

static nb_state_t g_nb;

/* Static .bss scratch buffers (kept off LVGL timer stack) */
static char s_ipc_buf[NB_IPC_BUF_SIZE];
static char s_path_buf[256];
static char s_out_buf[1024];
/* One escaped record including raw action params is < 1536 bytes. */
static char s_persist_buf[2048];
/* Only used while dispatching a send command on the shared UI timer. */
static char s_title[NB_TITLE_MAX], s_body[NB_BODY_MAX], s_uri[NB_URI_MAX], s_params[NB_PARAMS_MAX];

/* --------------------------------------------------------------------------
 * Freestanding string & number helpers (no libc dependency)
 * -------------------------------------------------------------------------- */
static uint32_t nb_strlen(const char *s)
{
    uint32_t n = 0u;
    if (!s) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

static int nb_streq(const char *a, const char *b)
{
    uint32_t i = 0u;
    if (!a || !b) return 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return a[i] == b[i];
}

static int nb_contains_ci(const char *hay, const char *needle)
{
    uint32_t i, j;
    if (!hay || !needle || !needle[0]) return 0;
    for (i = 0u; hay[i] != '\0'; i++) {
        for (j = 0u; needle[j] != '\0'; j++) {
            char a = hay[i + j];
            char b = needle[j];
            if (a == '\0') return 0;
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
        }
        if (needle[j] == '\0') return 1;
    }
    return 0;
}

static int nb_pkg_is_bg_blocked(const char *pkg)
{
    /* Heavy media/video players are excluded from background lease allocation */
    return nb_contains_ci(pkg, "video") || nb_contains_ci(pkg, "bili") ||
           nb_contains_ci(pkg, "player");
}

static void nb_strcopy(char *dst, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (!dst || cap == 0u) return;
    if (!src) { dst[0] = '\0'; return; }
    while (src[i] != '\0' && i + 1u < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static uint32_t nb_append_str(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (!dst || cap == 0u || pos >= cap) return pos;
    if (!src) return pos;
    while (src[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = src[i++];
    }
    dst[pos] = '\0';
    return pos;
}

static uint32_t nb_append_json_escaped(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (!dst || cap == 0u || pos >= cap || !src) return pos;
    while (src[i] != '\0' && pos + 2u < cap) {
        char c = src[i++];
        if (c == '"' || c == '\\') {
            dst[pos++] = '\\';
            dst[pos++] = c;
        } else if ((uint8_t)c >= 0x20u) {
            dst[pos++] = c;
        }
    }
    dst[pos] = '\0';
    return pos;
}

/* Pure 32-bit-register 64-bit / 10 (zero __aeabi_uldivmod/__aeabi_llsl/__aeabi_llsr) */
static uint64_t nb_u64_div10(uint64_t n, uint32_t *rem_out)
{
    uint32_t hi = (uint32_t)(n >> 32);
    uint32_t lo = (uint32_t)n;
    uint32_t q_hi = 0u;
    uint32_t q_lo = 0u;
    uint32_t r = 0u;
    int i;
    for (i = 0; i < 32; i++) {
        r = (r << 1) | (hi >> 31);
        hi <<= 1;
        q_hi <<= 1;
        if (r >= 10u) {
            r -= 10u;
            q_hi |= 1u;
        }
    }
    for (i = 0; i < 32; i++) {
        r = (r << 1) | (lo >> 31);
        lo <<= 1;
        q_lo <<= 1;
        if (r >= 10u) {
            r -= 10u;
            q_lo |= 1u;
        }
    }
    if (rem_out) *rem_out = r;
    return ((uint64_t)q_hi << 32) | (uint64_t)q_lo;
}

static uint32_t nb_append_i64(char *dst, uint32_t pos, uint32_t cap, int64_t v)
{
    char tmp[24];
    uint32_t len = 0u;
    uint64_t uv;
    if (v < 0) {
        pos = nb_append_str(dst, pos, cap, "-");
        uv = (uint64_t)(-(v + 1)) + 1u;
    } else {
        uv = (uint64_t)v;
    }
    do {
        uint32_t rem = 0u;
        uv = nb_u64_div10(uv, &rem);
        tmp[len++] = (char)('0' + rem);
    } while (uv > 0u && len < sizeof(tmp));
    while (len > 0u && pos + 1u < cap) {
        dst[pos++] = tmp[--len];
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static void nb_format_hms(char *dst, uint32_t cap, int64_t secs)
{
    uint32_t pos = 0u;
    uint32_t s;
    uint32_t h, m, r;
    if (secs <= 0) s = 0u;
    else if (secs > 359999) s = 359999u;
    else s = (uint32_t)secs;
    h = s / 3600u;
    m = (s % 3600u) / 60u;
    r = s % 60u;
    if (h > 0u) {
        if (h < 10u) pos = nb_append_str(dst, pos, cap, "0");
        pos = nb_append_i64(dst, pos, cap, (int64_t)h);
        pos = nb_append_str(dst, pos, cap, ":");
    }
    if (m < 10u) pos = nb_append_str(dst, pos, cap, "0");
    pos = nb_append_i64(dst, pos, cap, (int64_t)m);
    pos = nb_append_str(dst, pos, cap, ":");
    if (r < 10u) pos = nb_append_str(dst, pos, cap, "0");
    (void)nb_append_i64(dst, pos, cap, (int64_t)r);
}

static int64_t nb_realtime_sec(void)
{
    nb_timespec_t ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 0;
    (void)CALL_FW(fn_clock_gettime_t, FW_NUTTX_CLOCK_GETTIME)(0u, &ts);
    return ts.tv_sec;
}

static uint32_t nb_mono_ms(void)
{
    if (g_nb.ctx && g_nb.ctx->time && g_nb.ctx->time->monotonic_ms) {
        return g_nb.ctx->time->monotonic_ms(g_nb.ctx);
    }
    return g_nb.tick_count * NB_POLL_MS;
}

/* --------------------------------------------------------------------------
 * Minimal JSON key extractor (zero dynamic allocation)
 * -------------------------------------------------------------------------- */
static const char *nb_json_find_val(const char *json, const char *key)
{
    uint32_t klen = nb_strlen(key), depth = 0u;
    const char *p = json;
    if (!json || !key || klen == 0u) return 0;
    while (*p != '\0') {
        if (*p == '{' || *p == '[') depth++;
        else if (*p == '}' || *p == ']') {
            if (!depth) return 0;
            depth--;
        } else if (*p == '"') {
            const char *ks = p + 1;
            uint32_t i = 0u;
            while (i < klen && ks[i] == key[i]) i++;
            if (depth == 1u && i == klen && ks[i] == '"') {
                const char *q = ks + i + 1;
                while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
                if (*q == ':') {
                    q++;
                    while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
                    return q;
                }
            }
            /* Skip rest of string */
            p++;
            while (*p != '\0' && *p != '"') {
                if (*p == '\\' && p[1] != '\0') p += 2;
                else p++;
            }
        }
        if (*p != '\0') p++;
    }
    return 0;
}

static int nb_json_get_str(const char *json, const char *key, char *out, uint32_t cap)
{
    const char *v = nb_json_find_val(json, key);
    uint32_t i = 0u;
    if (!out || cap == 0u) return 0;
    out[0] = '\0';
    if (!v || *v != '"') return 0;
    v++;
    while (*v != '\0' && *v != '"' && i + 1u < cap) {
        if (*v == '\\' && v[1] != '\0') {
            v++;
            if (*v == 'n') out[i++] = ' ';
            else out[i++] = *v;
            v++;
        } else {
            out[i++] = *v++;
        }
    }
    /* A fixed-size title/body may end in the middle of a CJK code point. */
    if (i + 1u == cap && ((uint8_t)*v & 0xc0u) == 0x80u) {
        while (i && ((uint8_t)out[i - 1u] & 0xc0u) == 0x80u) i--;
        if (i) i--;
    }
    out[i] = '\0';
    return 1;
}

static int nb_json_get_i64(const char *json, const char *key, int64_t *out)
{
    const char *v = nb_json_find_val(json, key);
    int neg = 0;
    int64_t acc = 0;
    if (!v || !out) return 0;
    if (*v == '-') { neg = 1; v++; }
    if (*v < '0' || *v > '9') return 0;
    while (*v >= '0' && *v <= '9') {
        if (acc > INT64_MAX / 10 || (acc == INT64_MAX / 10 && *v > '7')) return 0;
        acc = acc * 10 + (*v - '0');
        v++;
    }
    *out = neg ? -acc : acc;
    return 1;
}

static int nb_json_get_bool(const char *json, const char *key, uint8_t def_val)
{
    const char *v = nb_json_find_val(json, key);
    if (!v) return def_val;
    if (v[0] == 't' || v[0] == '1') return 1u;
    if (v[0] == 'f' || v[0] == '0') return 0u;
    return def_val;
}

static int nb_json_get_raw_obj(const char *json, const char *key, char *out, uint32_t cap)
{
    const char *v = nb_json_find_val(json, key);
    uint32_t i = 0u;
    int depth = 0;
    uint8_t in_str = 0u, escaped = 0u;
    if (!out || cap == 0u) return 0;
    out[0] = '\0';
    if (!v || *v != '{') return 0;
    while (*v != '\0' && i + 1u < cap) {
        char c = *v++;
        out[i++] = c;
        if (escaped) {
            escaped = 0u;
        } else if (in_str && c == '\\') {
            escaped = 1u;
        } else if (c == '"') {
            in_str = (uint8_t)(!in_str);
        } else if (!in_str) {
            if (c == '{') depth++;
            else if (c == '}') {
                depth--;
                if (depth == 0) break;
            }
        }
    }
    out[i] = '\0';
    if (depth == 0 && i >= 2u) return 1;
    out[0] = '\0';
    return 0;
}

/* --------------------------------------------------------------------------
 * File helpers via Canopus ctx->fs
 * -------------------------------------------------------------------------- */
static int32_t nb_read_file(const char *path, char *buf, uint32_t cap)
{
    const struct canopus_context_v1 *ctx = g_nb.ctx;
    int32_t fd, n;
    if (!ctx || !ctx->fs || !buf || cap < 2u) return -1;
    fd = ctx->fs->open(ctx, path, CANOPUS_FS_READ);
    if (fd < 0) return -1;
    n = ctx->fs->read(ctx, fd, buf, cap - 1u);
    (void)ctx->fs->close(ctx, fd);
    if (n < 0) return -1;
    buf[n] = '\0';
    return n;
}

static int32_t nb_write_file(const char *path, const char *data, uint32_t len)
{
    const struct canopus_context_v1 *ctx = g_nb.ctx;
    int32_t fd, w;
    if (!ctx || !ctx->fs || !data) return -1;
    fd = ctx->fs->open(ctx, path, CANOPUS_FS_WRITE | CANOPUS_FS_CREATE | CANOPUS_FS_TRUNC);
    if (fd < 0) return -1;
    w = ctx->fs->write(ctx, fd, data, len);
    (void)ctx->fs->close(ctx, fd);
    return (w == (int32_t)len) ? 0 : -1;
}

/* --------------------------------------------------------------------------
 * Discover motion_vg ABI (/tmp/motion_vg.abi stores 8-hex-digit pointer)
 * -------------------------------------------------------------------------- */
static const o65m_mvg_api_v1_t *nb_discover_mvg(void)
{
    return g_core.conflict_mvg ? 0 : &s_mvg_api_v1;
}

/* --------------------------------------------------------------------------
 * Tap-to-launch QuickApp route handoff (UI thread)
 * -------------------------------------------------------------------------- */
static int nb_persist_save(void);

static void nb_forget_pill(void)
{
    g_nb.active_pill_id = -1;
    g_nb.active_pill_task_idx = -1;
    g_nb.pill_is_live = 0u;
    g_nb.pill_timeout_ms = 0u;
}

static void nb_dismiss_active(void)
{
    const o65m_mvg_api_v1_t *mvg = nb_discover_mvg();
    if (g_nb.active_pill_id > 0 && o65m_mvg_has_pill_ex(mvg))
        (void)mvg->dismiss_pill((uint32_t)g_nb.active_pill_id);
    nb_forget_pill();
}

static void nb_on_pill_event(uint32_t pill_id, uint32_t event, void *user_data)
{
    uint32_t pos = 0u;
    (void)user_data;

    int32_t prev_task_idx = g_nb.active_pill_task_idx;
    if (g_nb.active_pill_id <= 0 || pill_id != (uint32_t)g_nb.active_pill_id) return;
    nb_forget_pill();
    if (event != O65M_MVG_PILL_EV_TAP && event != O65M_MVG_PILL_EV_SECONDARY) return;
    if (g_nb.tap_pkg[0] == '\0' || nb_streq(g_nb.tap_pkg, "global")) return;

    {
        const char *use_uri = (event == O65M_MVG_PILL_EV_SECONDARY) ? g_nb.tap_sec_uri : g_nb.tap_uri;
        const char *use_params = (event == O65M_MVG_PILL_EV_SECONDARY) ? g_nb.tap_sec_params : g_nb.tap_params;
        const char *btn_name = (event == O65M_MVG_PILL_EV_SECONDARY) ? "secondary" : "primary";

        if (event == O65M_MVG_PILL_EV_SECONDARY && g_nb.tap_sec_cancel_task &&
            prev_task_idx >= 0 && (uint32_t)prev_task_idx < NB_MAX_TASKS) {
            nb_task_t *task = &g_nb.tasks[prev_task_idx];
            if (!task->in_use || !nb_streq(task->pkg, g_nb.tap_pkg) ||
                !nb_streq(task->id, g_nb.tap_id)) return;
            task->in_use = 0u;
            g_nb.persist_dirty = (nb_persist_save() != NB_ERR_OK);
        }

        g_nb.tap_count++;
        g_nb.action_seq++;

        pos = nb_append_str(s_path_buf, 0u, sizeof(s_path_buf), NB_QA_FILES_ROOT "/");
        pos = nb_append_str(s_path_buf, pos, sizeof(s_path_buf), g_nb.tap_pkg);
        (void)nb_append_str(s_path_buf, pos, sizeof(s_path_buf), "/" NB_ACTION_FILENAME);

        pos = 0u;
        pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), "{\"actionSeq\":");
        pos = nb_append_i64(s_out_buf, pos, sizeof(s_out_buf), (int64_t)g_nb.action_seq);
        pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), ",\"id\":\"");
        pos = nb_append_json_escaped(s_out_buf, pos, sizeof(s_out_buf), g_nb.tap_id);
        pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), "\",\"action\":\"");
        pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), btn_name);
        pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), "\",\"uri\":\"");
        pos = nb_append_json_escaped(s_out_buf, pos, sizeof(s_out_buf), use_uri);
        pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), "\",\"params\":");
        if (use_params && use_params[0] == '{') {
            pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), use_params);
        } else {
            pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), "{}");
        }
        pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), ",\"clickedAt\":");
        pos = nb_append_i64(s_out_buf, pos, sizeof(s_out_buf), nb_realtime_sec());
        pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), "}\n");
        if (nb_write_file(s_path_buf, s_out_buf, pos) != 0) return;

        (void)CALL_FW(fn_quickapp_launch_app_t, FW_QUICKAPP_LAUNCH_APP)(g_nb.tap_pkg, 0);
    }
}

static void nb_present_pill(const char *pkg, const char *id,
                            const char *title, const char *subtitle,
                            const char *uri, const char *params,
                            uint32_t duration_ms, uint32_t accent_rgb,
                            uint8_t wake, uint8_t is_live, int32_t task_idx)
{
    const o65m_mvg_api_v1_t *mvg = nb_discover_mvg();

    nb_forget_pill();
    nb_strcopy(g_nb.tap_pkg, sizeof(g_nb.tap_pkg), pkg);
    nb_strcopy(g_nb.tap_id, sizeof(g_nb.tap_id), id);
    nb_strcopy(g_nb.tap_uri, sizeof(g_nb.tap_uri), uri);
    nb_strcopy(g_nb.tap_params, sizeof(g_nb.tap_params), params);
    g_nb.tap_sec_uri[0] = '\0';
    g_nb.tap_sec_params[0] = '\0';
    g_nb.tap_sec_cancel_task = 0u;

    if (wake) {
        (void)CALL_FW(fn_screen_turn_on_t, FW_SCREEN_TURN_ON)("notify_bridge", 26u);
    }

    if (o65m_mvg_has_pill_ex(mvg)) {
        o65m_mvg_pill_opts_t opts;
        opts.title       = title;
        opts.subtitle    = (subtitle && subtitle[0] != '\0') ? subtitle : 0;
        opts.duration_ms = duration_ms;
        opts.accent_rgb  = accent_rgb;
        opts.cb          = nb_on_pill_event;
        opts.user_data   = 0;
        g_nb.active_pill_id = mvg->show_pill_ex(&opts);
        g_nb.active_pill_task_idx = task_idx;
        g_nb.pill_is_live = is_live;
        return;
    }

    /* Graceful fallback 1: legacy motion_vg show_pill(text, ms) */
    if (mvg && mvg->show_pill) {
        static char s_legacy[128];
        uint32_t p = nb_append_str(s_legacy, 0u, sizeof(s_legacy), title);
        if (subtitle && subtitle[0] != '\0') {
            p = nb_append_str(s_legacy, p, sizeof(s_legacy), " · ");
            (void)nb_append_str(s_legacy, p, sizeof(s_legacy), subtitle);
        }
        (void)mvg->show_pill(s_legacy, duration_ms ? duration_ms : 5000u);
        return;
    }

    /* Graceful fallback 2: Canopus host system notification */
    if (g_nb.ctx && g_nb.ctx->notify && g_nb.ctx->notify->post) {
        (void)g_nb.ctx->notify->post(g_nb.ctx, title, subtitle ? subtitle : "");
    }
}

/* --------------------------------------------------------------------------
 * Task table & persistence
 * -------------------------------------------------------------------------- */
static uint32_t nb_count_active_tasks(const char *pkg_filter)
{
    uint32_t i, cnt = 0u;
    for (i = 0u; i < NB_MAX_TASKS; i++) {
        if (!g_nb.tasks[i].in_use) continue;
        if (pkg_filter && !nb_streq(g_nb.tasks[i].pkg, pkg_filter)) continue;
        cnt++;
    }
    return cnt;
}

static int32_t nb_find_or_alloc_task(const char *pkg, const char *id)
{
    uint32_t i;
    int32_t free_idx = -1;
    for (i = 0u; i < NB_MAX_TASKS; i++) {
        if (g_nb.tasks[i].in_use) {
            if (nb_streq(g_nb.tasks[i].pkg, pkg) && nb_streq(g_nb.tasks[i].id, id)) {
                return (int32_t)i;
            }
        } else if (free_idx < 0) {
            free_idx = (int32_t)i;
        }
    }
    if (free_idx < 0) return -1;
    if (nb_count_active_tasks(pkg) >= NB_MAX_PER_PKG) return -1;
    return free_idx;
}

static int nb_persist_save(void)
{
    const struct canopus_context_v1 *ctx = g_nb.ctx;
    uint32_t i;
    int32_t fd;
    if (!ctx || !ctx->fs || !ctx->fs->rename) return NB_ERR_STORAGE;
    fd = ctx->fs->open(ctx, NB_PERSIST_TMP, CANOPUS_FS_WRITE | CANOPUS_FS_CREATE | CANOPUS_FS_TRUNC);
    if (fd < 0) return NB_ERR_STORAGE;
    for (i = 0u; i < NB_MAX_TASKS; i++) {
        const nb_task_t *t = &g_nb.tasks[i];
        uint32_t pos = 0u;
        if (!t->in_use || t->kind == NB_KIND_LEASE) continue; /* session only */
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), "{\"pkg\":\"");
        pos = nb_append_json_escaped(s_persist_buf, pos, sizeof(s_persist_buf), t->pkg);
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), "\",\"id\":\"");
        pos = nb_append_json_escaped(s_persist_buf, pos, sizeof(s_persist_buf), t->id);
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), "\",\"kind\":");
        pos = nb_append_i64(s_persist_buf, pos, sizeof(s_persist_buf), (int64_t)t->kind);
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), ",\"startAt\":");
        pos = nb_append_i64(s_persist_buf, pos, sizeof(s_persist_buf), t->start_at);
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), ",\"fireAt\":");
        pos = nb_append_i64(s_persist_buf, pos, sizeof(s_persist_buf), t->fire_at);
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), ",\"durationMs\":");
        pos = nb_append_i64(s_persist_buf, pos, sizeof(s_persist_buf), (int64_t)t->duration_ms);
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), ",\"wake\":");
        pos = nb_append_i64(s_persist_buf, pos, sizeof(s_persist_buf), (int64_t)t->wake);
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), ",\"title\":\"");
        pos = nb_append_json_escaped(s_persist_buf, pos, sizeof(s_persist_buf), t->title);
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), "\",\"body\":\"");
        pos = nb_append_json_escaped(s_persist_buf, pos, sizeof(s_persist_buf), t->body);
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), "\",\"uri\":\"");
        pos = nb_append_json_escaped(s_persist_buf, pos, sizeof(s_persist_buf), t->action_uri);
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), "\",\"finishTitle\":\"");
        pos = nb_append_json_escaped(s_persist_buf, pos, sizeof(s_persist_buf), t->finish_title);
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), "\",\"finishBody\":\"");
        pos = nb_append_json_escaped(s_persist_buf, pos, sizeof(s_persist_buf), t->finish_body);
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), "\",\"vibrate\":");
        pos = nb_append_i64(s_persist_buf, pos, sizeof(s_persist_buf), t->vibrate);
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), ",\"accentRgb\":");
        pos = nb_append_i64(s_persist_buf, pos, sizeof(s_persist_buf), t->accent_rgb);
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), ",\"params\":");
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), t->action_params[0] ? t->action_params : "{}");
        pos = nb_append_str(s_persist_buf, pos, sizeof(s_persist_buf), "}\n");
        if (pos >= sizeof(s_persist_buf) - 1u ||
            ctx->fs->write(ctx, fd, s_persist_buf, pos) != (int32_t)pos) {
            (void)ctx->fs->close(ctx, fd);
            return NB_ERR_STORAGE; /* Preserve the previous complete snapshot. */
        }
    }
    if (ctx->fs->close(ctx, fd) != 0 ||
        ctx->fs->rename(ctx, NB_PERSIST_TMP, NB_PERSIST_PATH) != 0) return NB_ERR_STORAGE;
    return NB_ERR_OK;
}

static void nb_restore_task(const char *line)
{
    char pkg[NB_PKG_MAX], id[NB_ID_MAX];
    int64_t kind = 0, start_at = 0, fire_at = 0, dur = 6000, accent = 0;
    if (nb_json_get_str(line, "pkg", pkg, sizeof(pkg)) &&
        nb_json_get_str(line, "id", id, sizeof(id)) &&
        nb_json_get_i64(line, "kind", &kind) && kind >= NB_KIND_SCHEDULE && kind <= NB_KIND_LIVE_TEXT) {
        int32_t idx = nb_find_or_alloc_task(pkg, id);
        if (idx >= 0) {
            nb_task_t *t = &g_nb.tasks[idx];
            t->in_use = 1u;
            t->kind = (uint8_t)kind;
            t->fired = 0u;
            (void)nb_json_get_i64(line, "startAt", &start_at);
            (void)nb_json_get_i64(line, "fireAt", &fire_at);
            (void)nb_json_get_i64(line, "durationMs", &dur);
            t->start_at = start_at;
            t->fire_at = fire_at;
            t->duration_ms = (uint32_t)dur;
            t->wake = (uint8_t)nb_json_get_bool(line, "wake", 1u);
            t->vibrate = (uint8_t)nb_json_get_bool(line, "vibrate", 1u);
            t->accent_rgb = nb_json_get_i64(line, "accentRgb", &accent) ? (uint32_t)accent : 0u;
            nb_strcopy(t->pkg, sizeof(t->pkg), pkg);
            nb_strcopy(t->id, sizeof(t->id), id);
            (void)nb_json_get_str(line, "title", t->title, sizeof(t->title));
            (void)nb_json_get_str(line, "body", t->body, sizeof(t->body));
            (void)nb_json_get_str(line, "uri", t->action_uri, sizeof(t->action_uri));
            (void)nb_json_get_str(line, "finishTitle", t->finish_title, sizeof(t->finish_title));
            (void)nb_json_get_str(line, "finishBody", t->finish_body, sizeof(t->finish_body));
            (void)nb_json_get_raw_obj(line, "params", t->action_params, sizeof(t->action_params));
        }
    }
}

/* Called only on activation, before command polling uses s_ipc_buf. */
static void nb_persist_load(void)
{
    const struct canopus_context_v1 *ctx = g_nb.ctx;
    int32_t fd, n;
    uint32_t pos = 0u, lines = 0u;
    if (!ctx || !ctx->fs) return;
    fd = ctx->fs->open(ctx, NB_PERSIST_PATH, CANOPUS_FS_READ);
    if (fd < 0) return;
    while (lines < NB_MAX_TASKS && (n = ctx->fs->read(ctx, fd, s_ipc_buf, sizeof(s_ipc_buf))) > 0) {
        int32_t i;
        for (i = 0; i < n && lines < NB_MAX_TASKS; i++) {
            if (s_ipc_buf[i] == '\n') {
                s_persist_buf[pos] = '\0';
                if (pos && s_persist_buf[0] == '{' && s_persist_buf[pos - 1u] == '}')
                    nb_restore_task(s_persist_buf);
                pos = 0u;
                lines++;
            } else if (pos + 1u < sizeof(s_persist_buf)) {
                s_persist_buf[pos++] = s_ipc_buf[i];
            } else {
                lines = NB_MAX_TASKS; /* Corrupt or incompatible snapshot. */
            }
        }
    }
    (void)ctx->fs->close(ctx, fd);
}

/* --------------------------------------------------------------------------
 * Per-package state & status reply
 * -------------------------------------------------------------------------- */
static nb_pkg_state_t *nb_get_pkg_state(const char *pkg)
{
    uint32_t i;
    nb_pkg_state_t *empty = 0;
    for (i = 0u; i < NB_MAX_PKG_TRACK; i++) {
        if (g_nb.pkgs[i].in_use) {
            if (nb_streq(g_nb.pkgs[i].pkg, pkg)) return &g_nb.pkgs[i];
        } else if (!empty) {
            empty = &g_nb.pkgs[i];
        }
    }
    if (empty) {
        empty->in_use = 1u;
        empty->last_seq = 0u;
        empty->last_send_ms = 0u;
        nb_strcopy(empty->pkg, sizeof(empty->pkg), pkg);
    }
    return empty;
}

static void nb_write_status(const char *dir, uint32_t seq, int code, const char *op)
{
    const o65m_mvg_api_v1_t *mvg = nb_discover_mvg();
    uint32_t pos = 0u;
    pos = nb_append_str(s_path_buf, 0u, sizeof(s_path_buf), dir);
    (void)nb_append_str(s_path_buf, pos, sizeof(s_path_buf), "/" NB_STATUS_FILENAME);

    pos = 0u;
    pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), code == 0 ? "{\"ok\":true" : "{\"ok\":false");
    pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), ",\"seq\":");
    pos = nb_append_i64(s_out_buf, pos, sizeof(s_out_buf), (int64_t)seq);
    pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), ",\"code\":");
    pos = nb_append_i64(s_out_buf, pos, sizeof(s_out_buf), (int64_t)code);
    pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), ",\"op\":\"");
    pos = nb_append_json_escaped(s_out_buf, pos, sizeof(s_out_buf), op ? op : "");
    pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), "\",\"activeCount\":");
    pos = nb_append_i64(s_out_buf, pos, sizeof(s_out_buf), (int64_t)nb_count_active_tasks(0));
    pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), ",\"pillEx\":");
    pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf),
                        o65m_mvg_has_pill_ex(mvg) ? "true" : "false");
    pos = nb_append_str(s_out_buf, pos, sizeof(s_out_buf), ",\"version\":\"" NB_VERSION_STR "\"}\n");
    (void)nb_write_file(s_path_buf, s_out_buf, pos);
}

/* --------------------------------------------------------------------------
 * IPC command processor
 * -------------------------------------------------------------------------- */
static int nb_consume_dir(const char *dir, const char *pkg)
{
    uint32_t pos = 0u;
    int32_t n;
    int64_t seq64 = 0;
    char op[24];
    char id[NB_ID_MAX];
    nb_pkg_state_t *ps;

    pos = nb_append_str(s_path_buf, 0u, sizeof(s_path_buf), dir);
    (void)nb_append_str(s_path_buf, pos, sizeof(s_path_buf), "/" NB_CMD_FILENAME);

    n = nb_read_file(s_path_buf, s_ipc_buf, sizeof(s_ipc_buf));
    /* Do not acknowledge a partial write or consume its sequence number. */
    while (n > 0 && (uint8_t)s_ipc_buf[n - 1] <= 0x20u) n--;
    if (n <= 2 || s_ipc_buf[n - 1] != '}') return 0;

    if (!nb_json_get_i64(s_ipc_buf, "seq", &seq64) || seq64 <= 0 || seq64 > UINT32_MAX) return 0;
    ps = nb_get_pkg_state(pkg);
    if (!ps) return 0;
    if (ps->last_seq == 0u) {
        /* Command files outlive both the QuickApp and the watch process. */
        int64_t ack = 0;
        pos = nb_append_str(s_path_buf, 0u, sizeof(s_path_buf), dir);
        (void)nb_append_str(s_path_buf, pos, sizeof(s_path_buf), "/" NB_STATUS_FILENAME);
        if (nb_read_file(s_path_buf, s_out_buf, sizeof(s_out_buf)) > 0 &&
            nb_json_get_i64(s_out_buf, "seq", &ack) && ack > 0 && ack <= UINT32_MAX)
            ps->last_seq = (uint32_t)ack;
    }
    if ((uint32_t)seq64 <= ps->last_seq) return 0;
    ps->last_seq = (uint32_t)seq64;

    if (!nb_json_get_str(s_ipc_buf, "op", op, sizeof(op))) {
        nb_write_status(dir, (uint32_t)seq64, NB_ERR_PARSE, "");
        return 1;
    }

    if (nb_streq(op, "probe")) {
        nb_write_status(dir, (uint32_t)seq64, NB_ERR_OK, op);
        return 1;
    }

    /* A QuickApp may already have timed out or closed before the UI pump resumes. */
    {
        int64_t expires;
        if (nb_json_get_i64(s_ipc_buf, "validUntil", &expires) && nb_realtime_sec() >= expires) {
            nb_write_status(dir, (uint32_t)seq64, NB_ERR_BLOCKED, op);
            return 1;
        }
    }
    if ((g_core.conflict_fg && nb_streq(op, "glass_capture")) ||
        (g_core.conflict_mvg && (nb_streq(op, "mini_window") || nb_streq(op, "bg_lease") ||
                                 nb_streq(op, "motion_demo")))) {
        nb_write_status(dir, (uint32_t)seq64, NB_ERR_BLOCKED, op);
        return 1;
    }
    if (nb_streq(op, "glass_capture")) {
        char out_name[64];
        char tint_hex[16];
        int64_t gw = (int64_t)FG_CANVAS_W, gh = (int64_t)FG_CANVAS_H, gr = (int64_t)g_fg.radius;
        o65m_fg_params_t params;
        uint32_t k = 0u;
        int valid_name = 1;
        int32_t grc;

        if (!nb_json_get_str(s_ipc_buf, "out", out_name, sizeof(out_name)) || out_name[0] == '\0') {
            (void)nb_append_str(out_name, 0u, sizeof(out_name), "glass_bg.png");
        }
        /* Reject path traversal: allow only plain filename inside caller's sandbox dir */
        if (out_name[0] == '.' || out_name[0] == '/') valid_name = 0;
        while (valid_name && out_name[k] != '\0') {
            char c = out_name[k++];
            if (c == '/' || c == '\\' || (uint8_t)c < 0x20u) valid_name = 0;
            if (c == '.' && out_name[k] == '.') valid_name = 0;
        }
        if (!valid_name || k > 48u || k <= 4u || !nb_streq(out_name + k - 4u, ".png")) {
            nb_write_status(dir, (uint32_t)seq64, NB_ERR_PARSE, op);
            return 1;
        }

        (void)nb_json_get_i64(s_ipc_buf, "w", &gw);
        (void)nb_json_get_i64(s_ipc_buf, "h", &gh);
        (void)nb_json_get_i64(s_ipc_buf, "r", &gr);
        if (gw < 16 || gw > (int64_t)FG_CANVAS_W) gw = (int64_t)FG_CANVAS_W;
        if (gh < 16 || gh > (int64_t)FG_CANVAS_H) gh = (int64_t)FG_CANVAS_H;
        if (gr < 1 || gr > 24) gr = (int64_t)g_fg.radius;

        o65m_fg_params_default(&params);
        params.radius        = (uint8_t)gr;
        params.rim_highlight = (uint8_t)nb_json_get_bool(s_ipc_buf, "rim", g_fg.rim_highlight);
        params.dark_lift     = (uint8_t)nb_json_get_bool(s_ipc_buf, "lift", g_fg.dark_lift);
        if (nb_json_get_str(s_ipc_buf, "tint", tint_hex, sizeof(tint_hex)) && tint_hex[0] != '\0') {
            uint32_t argb = fg_parse_hex32(tint_hex);
            params.tint_argb  = argb;
            params.tint_alpha = (uint8_t)((argb >> 24) & 0xFFu);
        }

        pos = nb_append_str(s_path_buf, 0u, sizeof(s_path_buf), dir);
        pos = nb_append_str(s_path_buf, pos, sizeof(s_path_buf), "/");
        (void)nb_append_str(s_path_buf, pos, sizeof(s_path_buf), out_name);

        grc = fg_api_capture_to_png(s_path_buf, (uint16_t)gw, (uint16_t)gh, &params);
        if (grc == 0) g_fg.ipc_count++;
        nb_write_status(dir, (uint32_t)seq64, (grc == 0) ? NB_ERR_OK : NB_ERR_STORAGE, op);
        return 1;
    }

    if (nb_streq(op, "motion_demo")) {
        char mode_str[24];
        uint32_t dmode = MVG_MODE_LIQUID_PILL;
        if (nb_json_get_str(s_ipc_buf, "mode", mode_str, sizeof(mode_str))) {
            if (nb_streq(mode_str, "morph")) dmode = MVG_MODE_MORPH_TOGGLES;
            else if (nb_streq(mode_str, "breath")) dmode = MVG_MODE_BREATH_VIZ;
            else if (nb_streq(mode_str, "gauge")) dmode = MVG_MODE_GAUGE_VIZ;
        }
        mvg_open_demo(dmode);
        nb_write_status(dir, (uint32_t)seq64,
                        g_mvg.overlay_root && !g_mvg.draw_errors ? NB_ERR_OK : NB_ERR_STORAGE, op);
        return 1;
    }

    if (nb_streq(op, "media")) {
        int64_t val = 0;
        int32_t progress = -1;
        uint32_t accent = 0xA78BFAu;
        uint8_t active = (uint8_t)nb_json_get_bool(s_ipc_buf, "active", 1u);
        uint8_t playing = (uint8_t)nb_json_get_bool(s_ipc_buf, "playing", 1u);

        id[0] = '\0';
        (void)nb_json_get_str(s_ipc_buf, "id", id, sizeof(id));
        if (id[0] == '\0') nb_strcopy(id, sizeof(id), "media");

        if (!active) {
            if (g_nb.active_pill_id > 0 && nb_streq(g_nb.tap_pkg, pkg) &&
                (nb_streq(id, "*") || nb_streq(g_nb.tap_id, id))) {
                nb_dismiss_active();
            }
            nb_write_status(dir, (uint32_t)seq64, NB_ERR_OK, op);
            return 1;
        }

        s_title[0] = s_body[0] = s_uri[0] = s_params[0] = '\0';
        (void)nb_json_get_str(s_ipc_buf, "title", s_title, sizeof(s_title));
        if (!nb_json_get_str(s_ipc_buf, "artist", s_body, sizeof(s_body)) || s_body[0] == '\0') {
            (void)nb_json_get_str(s_ipc_buf, "body", s_body, sizeof(s_body));
        }
        (void)nb_json_get_str(s_ipc_buf, "uri", s_uri, sizeof(s_uri));
        (void)nb_json_get_raw_obj(s_ipc_buf, "params", s_params, sizeof(s_params));
        if (nb_json_get_i64(s_ipc_buf, "progress", &val) && val >= 0 && val <= 100) {
            progress = (int32_t)val;
        }
        if (nb_json_get_i64(s_ipc_buf, "accentRgb", &val) && val > 0) {
            accent = (uint32_t)val;
        }

        nb_strcopy(g_nb.tap_pkg, sizeof(g_nb.tap_pkg), pkg);
        nb_strcopy(g_nb.tap_id, sizeof(g_nb.tap_id), id);
        nb_strcopy(g_nb.tap_uri, sizeof(g_nb.tap_uri), s_uri);
        nb_strcopy(g_nb.tap_params, sizeof(g_nb.tap_params), s_params);
        g_nb.tap_sec_uri[0] = '\0';
        g_nb.tap_sec_params[0] = '\0';
        g_nb.tap_sec_cancel_task = 0u;

        g_nb.active_pill_id = mvg_show_or_update_qa_media_island(
            s_title[0] ? s_title : pkg,
            s_body[0] ? s_body : (const char *)0,
            playing, progress, accent, nb_on_pill_event, (void *)0);
        if (g_nb.active_pill_id <= 0) {
            nb_forget_pill();
            nb_write_status(dir, (uint32_t)seq64, NB_ERR_STORAGE, op);
            return 1;
        }
        g_nb.active_pill_task_idx = -1;
        g_nb.pill_is_live = 1u;
        g_nb.pill_open_ms = nb_mono_ms();
        g_nb.pill_timeout_ms = 0u;
        nb_write_status(dir, (uint32_t)seq64, NB_ERR_OK, op);
        return 1;
    }

    if (!nb_json_get_str(s_ipc_buf, "id", id, sizeof(id)) || id[0] == '\0') {
        nb_write_status(dir, (uint32_t)seq64, NB_ERR_PARSE, op);
        return 1;
    }

    if (nb_streq(op, "cancel") || nb_streq(op, "live_end")) {
        uint32_t i, removed = 0u;
        int dismissed = 0;
        for (i = 0u; i < NB_MAX_TASKS; i++) {
            if (!g_nb.tasks[i].in_use) continue;
            if (!nb_streq(g_nb.tasks[i].pkg, pkg)) continue;
            if (nb_streq(id, "*") || nb_streq(g_nb.tasks[i].id, id)) {
                g_nb.tasks[i].in_use = 0u;
                removed++;

            }
        }
        /* Tombstones and one-shot mini windows have no task slot. */
        if (g_nb.active_pill_id > 0 && nb_streq(g_nb.tap_pkg, pkg) &&
            (nb_streq(id, "*") || nb_streq(g_nb.tap_id, id))) {
            nb_dismiss_active();
            dismissed = 1;
        }
        int rc = removed ? nb_persist_save() : (dismissed ? NB_ERR_OK : NB_ERR_NOTFOUND);
        if (rc == NB_ERR_STORAGE) g_nb.persist_dirty = 1u;
        nb_write_status(dir, (uint32_t)seq64, rc, op);
        return 1;
    }

    if (nb_streq(op, "send")) {
        uint32_t now_ms = nb_mono_ms();
        int64_t dur = 5000, accent = 0;
        if (ps->last_send_ms != 0u && (uint32_t)(now_ms - ps->last_send_ms) < NB_SEND_COOLDOWN_MS) {
            nb_write_status(dir, (uint32_t)seq64, NB_ERR_COOLDOWN, op);
            return 1;
        }
        ps->last_send_ms = now_ms;
        (void)nb_json_get_str(s_ipc_buf, "title", s_title, sizeof(s_title));
        (void)nb_json_get_str(s_ipc_buf, "body", s_body, sizeof(s_body));
        (void)nb_json_get_str(s_ipc_buf, "uri", s_uri, sizeof(s_uri));
        (void)nb_json_get_raw_obj(s_ipc_buf, "params", s_params, sizeof(s_params));
        (void)nb_json_get_i64(s_ipc_buf, "durationMs", &dur);
        (void)nb_json_get_i64(s_ipc_buf, "accentRgb", &accent);
        nb_present_pill(pkg, id, s_title[0] ? s_title : pkg, s_body, s_uri, s_params,
                        (uint32_t)dur, (uint32_t)accent,
                        (uint8_t)nb_json_get_bool(s_ipc_buf, "wake", 1u), 0u, -1);
        g_nb.fired_count++;
        nb_write_status(dir, (uint32_t)seq64, NB_ERR_OK, op);
        return 1;
    }

    if (nb_streq(op, "mini_window")) {
        int64_t val = 0;
        int32_t progress = -1;
        uint32_t accent = 0x38BDF8u;
        uint32_t dur = 12000u;
        uint8_t persistent = 1u;
        uint8_t start_exp = 1u;
        uint8_t wake = 0u;
        static char s_pri_lbl[24], s_sec_lbl[24], s_sec_uri[NB_URI_MAX], s_sec_params[NB_PARAMS_MAX];

        s_title[0] = s_body[0] = s_uri[0] = s_params[0] = '\0';
        s_pri_lbl[0] = s_sec_lbl[0] = s_sec_uri[0] = s_sec_params[0] = '\0';

        (void)nb_json_get_str(s_ipc_buf, "title", s_title, sizeof(s_title));
        (void)nb_json_get_str(s_ipc_buf, "body", s_body, sizeof(s_body));
        (void)nb_json_get_str(s_ipc_buf, "primaryLabel", s_pri_lbl, sizeof(s_pri_lbl));
        (void)nb_json_get_str(s_ipc_buf, "primaryUri", s_uri, sizeof(s_uri));
        if (s_uri[0] == '\0') (void)nb_json_get_str(s_ipc_buf, "uri", s_uri, sizeof(s_uri));
        (void)nb_json_get_raw_obj(s_ipc_buf, "primaryParams", s_params, sizeof(s_params));
        if (s_params[0] == '\0') (void)nb_json_get_raw_obj(s_ipc_buf, "params", s_params, sizeof(s_params));
        (void)nb_json_get_str(s_ipc_buf, "secondaryLabel", s_sec_lbl, sizeof(s_sec_lbl));
        (void)nb_json_get_str(s_ipc_buf, "secondaryUri", s_sec_uri, sizeof(s_sec_uri));
        (void)nb_json_get_raw_obj(s_ipc_buf, "secondaryParams", s_sec_params, sizeof(s_sec_params));

        if (nb_json_get_i64(s_ipc_buf, "progress", &val) && val >= 0 && val <= 100) progress = (int32_t)val;
        if (nb_json_get_i64(s_ipc_buf, "accentRgb", &val) && val > 0) accent = (uint32_t)val;
        if (nb_json_get_i64(s_ipc_buf, "durationMs", &val) && val > 0) dur = val > 15000 ? 15000u : (uint32_t)val;
        if (dur < 1000u) dur = 1000u;
        persistent = (uint8_t)nb_json_get_bool(s_ipc_buf, "persistent", 1u);
        start_exp  = (uint8_t)nb_json_get_bool(s_ipc_buf, "expanded", 1u);
        wake       = (uint8_t)nb_json_get_bool(s_ipc_buf, "wake", 0u);

        if (wake) {
            (void)CALL_FW(fn_screen_turn_on_t, FW_SCREEN_TURN_ON)("notify_bridge", 26u);
        }
        nb_strcopy(g_nb.tap_pkg, sizeof(g_nb.tap_pkg), pkg);
        nb_strcopy(g_nb.tap_id, sizeof(g_nb.tap_id), id[0] ? id : "mini_win");
        nb_strcopy(g_nb.tap_uri, sizeof(g_nb.tap_uri), s_uri);
        nb_strcopy(g_nb.tap_params, sizeof(g_nb.tap_params), s_params);
        nb_strcopy(g_nb.tap_sec_uri, sizeof(g_nb.tap_sec_uri), s_sec_uri);
        nb_strcopy(g_nb.tap_sec_params, sizeof(g_nb.tap_sec_params), s_sec_params);
        g_nb.tap_sec_cancel_task = 0u;

        g_nb.active_pill_id = mvg_show_island(
            s_title[0] ? s_title : pkg,
            s_body[0] ? s_body : (const char *)0,
            dur, accent, progress, persistent, nb_on_pill_event, (void *)0);
        if (g_nb.active_pill_id <= 0) {
            nb_forget_pill();
            nb_write_status(dir, (uint32_t)seq64, NB_ERR_STORAGE, op);
            return 1;
        }
        g_nb.active_pill_task_idx = -1;
        g_nb.pill_is_live = persistent;
        g_nb.pill_open_ms = nb_mono_ms();
        g_nb.pill_timeout_ms = persistent ? 0u : dur;
        mvg_island_configure_mini_window(
            s_pri_lbl[0] ? s_pri_lbl : "打开",
            s_sec_lbl[0] ? s_sec_lbl : (const char *)0,
            start_exp);
        nb_write_status(dir, (uint32_t)seq64, NB_ERR_OK, op);
        return 1;
    }

    if (nb_streq(op, "bg_lease")) {
        char mode[16];
        static char s_pri_lbl[24], s_sec_lbl[24], s_sec_uri[NB_URI_MAX], s_sec_params[NB_PARAMS_MAX];
        int64_t val = 0;
        int64_t ttl = 600;
        int64_t now_sec = nb_realtime_sec();
        uint32_t accent = 0x10B981u;

        mode[0] = '\0';
        s_title[0] = s_body[0] = s_uri[0] = s_params[0] = '\0';
        s_pri_lbl[0] = s_sec_lbl[0] = s_sec_uri[0] = s_sec_params[0] = '\0';

        (void)nb_json_get_str(s_ipc_buf, "mode", mode, sizeof(mode));
        (void)nb_json_get_str(s_ipc_buf, "title", s_title, sizeof(s_title));
        (void)nb_json_get_str(s_ipc_buf, "body", s_body, sizeof(s_body));
        (void)nb_json_get_str(s_ipc_buf, "uri", s_uri, sizeof(s_uri));
        (void)nb_json_get_raw_obj(s_ipc_buf, "params", s_params, sizeof(s_params));
        (void)nb_json_get_str(s_ipc_buf, "primaryLabel", s_pri_lbl, sizeof(s_pri_lbl));
        (void)nb_json_get_str(s_ipc_buf, "secondaryLabel", s_sec_lbl, sizeof(s_sec_lbl));
        (void)nb_json_get_str(s_ipc_buf, "stopUri", s_sec_uri, sizeof(s_sec_uri));
        (void)nb_json_get_raw_obj(s_ipc_buf, "stopParams", s_sec_params, sizeof(s_sec_params));
        if (nb_json_get_i64(s_ipc_buf, "ttlSec", &val)) ttl = val;
        if (ttl < 30) ttl = 30;
        if (ttl > 1800) ttl = 1800;
        if (nb_json_get_i64(s_ipc_buf, "accentRgb", &val) && val > 0) accent = (uint32_t)val;

        if (!nb_streq(mode, "lease") && !nb_streq(mode, "hosted") && !nb_streq(mode, "tombstone")) {
            nb_write_status(dir, (uint32_t)seq64, NB_ERR_PARSE, op);
            return 1;
        }
        /* Queueing and IPC latency count against the original lifetime. */
        if (nb_json_get_i64(s_ipc_buf, "endAt", &val)) {
            if (val <= now_sec) {
                nb_write_status(dir, (uint32_t)seq64, NB_ERR_BLOCKED, op);
                return 1;
            }
            if (val < now_sec + ttl) ttl = val - now_sec;
        }
        if (nb_streq(mode, "lease") && nb_pkg_is_bg_blocked(pkg)) {
            nb_write_status(dir, (uint32_t)seq64, NB_ERR_BLOCKED, "video_player_bg_blocked");
            return 1;
        }

        if (nb_streq(mode, "tombstone")) {
            nb_strcopy(g_nb.tap_pkg, sizeof(g_nb.tap_pkg), pkg);
            nb_strcopy(g_nb.tap_id, sizeof(g_nb.tap_id), id[0] ? id : "tombstone");
            nb_strcopy(g_nb.tap_uri, sizeof(g_nb.tap_uri), s_uri);
            nb_strcopy(g_nb.tap_params, sizeof(g_nb.tap_params), s_params);
            g_nb.tap_sec_uri[0] = '\0';
            g_nb.tap_sec_params[0] = '\0';
            g_nb.tap_sec_cancel_task = 0u;
            g_nb.active_pill_id = mvg_show_island(
                s_title[0] ? s_title : pkg,
                s_body[0] ? s_body : "点击恢复上次进度",
                4000u, accent, -1, 1u, nb_on_pill_event, (void *)0);
            if (g_nb.active_pill_id <= 0) {
                nb_forget_pill();
                nb_write_status(dir, (uint32_t)seq64, NB_ERR_STORAGE, op);
                return 1;
            }
            g_nb.active_pill_task_idx = -1;
            g_nb.pill_is_live = 1u;
            g_nb.pill_open_ms = nb_mono_ms();
            g_nb.pill_timeout_ms = (uint32_t)ttl * 1000u;
            mvg_island_configure_mini_window(
                s_pri_lbl[0] ? s_pri_lbl : "恢复现场",
                (const char *)0, 0u);
            nb_write_status(dir, (uint32_t)seq64, NB_ERR_OK, "tombstone");
            return 1;
        }

        {
            int32_t idx = nb_find_or_alloc_task(pkg, id[0] ? id : "bg_lease");
            nb_task_t *t;
            char sub[32];
            if (idx < 0) {
                nb_write_status(dir, (uint32_t)seq64, NB_ERR_FULL, op);
                return 1;
            }
            nb_format_hms(sub, sizeof(sub), ttl);
            int32_t pill = mvg_show_island(s_title[0] ? s_title : pkg, s_body[0] ? s_body : sub,
                                           5000u, accent, -1, 1u, nb_on_pill_event, (void *)0);
            nb_forget_pill();
            if (pill <= 0) {
                nb_write_status(dir, (uint32_t)seq64, NB_ERR_STORAGE, op);
                return 1;
            }
            t = &g_nb.tasks[idx];
            t->in_use = 1u;
            t->fired = 0u;
            t->kind = nb_streq(mode, "lease") ? NB_KIND_LEASE : NB_KIND_LIVE_DOWN;
            t->start_at = now_sec;
            t->fire_at = now_sec + ttl;
            t->wake = 0u;
            t->vibrate = nb_streq(mode, "hosted") ? 1u : 0u;
            t->duration_ms = 6000u;
            t->accent_rgb = accent;
            nb_strcopy(t->pkg, sizeof(t->pkg), pkg);
            nb_strcopy(t->id, sizeof(t->id), id[0] ? id : "bg_lease");
            nb_strcopy(t->title, sizeof(t->title), s_title[0] ? s_title : pkg);
            nb_strcopy(t->body, sizeof(t->body), s_body);
            nb_strcopy(t->finish_title, sizeof(t->finish_title),
                       nb_streq(mode, "lease") ? "状态展示已到期" : "托管计时结束");
            nb_strcopy(t->finish_body, sizeof(t->finish_body),
                       nb_streq(mode, "lease") ? "请在应用内确认连接状态" : "打开应用查看实际结果");
            nb_strcopy(t->action_uri, sizeof(t->action_uri), s_uri);
            nb_strcopy(t->action_params, sizeof(t->action_params), s_params);

            nb_strcopy(g_nb.tap_pkg, sizeof(g_nb.tap_pkg), pkg);
            nb_strcopy(g_nb.tap_id, sizeof(g_nb.tap_id), t->id);
            nb_strcopy(g_nb.tap_uri, sizeof(g_nb.tap_uri), s_uri);
            nb_strcopy(g_nb.tap_params, sizeof(g_nb.tap_params), s_params);
            nb_strcopy(g_nb.tap_sec_uri, sizeof(g_nb.tap_sec_uri), s_sec_uri[0] ? s_sec_uri : s_uri);
            nb_strcopy(g_nb.tap_sec_params, sizeof(g_nb.tap_sec_params), s_sec_params);
            g_nb.tap_sec_cancel_task = 1u;

            g_nb.active_pill_id = pill;
            g_nb.active_pill_task_idx = idx;
            g_nb.pill_is_live = 1u;
            mvg_island_configure_mini_window(
                s_pri_lbl[0] ? s_pri_lbl : "打开",
                s_sec_lbl[0] ? s_sec_lbl : (nb_streq(mode, "lease") ? "结束后台" : "取消"),
                0u);
            int rc = nb_persist_save();
            if (rc != NB_ERR_OK) {
                t->in_use = 0u;
                nb_dismiss_active();
            }
            nb_write_status(dir, (uint32_t)seq64, rc, mode);
            return 1;
        }
    }

    if (nb_streq(op, "schedule") || nb_streq(op, "live_start") || nb_streq(op, "live_update")) {
        int32_t idx = nb_find_or_alloc_task(pkg, id);
        nb_task_t *t;
        int64_t now_sec = nb_realtime_sec();
        int64_t val = 0;
        char mode[16];

        if (idx < 0) {
            nb_write_status(dir, (uint32_t)seq64, NB_ERR_FULL, op);
            return 1;
        }
        t = &g_nb.tasks[idx];
        if (nb_streq(op, "live_update")) {
            if (!t->in_use || t->kind == NB_KIND_SCHEDULE) {
                nb_write_status(dir, (uint32_t)seq64, NB_ERR_NOTFOUND, op);
                return 1;
            }
            (void)nb_json_get_str(s_ipc_buf, "title", t->title, sizeof(t->title));
            (void)nb_json_get_str(s_ipc_buf, "body", t->body, sizeof(t->body));
            if (g_nb.active_pill_task_idx == idx && g_nb.active_pill_id > 0) {
                const o65m_mvg_api_v1_t *mvg = nb_discover_mvg();
                if (o65m_mvg_has_pill_ex(mvg)) {
                    (void)mvg->update_pill_text((uint32_t)g_nb.active_pill_id, t->title, t->body);
                }
            }
            nb_write_status(dir, (uint32_t)seq64, nb_persist_save(), op);
            return 1;
        }

        t->in_use = 1u;
        t->fired = 0u;
        nb_strcopy(t->pkg, sizeof(t->pkg), pkg);
        nb_strcopy(t->id, sizeof(t->id), id);
        (void)nb_json_get_str(s_ipc_buf, "title", t->title, sizeof(t->title));
        (void)nb_json_get_str(s_ipc_buf, "body", t->body, sizeof(t->body));
        (void)nb_json_get_str(s_ipc_buf, "finishTitle", t->finish_title, sizeof(t->finish_title));
        (void)nb_json_get_str(s_ipc_buf, "finishBody", t->finish_body, sizeof(t->finish_body));
        (void)nb_json_get_str(s_ipc_buf, "uri", t->action_uri, sizeof(t->action_uri));
        (void)nb_json_get_raw_obj(s_ipc_buf, "params", t->action_params, sizeof(t->action_params));
        t->wake = (uint8_t)nb_json_get_bool(s_ipc_buf, "wake", 1u);
        t->vibrate = (uint8_t)nb_json_get_bool(s_ipc_buf, "vibrate", 1u);
        t->duration_ms = nb_json_get_i64(s_ipc_buf, "durationMs", &val) ? (uint32_t)val : 8000u;
        t->accent_rgb = nb_json_get_i64(s_ipc_buf, "accentRgb", &val) ? (uint32_t)val : 0u;

        if (nb_streq(op, "schedule")) {
            t->kind = NB_KIND_SCHEDULE;
            t->start_at = now_sec;
            if (nb_json_get_i64(s_ipc_buf, "fireAt", &val)) {
                t->fire_at = val;
            } else if (nb_json_get_i64(s_ipc_buf, "delaySec", &val)) {
                t->fire_at = now_sec + val;
            } else {
                t->fire_at = now_sec + 5;
            }
        } else {
            (void)nb_json_get_str(s_ipc_buf, "mode", mode, sizeof(mode));
            t->start_at = nb_json_get_i64(s_ipc_buf, "startAt", &val) ? val : now_sec;
            if (nb_streq(mode, "stopwatch")) {
                t->kind = NB_KIND_LIVE_UP;
                t->fire_at = 0;
            } else if (nb_streq(mode, "text")) {
                t->kind = NB_KIND_LIVE_TEXT;
                t->fire_at = 0;
            } else {
                t->kind = NB_KIND_LIVE_DOWN;
                t->fire_at = nb_json_get_i64(s_ipc_buf, "endAt", &val) ? val : (now_sec + 60);
            }
            /* Show persistent live pill immediately */
            {
                char sub[32];
                if (t->kind == NB_KIND_LIVE_DOWN) {
                    nb_format_hms(sub, sizeof(sub), t->fire_at - now_sec);
                } else if (t->kind == NB_KIND_LIVE_UP) {
                    nb_format_hms(sub, sizeof(sub), now_sec - t->start_at);
                } else {
                    nb_strcopy(sub, sizeof(sub), t->body);
                }
                nb_present_pill(t->pkg, t->id, t->title[0] ? t->title : t->pkg, sub,
                                t->action_uri, t->action_params, 0u, t->accent_rgb, 0u, 1u, idx);
            }
        }
        nb_write_status(dir, (uint32_t)seq64, nb_persist_save(), op);
        return 1;
    }

    nb_write_status(dir, (uint32_t)seq64, NB_ERR_PARSE, op);
    return 1;
}

/* --------------------------------------------------------------------------
 * Periodic tick: scan IPC + evaluate CLOCK_REALTIME schedules & live pills
 * -------------------------------------------------------------------------- */
static void nb_on_poll_tick(const struct canopus_context_v1 *ctx,
                            int32_t timer_id, void *user_data)
{
    uint32_t i;
    int64_t now_sec;
    uint8_t dirty = 0u;
    (void)ctx;
    (void)timer_id;
    (void)user_data;

    g_nb.tick_count++;
    /* Expanded cards stop the frame timer. Bound their lifetime on the shared tick. */
    if (g_nb.pill_timeout_ms && nb_mono_ms() - g_nb.pill_open_ms >= g_nb.pill_timeout_ms)
        nb_dismiss_active();

    /* 1) Poll global IPC dir + fast-path direct open() for tracked/built-in QuickApps (500ms, no opendir) */
    (void)nb_consume_dir(NB_GLOBAL_IPC_DIR, "global");
    if ((g_nb.tick_count % NB_SCAN_DIV) == 0u) {
        uint8_t do_full_scan = 1u;
        if (ctx && ctx->fs && ctx->fs->stat) {
            struct canopus_fs_stat st;
            st.size = 0u;
            st.is_dir = 1u;
            st.mtime = 0u;
            if (ctx->fs->stat(ctx, NB_QA_FILES_ROOT, &st) == CANOPUS_SVC_OK &&
                st.mtime != 0u) {
                if (g_nb.qa_root_stat_valid &&
                    st.mtime == g_nb.qa_root_mtime &&
                    (g_nb.tick_count % NB_SCAN_SAFETY_DIV) != 0u) {
                    do_full_scan = 0u;
                }
                g_nb.qa_root_mtime = st.mtime;
                g_nb.qa_root_stat_valid = 1u;
            }
        }
        /* Full directory discovery for newly installed third-party QuickApps */
        if (do_full_scan) {
            void *d = CALL_FW(fn_opendir_t, FW_NUTTX_OPENDIR)(NB_QA_FILES_ROOT);
            if (d) {
                const uint8_t *ent;
                uint32_t guard = 0u;
                while (guard < 64u && (ent = CALL_FW(fn_readdir_t, FW_NUTTX_READDIR)(d)) != 0) {
                    /* NuttX struct dirent: d_type at +0, d_name at +1 */
                    uint8_t dtype = ent[0];
                    const char *name = (const char *)(ent + 1);
                    guard++;
                    if (name[0] == '\0' || name[0] == '.') continue;
                    if (dtype != 0u && dtype != NB_DT_DIR) continue;
                    {
                        char pkg_dir[sizeof(NB_QA_FILES_ROOT) + NB_PKG_MAX];
                        if (nb_strlen(name) >= NB_PKG_MAX) continue;
                        uint32_t p = nb_append_str(pkg_dir, 0u, sizeof(pkg_dir), NB_QA_FILES_ROOT "/");
                        (void)nb_append_str(pkg_dir, p, sizeof(pkg_dir), name);
                        (void)nb_consume_dir(pkg_dir, name); /* do not starve later packages */
                    }
                }
                (void)CALL_FW(fn_closedir_t, FW_NUTTX_CLOSEDIR)(d);
            }
        }
    } else {
        static const char *const k_builtin_pkgs[] = {
            "com.canopus.store",
            "com.hrv.o65m",
            "com.dbg.o65m"
        };
        uint32_t j;
        char pkg_dir[sizeof(NB_QA_FILES_ROOT) + NB_PKG_MAX];
        /* Fast-path: direct open("notify_cmd.json") on every already-seen QuickApp package */
        for (i = 0u; i < NB_MAX_PKG_TRACK; i++) {
            const char *name = g_nb.pkgs[i].pkg;
            if (!g_nb.pkgs[i].in_use || name[0] == '\0' || nb_streq(name, "global")) continue;
            if (nb_strlen(name) >= NB_PKG_MAX) continue;
            {
                uint32_t p = nb_append_str(pkg_dir, 0u, sizeof(pkg_dir), NB_QA_FILES_ROOT "/");
                (void)nb_append_str(pkg_dir, p, sizeof(pkg_dir), name);
                (void)nb_consume_dir(pkg_dir, name);
            }
        }
        /* Also direct-poll built-in SDK packages on cold boot before their first IPC message */
        for (j = 0u; j < (uint32_t)(sizeof(k_builtin_pkgs) / sizeof(k_builtin_pkgs[0])); j++) {
            const char *bpkg = k_builtin_pkgs[j];
            uint8_t seen = 0u;
            for (i = 0u; i < NB_MAX_PKG_TRACK; i++) {
                if (g_nb.pkgs[i].in_use && nb_streq(g_nb.pkgs[i].pkg, bpkg)) {
                    seen = 1u;
                    break;
                }
            }
            if (!seen) {
                uint32_t p = nb_append_str(pkg_dir, 0u, sizeof(pkg_dir), NB_QA_FILES_ROOT "/");
                (void)nb_append_str(pkg_dir, p, sizeof(pkg_dir), bpkg);
                (void)nb_consume_dir(pkg_dir, bpkg);
            }
        }
    }

    /* 2) Evaluate CLOCK_REALTIME schedules & refresh live countdown pill */
    now_sec = nb_realtime_sec();
    for (i = 0u; i < NB_MAX_TASKS; i++) {
        nb_task_t *t = &g_nb.tasks[i];
        if (!t->in_use) continue;

        if (t->kind == NB_KIND_SCHEDULE && now_sec >= t->fire_at) {
            nb_present_pill(t->pkg, t->id, t->title[0] ? t->title : t->pkg, t->body,
                            t->action_uri, t->action_params, t->duration_ms, t->accent_rgb,
                            t->wake, 0u, -1);
            t->in_use = 0u;
            g_nb.fired_count++;
            dirty = 1u;
        } else if ((t->kind == NB_KIND_LIVE_DOWN || t->kind == NB_KIND_LEASE) && now_sec >= t->fire_at) {
            const char *ft = t->finish_title[0] ? t->finish_title : t->title;
            const char *fb = t->finish_body[0] ? t->finish_body : "计时结束";
            nb_present_pill(t->pkg, t->id, ft[0] ? ft : t->pkg, fb,
                            t->action_uri, t->action_params, t->duration_ms, t->accent_rgb,
                            t->wake, 0u, -1);
            t->in_use = 0u;
            g_nb.fired_count++;
            dirty = 1u;
        } else if ((g_nb.tick_count % NB_LIVE_REFRESH_DIV) == 0u &&
                   g_nb.active_pill_task_idx == (int32_t)i &&
                   g_nb.active_pill_id > 0 &&
                   (t->kind == NB_KIND_LIVE_DOWN || t->kind == NB_KIND_LEASE || t->kind == NB_KIND_LIVE_UP)) {
            const o65m_mvg_api_v1_t *mvg = nb_discover_mvg();
            if (o65m_mvg_has_pill_ex(mvg)) {
                char sub[32];
                int64_t val = (t->kind == NB_KIND_LIVE_UP) ? (now_sec - t->start_at) : (t->fire_at - now_sec);
                nb_format_hms(sub, sizeof(sub), val);
                (void)mvg->update_pill_text((uint32_t)g_nb.active_pill_id, t->title, sub);
            }
        }
    }
    if (dirty || (g_nb.persist_dirty && g_nb.tick_count % NB_SCAN_DIV == 0u))
        g_nb.persist_dirty = (nb_persist_save() != NB_ERR_OK);
}


static void nb_subsys_ensure_init(const struct canopus_context_v1 *ctx)
{
    if (!g_nb.prepared) {
        g_nb.poll_timer_id = -1;
        g_nb.active_pill_id = -1;
        g_nb.active_pill_task_idx = -1;
        g_nb.prepared = 1u;
    }
    g_nb.ctx = ctx;
}

static void nb_subsys_activate(const struct canopus_context_v1 *ctx)
{
    nb_subsys_ensure_init(ctx);
    nb_persist_load();
}

static void nb_subsys_deactivate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    nb_forget_pill();
    nb_persist_save();
    for (uint32_t i = 0u; i < NB_MAX_TASKS; i++) g_nb.tasks[i].in_use = 0u;
}

static void nb_subsys_tick(const struct canopus_context_v1 *ctx)
{
    nb_on_poll_tick(ctx, 0, (void *)0);
}

static void nb_subsys_clear_all(void)
{
    uint32_t i;
    nb_dismiss_active();
    for (i = 0u; i < NB_MAX_TASKS; i++) g_nb.tasks[i].in_use = 0u;
    nb_persist_save();
}
