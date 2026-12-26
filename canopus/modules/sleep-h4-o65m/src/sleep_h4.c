/*
 * sleep_h4.c — HyperOS 4 Unified Sleep + Nocturnal HRV + Manual HRV + Docker Export
 * Target: REDMI Watch 5 eSIM (o65m, FW 3.110.078)
 *
 * Stage 1 Unified Native App (v2.0.0):
 *   - Registers Managed UI entry & Watch Launcher desktop icon ("睡眠 H4")
 *   - Reads stock /data/fitness/view/sleep/view_sleep_v1 + <date>_stage_for_ui
 *   - Streams /data/quickapp/files/com.hrv.o65m/hrv_history.jsonl to slice
 *     nocturnal HRV aligned with the official sleep window (with overnight
 *     slp==1 cluster fallback)
 *   - Built-in 60s manual HRV measurement & background cadence control via
 *     hrv_daemon.wasm (hrv_cmd.txt + hrv_live.json)
 *   - Built-in LAN Docker export trigger & IP editor via hrv_daemon.wasm
 *     (sync:<ip>:<port> -> POST /hrv-export/daemon-sync)
 *   - Strict zero-idle-power policy: NO background timers; 1000 ms LVGL UI
 *     refresh timer runs ONLY while the app is open AND actively measuring
 *     or waiting for a Docker sync result, and is always torn down on close.
 */

#include "canopus_module_entry.h"
#include "canopus_ui.h"
#include "../../h4_health_ui.h"
#include "canopus_target_config.h"
#include "sleep_parser.h"
#define O65M_MVG_CLIENT_ONLY 1
#include "../../motion-vg-o65m/o65m_motion_vg.h"

#define SLEEP_H4_MODULE_ID      "sleep_h4"
#define SLEEP_H4_MODULE_VERSION "2.1.0"

/* Verified NuttX VFS open() flag on o65m (NOT Linux). */
#define NUTTX_O_RDONLY 0x0001

/* Verified LVGL timer symbols on o65m FW 3.110.078 (Thumb bit set). */
#ifndef FW_LV_TIMER_CREATE
#define FW_LV_TIMER_CREATE 0x60a616f5u
#endif
#ifndef FW_LV_TIMER_DEL
#define FW_LV_TIMER_DEL    0x60a61769u
#endif

#define PATH_SLEEP_VIEW "/data/fitness/view/sleep/view_sleep_v1"
#define DIR_HRV_PRIMARY "/data/hrv"
#define DIR_HRV_LEGACY  "/data/quickapp/files/com.hrv.o65m"
#define PATH_HRV_BACKUP "/data/canopus/m.sleep_h4/hrv_backup.jsonl"
#define PATH_V6_SNAPSHOT "/data/canopus/m.sleep_h4/sleep_hrv_v6_snapshot.jsonl"
#define PATH_RES_LAUNCH "/data/canopus/m.sleep_h4/sleep_launcher.bin"
#define PATH_RES_HERO   "/data/canopus/m.sleep_h4/sleep_hero.bin"
#define PATH_RES_NODATA "/data/canopus/m.sleep_h4/sleep_nodata.bin"

/* Views */
#define VIEW_MAIN          0u
#define VIEW_HRV_MEASURE   1u
#define VIEW_DOCKER_EXPORT 2u
#define VIEW_SLEEP_HISTORY 3u

/* Events */
#define EV_REFRESH         1001u
#define EV_LIQUID_CARD     1002u
#define EV_OPEN_HRV        1003u
#define EV_OPEN_EXPORT     1004u
#define EV_OPEN_HISTORY    1005u
#define EV_HRV_TOGGLE      1010u
#define EV_HRV_CYCLE_MODE  1011u
#define EV_SYNC_NOW        1020u
#define EV_IP_TOGGLE_OCT   1021u
#define EV_IP_DEC_10       1022u
#define EV_IP_DEC_1        1023u
#define EV_IP_INC_1        1024u
#define EV_IP_INC_10       1025u
#define EV_SYNC_RESEND     1026u
#define EV_EXPORT_SNAPSHOT 1027u

/* HyperOS 4 Sleep & HRV Palette */
#define H4_RGB_ACCENT 0x7A68FFu
#define H4_RGB_DEEP   0x4A7BFFu
#define H4_RGB_LIGHT  0x46C9F5u
#define H4_RGB_REM    0xB176FFu
#define H4_RGB_HRV    0x32D583u
#define H4_RGB_WARN   0xF79009u
#define H4_RGB_MUTED  0x98A2B3u

typedef int (*nuttx_open_fn)(const char *, int, ...);
typedef void *(*fn_lv_timer_create_t)(void (*)(void *), uint32_t, void *);
typedef void  (*fn_lv_timer_del_t)(void *);

static uint8_t s_view_buf[4096];
static uint8_t s_stage_buf[O65M_SLEEP_STAGE_BLK_SIZE];
static char    s_hrv_buf[640];
static char    s_hist_chunk[2048];
static char    s_hist_line[400];

static struct sleep_h4_summary   s_sleep;
static struct sleep_h4_history   s_history;
static struct sleep_h4_hrv       s_hrv;
static struct sleep_h4_night_hrv s_night;

static const struct canopus_context_v1 *s_ctx = 0;
static struct canopus_ui_context_v1    *s_ui_ctx = 0;
static void                            *s_poll_timer = 0;
static uint8_t  s_ui_open = 0u;
static uint8_t  s_view = VIEW_MAIN;
static uint8_t  s_was_running = 0u;
static uint8_t  s_poll_ticks_left = 0u;
static uint8_t  s_sync_oct[4] = { 192u, 168u, 1u, 100u };
static uint16_t s_sync_port = 8765u;
static uint8_t  s_sync_configured = 0u;
static uint8_t  s_edit_oct_idx = 3u; /* 2 -> 3rd octet, 3 -> 4th octet */
static uint32_t s_sync_cursor_ts = 0u;
static const char *s_hrv_dir = DIR_HRV_PRIMARY;
static uint8_t  s_migrated = 0u;
static uint8_t  s_using_legacy = 0u;

static int32_t render(const struct canopus_context_v1 *ctx,
                      struct canopus_ui_context_v1 *ui);

static uint32_t str_len(const char *s)
{
    uint32_t n = 0u;
    if (s == 0) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

static int str_eq(const char *a, const char *b)
{
    uint32_t i = 0u;
    if (a == 0 || b == 0) return 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return a[i] == b[i];
}

static uint32_t append_str(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (cap == 0u || src == 0) return pos;
    while (src[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = src[i++];
    }
    dst[pos] = '\0';
    return pos;
}

static uint32_t append_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
{
    char tmp[12];
    uint32_t n = 0u;
    if (cap == 0u) return pos;
    if (val == 0u) {
        if (pos + 1u < cap) dst[pos++] = '0';
        dst[pos] = '\0';
        return pos;
    }
    while (val > 0u && n < sizeof(tmp)) {
        tmp[n++] = (char)('0' + (val % 10u));
        val /= 10u;
    }
    while (n > 0u && pos + 1u < cap) {
        dst[pos++] = tmp[--n];
    }
    dst[pos] = '\0';
    return pos;
}

static uint32_t append_u2(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
{
    if (pos + 2u < cap) {
        dst[pos++] = (char)('0' + ((val / 10u) % 10u));
        dst[pos++] = (char)('0' + (val % 10u));
        dst[pos] = '\0';
    }
    return pos;
}

static uint32_t parse_u32_simple(const char *s, uint32_t len)
{
    uint32_t i = 0u;
    uint32_t v = 0u;
    while (i < len && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
    while (i < len && s[i] >= '0' && s[i] <= '9') {
        v = v * 10u + (uint32_t)(s[i] - '0');
        i++;
    }
    return v;
}

static int32_t read_file_raw(const struct canopus_context_v1 *ctx,
                             const char *path, void *buf, uint32_t cap)
{
    uint32_t total = 0u;
    uint8_t *dst = (uint8_t *)buf;

    if (path == 0 || buf == 0 || cap == 0u) return -1;

    if (ctx != 0 && ctx->fs != 0 && ctx->fs->open != 0 &&
        ctx->fs->read != 0 && ctx->fs->close != 0) {
        int32_t fd = ctx->fs->open(ctx, path, CANOPUS_FS_READ);
        if (fd < 0) return -1;
        while (total < cap) {
            int32_t n = ctx->fs->read(ctx, fd, dst + total, cap - total);
            if (n <= 0) break;
            total += (uint32_t)n;
        }
        (void)ctx->fs->close(ctx, fd);
        return (int32_t)total;
    }

    {
        nuttx_open_fn open_fn = (nuttx_open_fn)(uintptr_t)CANOPUS_SUP_NUTTX_OPEN;
        int fd = open_fn(path, NUTTX_O_RDONLY, 0);
        if (fd < 0) return -1;
        while (total < cap) {
            int n = canopus_fw_read(fd, dst + total, cap - total);
            if (n <= 0) break;
            total += (uint32_t)n;
        }
        (void)canopus_fw_close(fd);
        return (int32_t)total;
    }
}

static int write_file_text(const struct canopus_context_v1 *ctx,
                           const char *path, const char *text)
{
    int32_t fd;
    uint32_t len;
    uint32_t off = 0u;

    if (ctx == 0 || ctx->fs == 0 || ctx->fs->open == 0 ||
        ctx->fs->write == 0 || ctx->fs->close == 0 || path == 0 || text == 0) {
        return -1;
    }
    len = str_len(text);
    fd = ctx->fs->open(ctx, path,
                       CANOPUS_FS_WRITE | CANOPUS_FS_CREATE | CANOPUS_FS_TRUNC);
    if (fd < 0) return -1;
    while (off < len) {
        int32_t w = ctx->fs->write(ctx, fd, (const uint8_t *)text + off, len - off);
        if (w <= 0) {
            (void)ctx->fs->close(ctx, fd);
            return -1;
        }
        off += (uint32_t)w;
    }
    (void)ctx->fs->close(ctx, fd);
    return 0;
}

static void build_hrv_path(char *dst, uint32_t cap, const char *dir, const char *name)
{
    uint32_t pos = 0u;
    pos = append_str(dst, pos, cap, dir);
    pos = append_str(dst, pos, cap, "/");
    (void)append_str(dst, pos, cap, name);
}

static int file_exists_readable(const struct canopus_context_v1 *ctx, const char *path)
{
    if (ctx != 0 && ctx->fs != 0 && ctx->fs->open != 0 && ctx->fs->close != 0) {
        int32_t fd = ctx->fs->open(ctx, path, CANOPUS_FS_READ);
        if (fd >= 0) {
            (void)ctx->fs->close(ctx, fd);
            return 1;
        }
        return 0;
    }
    return 0;
}

static int copy_file_if_missing(const struct canopus_context_v1 *ctx,
                                const char *dst, const char *src)
{
    int32_t fd_src;
    int32_t fd_dst;
    if (ctx == 0 || ctx->fs == 0 || ctx->fs->open == 0 ||
        ctx->fs->read == 0 || ctx->fs->write == 0 || ctx->fs->close == 0) {
        return 0;
    }
    if (file_exists_readable(ctx, dst)) return 1;
    fd_src = ctx->fs->open(ctx, src, CANOPUS_FS_READ);
    if (fd_src < 0) return 0;
    fd_dst = ctx->fs->open(ctx, dst, CANOPUS_FS_WRITE | CANOPUS_FS_CREATE | CANOPUS_FS_TRUNC);
    if (fd_dst < 0) {
        (void)ctx->fs->close(ctx, fd_src);
        return 0;
    }
    for (;;) {
        int32_t n = ctx->fs->read(ctx, fd_src, s_hist_chunk, (uint32_t)sizeof(s_hist_chunk));
        int32_t off = 0;
        if (n <= 0) break;
        while (off < n) {
            int32_t w = ctx->fs->write(ctx, fd_dst, s_hist_chunk + off, (uint32_t)(n - off));
            if (w <= 0) break;
            off += w;
        }
    }
    (void)ctx->fs->close(ctx, fd_dst);
    (void)ctx->fs->close(ctx, fd_src);
    return 1;
}

static void ensure_hrv_migration(const struct canopus_context_v1 *ctx)
{
    char p_dst[80];
    char p_src[80];

    if (s_migrated) return;
    s_migrated = 1u;

    /* 1. Try copying legacy QuickApp HRV data into independent /data/hrv/ */
    build_hrv_path(p_dst, sizeof(p_dst), DIR_HRV_PRIMARY, "hrv_history.jsonl");
    build_hrv_path(p_src, sizeof(p_src), DIR_HRV_LEGACY, "hrv_history.jsonl");
    if (!copy_file_if_missing(ctx, p_dst, p_src)) {
        /* Try restoring from sleep_h4 backup if legacy QuickApp was already uninstalled */
        (void)copy_file_if_missing(ctx, p_dst, PATH_HRV_BACKUP);
    }

    build_hrv_path(p_dst, sizeof(p_dst), DIR_HRV_PRIMARY, "hrv_sync_target.txt");
    build_hrv_path(p_src, sizeof(p_src), DIR_HRV_LEGACY, "hrv_sync_target.txt");
    (void)copy_file_if_missing(ctx, p_dst, p_src);

    build_hrv_path(p_dst, sizeof(p_dst), DIR_HRV_PRIMARY, "hrv_sync_ts.txt");
    build_hrv_path(p_src, sizeof(p_src), DIR_HRV_LEGACY, "hrv_sync_ts.txt");
    (void)copy_file_if_missing(ctx, p_dst, p_src);

    /* 2. If /data/hrv/ does not exist yet (pre-reflash firmware), keep a safe backup
     *    inside /data/canopus/m.sleep_h4/ so uninstalling com.hrv.o65m cannot lose history. */
    build_hrv_path(p_dst, sizeof(p_dst), DIR_HRV_PRIMARY, "hrv_history.jsonl");
    if (!file_exists_readable(ctx, p_dst)) {
        build_hrv_path(p_src, sizeof(p_src), DIR_HRV_LEGACY, "hrv_history.jsonl");
        (void)copy_file_if_missing(ctx, PATH_HRV_BACKUP, p_src);
    }
}

static void resolve_hrv_dir(const struct canopus_context_v1 *ctx)
{
    char p[80];
    build_hrv_path(p, sizeof(p), DIR_HRV_PRIMARY, "hrv_live.json");
    if (file_exists_readable(ctx, p)) {
        s_hrv_dir = DIR_HRV_PRIMARY;
        s_using_legacy = 0u;
        return;
    }
    build_hrv_path(p, sizeof(p), DIR_HRV_LEGACY, "hrv_live.json");
    if (file_exists_readable(ctx, p)) {
        s_hrv_dir = DIR_HRV_LEGACY;
        s_using_legacy = 1u;
        return;
    }
    s_hrv_dir = DIR_HRV_PRIMARY;
    s_using_legacy = 0u;
}

static int write_hrv_cmd(const struct canopus_context_v1 *ctx, const char *cmd)
{
    char p[80];
    build_hrv_path(p, sizeof(p), s_hrv_dir, "hrv_cmd.txt");
    return write_file_text(ctx, p, cmd);
}

static void refresh_hrv_live_only(const struct canopus_context_v1 *ctx)
{
    char p[80];
    int32_t n;
    build_hrv_path(p, sizeof(p), s_hrv_dir, "hrv_live.json");
    n = read_file_raw(ctx, p, s_hrv_buf, sizeof(s_hrv_buf) - 1u);
    if (n > 8) {
        s_hrv_buf[n] = '\0';
        (void)sleep_h4_parse_hrv_json(s_hrv_buf, (uint32_t)n, &s_hrv);
    } else {
        s_hrv.valid = 0u;
        s_hrv.running = 0u;
    }
}

static void stream_hrv_history(const struct canopus_context_v1 *ctx)
{
    uint32_t win_start = s_sleep.has_data ? s_sleep.start_ts_utc : 0u;
    uint32_t win_end = s_sleep.has_data ? s_sleep.end_ts_utc : 0u;
    uint32_t cursor = s_hrv.sync_ts > s_sync_cursor_ts ? s_hrv.sync_ts : s_sync_cursor_ts;
    uint32_t line_pos = 0u;
    int overflow = 0;

    sleep_h4_night_hrv_init(&s_night, win_start, win_end, cursor);

    if (ctx != 0 && ctx->fs != 0 && ctx->fs->open != 0 &&
        ctx->fs->read != 0 && ctx->fs->close != 0) {
        char p_hist[80];
        int32_t fd;
        build_hrv_path(p_hist, sizeof(p_hist), s_hrv_dir, "hrv_history.jsonl");
        fd = ctx->fs->open(ctx, p_hist, CANOPUS_FS_READ);
        if (fd < 0) fd = ctx->fs->open(ctx, PATH_HRV_BACKUP, CANOPUS_FS_READ);
        if (fd >= 0) {
            for (;;) {
                int32_t n = ctx->fs->read(ctx, fd, s_hist_chunk, (uint32_t)sizeof(s_hist_chunk));
                int32_t i;
                if (n <= 0) break;
                for (i = 0; i < n; i++) {
                    char ch = s_hist_chunk[i];
                    if (ch == '\n' || ch == '\r') {
                        if (line_pos > 0u && !overflow) {
                            s_hist_line[line_pos] = '\0';
                            sleep_h4_night_hrv_feed_line(&s_night, s_hist_line, line_pos);
                        }
                        line_pos = 0u;
                        overflow = 0;
                    } else if (!overflow) {
                        if (line_pos + 1u < sizeof(s_hist_line)) {
                            s_hist_line[line_pos++] = ch;
                        } else {
                            overflow = 1;
                        }
                    }
                }
            }
            if (line_pos > 0u && !overflow) {
                s_hist_line[line_pos] = '\0';
                sleep_h4_night_hrv_feed_line(&s_night, s_hist_line, line_pos);
            }
            (void)ctx->fs->close(ctx, fd);
        }
    }

    sleep_h4_night_hrv_finish(&s_night);
}

static void load_sync_files(const struct canopus_context_v1 *ctx)
{
    char buf[64];
    char p[80];
    int32_t n;
    build_hrv_path(p, sizeof(p), s_hrv_dir, "hrv_sync_target.txt");
    n = read_file_raw(ctx, p, buf, sizeof(buf) - 1u);
    if (n > 0) {
        buf[n] = '\0';
        if (sleep_h4_parse_sync_target(buf, (uint32_t)n, s_sync_oct, &s_sync_port)) {
            s_sync_configured = 1u;
        }
    }
    build_hrv_path(p, sizeof(p), s_hrv_dir, "hrv_sync_ts.txt");
    n = read_file_raw(ctx, p, buf, sizeof(buf) - 1u);
    if (n > 0) {
        buf[n] = '\0';
        s_sync_cursor_ts = parse_u32_simple(buf, (uint32_t)n);
    } else {
        s_sync_cursor_ts = 0u;
    }
}

static void refresh_sleep_data(const struct canopus_context_v1 *ctx)
{
    int32_t n;

    s_sleep.has_data = 0u;
    s_sleep.has_stages = 0u;
    s_history.count = 0u;
    s_history.avg_min = 0u;
    s_hrv.valid = 0u;

    n = read_file_raw(ctx, PATH_SLEEP_VIEW, s_view_buf, sizeof(s_view_buf));
    if (n >= (int32_t)O65M_SLEEP_REC_SIZE) {
        (void)sleep_h4_parse_view_file(s_view_buf, (uint32_t)n, &s_sleep);
        (void)sleep_h4_parse_view_history(s_view_buf, (uint32_t)n, &s_history);
    }

    if (s_sleep.has_data && s_sleep.date_yyyymmdd > 0u) {
        char stage_path[80];
        uint32_t pos = 0u;
        pos = append_str(stage_path, pos, sizeof(stage_path), "/data/fitness/view/sleep/");
        pos = append_u32(stage_path, pos, sizeof(stage_path), s_sleep.date_yyyymmdd);
        (void)append_str(stage_path, pos, sizeof(stage_path), "_stage_for_ui");

        n = read_file_raw(ctx, stage_path, s_stage_buf, sizeof(s_stage_buf));
        if (n >= (int32_t)O65M_SLEEP_STAGE_BLK_SIZE) {
            (void)sleep_h4_parse_stage_file(s_stage_buf, (uint32_t)n, &s_sleep);
        }
    }

    ensure_hrv_migration(ctx);
    resolve_hrv_dir(ctx);
    load_sync_files(ctx);
    refresh_hrv_live_only(ctx);
    stream_hrv_history(ctx);
}

static void stop_poll_timer(void)
{
    if (s_poll_timer != 0) {
        ((fn_lv_timer_del_t)(uintptr_t)FW_LV_TIMER_DEL)(s_poll_timer);
        s_poll_timer = 0;
    }
    s_poll_ticks_left = 0u;
}

static void poll_timer_cb(void *timer)
{
    (void)timer;
    if (!s_ui_open || s_ctx == 0 || s_ui_ctx == 0) {
        stop_poll_timer();
        return;
    }

    refresh_hrv_live_only(s_ctx);

    if (s_hrv.running) {
        s_was_running = 1u;
    } else {
        if (s_was_running) {
            const o65m_mvg_api_v1_t *mvg = o65m_mvg_discover_api(s_ctx);
            s_was_running = 0u;
            refresh_sleep_data(s_ctx);
            if (mvg && mvg->show_pill) {
                if (str_eq(s_hrv.status, "done_low_quality")) {
                    (void)mvg->show_pill("信号偏弱，请静止后重试", 2200u);
                } else if (str_eq(s_hrv.status, "stopped")) {
                    (void)mvg->show_pill("已停止 HRV 测量", 1500u);
                } else {
                    (void)mvg->show_pill("HRV 测量完成，已记录", 1800u);
                }
            }
            stop_poll_timer();
        } else if (s_poll_ticks_left > 0u) {
            s_poll_ticks_left--;
            if (s_poll_ticks_left == 0u) {
                refresh_sleep_data(s_ctx);
                stop_poll_timer();
            }
        } else {
            stop_poll_timer();
        }
    }

    (void)render(s_ctx, s_ui_ctx);
}

static void start_poll_timer(uint8_t min_ticks)
{
    if (!s_ui_open) return;
    if (min_ticks > s_poll_ticks_left) {
        s_poll_ticks_left = min_ticks;
    }
    if (s_poll_timer == 0) {
        s_poll_timer = ((fn_lv_timer_create_t)(uintptr_t)FW_LV_TIMER_CREATE)(
            poll_timer_cb, 1000u, 0);
    }
}

static const char *animal_label(uint8_t animal)
{
    switch (animal) {
    case SLEEP_ANIMAL_KOALA:   return "考拉 · 规律深睡";
    case SLEEP_ANIMAL_SHEEP:   return "绵羊 · 节律良好";
    case SLEEP_ANIMAL_PENGUIN: return "企鹅 · 均衡作息";
    case SLEEP_ANIMAL_SHARK:   return "鲨鱼 · 时长偏短";
    case SLEEP_ANIMAL_BEAR:    return "棕熊 · 充沛恢复";
    case SLEEP_ANIMAL_OWL:     return "猫头鹰 · 晚睡型";
    default:                   return "待生成睡眠节律";
    }
}

static const char *hrv_mode_label(uint32_t mode)
{
    switch (mode) {
    case 1u: return "智能 (睡20分/醒30分)";
    case 2u: return "高频 (睡10分/醒20分)";
    case 3u: return "省电 (睡30分/醒60分)";
    case 0u: return "已关闭后台自动采集";
    default: return "定时采集";
    }
}

static const char *hrv_live_status_label(void)
{
    if (s_hrv.running) {
        return str_eq(s_hrv.status, "auto_run") ? "后台自动采集中" : "手动测量中 (请保持静止)";
    }
    if (str_eq(s_hrv.status, "done_low_quality")) return "上次信号偏弱，建议重测";
    if (str_eq(s_hrv.status, "stopped")) return "已手动停止";
    if (str_eq(s_hrv.status, "ppg_open_err")) return "PPG 传感器忙，请稍后";
    if (s_hrv.ts > 0u) return "守护进程待命 (零功耗)";
    return "等待 hrv_daemon 就绪";
}

static int32_t add_status(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_tree_v1 *tree,
                          uint32_t key, const char *label, const char *val)
{
    struct canopus_ui_status_row_props_v1 p = {
        sizeof(p), label, str_len(label), val, str_len(val)
    };
    return ctx->ui->status_row(tree, key, &p);
}

static int32_t add_progress(const struct canopus_context_v1 *ctx,
                            struct canopus_ui_tree_v1 *tree,
                            uint32_t key, int32_t val, int32_t max_val,
                            uint32_t fg_rgb)
{
    struct canopus_ui_component_props_v1 p = {
        sizeof(p), "", 0u, "", 0u, 0u,
        CANOPUS_UI_NODE_FLAG_VISIBLE,
        val, 0, max_val, 0, 0u
    };
    int32_t rc = ctx->ui->component(tree, key, CANOPUS_UI_NODE_PROGRESS, &p);
    if (rc == CANOPUS_UI_OK && ctx->ui->node_set_visual != 0) {
        struct canopus_ui_visual_v1 vis = CANOPUS_UI_VISUAL_DEFAULT;
        vis.flags = CANOPUS_UI_VISUAL_FLAG_FOREGROUND_RGB;
        vis.foreground_rgb = fg_rgb;
        (void)ctx->ui->node_set_visual(tree, key, &vis);
    }
    return rc;
}

static int32_t add_hero_image(const struct canopus_context_v1 *ctx,
                              struct canopus_ui_tree_v1 *tree,
                              uint32_t key, const char *path,
                              int16_t w, int16_t h)
{
    struct canopus_ui_component_props_v1 p = {
        sizeof(p), path, str_len(path), "", 0u, 0u,
        CANOPUS_UI_NODE_FLAG_VISIBLE,
        0, 0, 0, 0, 1u
    };
    struct canopus_ui_layout_v1 lay = CANOPUS_UI_LAYOUT_DEFAULT;
    int32_t rc = ctx->ui->component(tree, key, CANOPUS_UI_NODE_IMAGE, &p);
    lay.width = w;
    lay.height = h;
    lay.align = CANOPUS_UI_ALIGN_CENTER;
    if (rc == CANOPUS_UI_OK && ctx->ui->node_set_layout != 0) {
        (void)ctx->ui->node_set_layout(tree, key, &lay);
    }
    return rc;
}

static void format_hm(char *buf, uint32_t cap, uint32_t mins)
{
    uint32_t h = mins / 60u;
    uint32_t m = mins % 60u;
    uint32_t pos = 0u;
    if (h > 0u) {
        pos = append_u32(buf, pos, cap, h);
        pos = append_str(buf, pos, cap, "小时");
    }
    pos = append_u32(buf, pos, cap, m);
    (void)append_str(buf, pos, cap, "分");
}

static void format_stage_val(char *buf, uint32_t cap, uint32_t mins, uint8_t pct)
{
    uint32_t pos = 0u;
    format_hm(buf, cap, mins);
    pos = str_len(buf);
    pos = append_str(buf, pos, cap, " · ");
    pos = append_u32(buf, pos, cap, pct);
    (void)append_str(buf, pos, cap, "%");
}

static void format_ip_port(char *buf, uint32_t cap)
{
    uint32_t pos = 0u;
    pos = append_u32(buf, pos, cap, s_sync_oct[0]);
    pos = append_str(buf, pos, cap, ".");
    pos = append_u32(buf, pos, cap, s_sync_oct[1]);
    pos = append_str(buf, pos, cap, ".");
    pos = append_u32(buf, pos, cap, s_sync_oct[2]);
    pos = append_str(buf, pos, cap, ".");
    pos = append_u32(buf, pos, cap, s_sync_oct[3]);
    pos = append_str(buf, pos, cap, ":");
    (void)append_u32(buf, pos, cap, s_sync_port);
}

static void format_hhmm_utc(char *buf, uint32_t cap, uint32_t ts_utc)
{
    uint32_t loc = (uint32_t)((int64_t)ts_utc + (int64_t)s_sleep.tz_sec);
    uint32_t h = (loc % 86400u) / 3600u;
    uint32_t m = (loc % 3600u) / 60u;
    uint32_t pos = 0u;
    pos = append_u2(buf, pos, cap, h);
    pos = append_str(buf, pos, cap, ":");
    (void)append_u2(buf, pos, cap, m);
}

static int32_t render_main(const struct canopus_context_v1 *ctx,
                           struct canopus_ui_tree_v1 *tree)
{
    int32_t rc = CANOPUS_UI_OK;
    char total_str[32];
    char window_str[32];
    char eff_str[16];
    char deep_str[32];
    char light_str[32];
    char rem_str[32];
    char wake_str[24];
    char hrv_str[40];
    char sub_str[48];

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "睡眠 · HRV", str_len("睡眠 · HRV")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }

    if (!s_sleep.has_data) {
        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_section_props_v1 sec = {
                sizeof(sec), "今日睡眠", str_len("今日睡眠")
            };
            rc = ctx->ui->section(tree, 2u, &sec);
            if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 2u, 0x17162Eu);
        }
        if (rc == CANOPUS_UI_OK) {
            rc = add_hero_image(ctx, tree, 3u, PATH_RES_NODATA, 80, 80);
        }
        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_text_props_v1 t = {
                sizeof(t), "暂无睡眠记录", str_len("暂无睡眠记录"), CANOPUS_UI_TEXT_TITLE
            };
            rc = ctx->ui->text(tree, 4u, &t);
        }
        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_text_props_v1 t = {
                sizeof(t), "佩戴手表入睡后将自动读取原生分期并融合夜间 HRV",
                str_len("佩戴手表入睡后将自动读取原生分期并融合夜间 HRV"),
                CANOPUS_UI_TEXT_DESCRIPTION
            };
            rc = ctx->ui->text(tree, 5u, &t);
        }
        if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    } else {
        uint32_t pos = 0u;
        uint32_t sh = (s_sleep.start_ts_local % 86400u) / 3600u;
        uint32_t sm = (s_sleep.start_ts_local % 3600u) / 60u;
        uint32_t eh = (s_sleep.end_ts_local % 86400u) / 3600u;
        uint32_t em = (s_sleep.end_ts_local % 3600u) / 60u;

        format_hm(total_str, sizeof(total_str), s_sleep.total_min);
        pos = append_u2(window_str, pos, sizeof(window_str), sh);
        pos = append_str(window_str, pos, sizeof(window_str), ":");
        pos = append_u2(window_str, pos, sizeof(window_str), sm);
        pos = append_str(window_str, pos, sizeof(window_str), " - ");
        pos = append_u2(window_str, pos, sizeof(window_str), eh);
        pos = append_str(window_str, pos, sizeof(window_str), ":");
        (void)append_u2(window_str, pos, sizeof(window_str), em);

        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_section_props_v1 sec = {
                sizeof(sec), "总睡眠时长", str_len("总睡眠时长")
            };
            rc = ctx->ui->section(tree, 2u, &sec);
            if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 2u, 0x17162Eu);
        }
        if (rc == CANOPUS_UI_OK) {
            rc = add_hero_image(ctx, tree, 3u, PATH_RES_HERO, 80, 80);
        }
        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_text_props_v1 t = {
                sizeof(t), total_str, str_len(total_str), CANOPUS_UI_TEXT_TITLE
            };
            rc = ctx->ui->text(tree, 4u, &t);
            if (rc == CANOPUS_UI_OK && ctx->ui->node_set_visual != 0) {
                struct canopus_ui_visual_v1 vis = CANOPUS_UI_VISUAL_DEFAULT;
                vis.flags = CANOPUS_UI_VISUAL_FLAG_FOREGROUND_RGB;
                vis.foreground_rgb = H4_RGB_ACCENT;
                (void)ctx->ui->node_set_visual(tree, 4u, &vis);
            }
        }
        if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 5u, "入睡至醒来", window_str);
        if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 6u, "睡眠画像", animal_label(s_sleep.animal));
        if (rc == CANOPUS_UI_OK && s_sleep.efficiency_pct > 0u) {
            pos = append_u32(eff_str, 0u, sizeof(eff_str), s_sleep.efficiency_pct);
            (void)append_str(eff_str, pos, sizeof(eff_str), "%");
            rc = add_status(ctx, tree, 26u, "睡眠效率", eff_str);
        }
        if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

        if (s_sleep.has_stages) {
            format_stage_val(deep_str, sizeof(deep_str), s_sleep.deep_min, s_sleep.deep_pct);
            format_stage_val(light_str, sizeof(light_str), s_sleep.light_min, s_sleep.light_pct);
            format_stage_val(rem_str, sizeof(rem_str), s_sleep.rem_min, s_sleep.rem_pct);
            pos = 0u;
            pos = append_u32(wake_str, pos, sizeof(wake_str), s_sleep.wake_count);
            pos = append_str(wake_str, pos, sizeof(wake_str), "次 · ");
            pos = append_u32(wake_str, pos, sizeof(wake_str), s_sleep.awake_min);
            (void)append_str(wake_str, pos, sizeof(wake_str), "分");

            if (rc == CANOPUS_UI_OK) {
                struct canopus_ui_section_props_v1 sec = {
                    sizeof(sec), "睡眠分期", str_len("睡眠分期")
                };
                rc = ctx->ui->section(tree, 7u, &sec);
                if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 7u, 0x161923u);
            }
            if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 8u, "深睡", deep_str);
            if (rc == CANOPUS_UI_OK) rc = add_progress(ctx, tree, 9u, (int32_t)s_sleep.deep_pct, 100, H4_RGB_DEEP);
            if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 10u, "浅睡", light_str);
            if (rc == CANOPUS_UI_OK) rc = add_progress(ctx, tree, 11u, (int32_t)s_sleep.light_pct, 100, H4_RGB_LIGHT);
            if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 12u, "快速眼动", rem_str);
            if (rc == CANOPUS_UI_OK) rc = add_progress(ctx, tree, 13u, (int32_t)s_sleep.rem_pct, 100, H4_RGB_REM);
            if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 14u, "清醒", wake_str);
            if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
        }
    }

    /* Section 3: Nocturnal HRV Slicing Card (HyperOS 4 Style) */
    if (rc == CANOPUS_UI_OK) {
        const char *sec_title = s_night.has_night
            ? (s_night.used_fallback_cluster ? "夜间 HRV (睡眠聚类)" : "昨夜睡眠 HRV 切片")
            : "心率变异性 (HRV)";
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), sec_title, str_len(sec_title)
        };
        rc = ctx->ui->section(tree, 15u, &sec);
        if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 15u, 0x10231Eu);
    }
    if (s_night.has_night) {
        uint32_t pos = 0u;
        pos = append_u32(hrv_str, pos, sizeof(hrv_str), s_night.avg_rmssd);
        pos = append_str(hrv_str, pos, sizeof(hrv_str), " ms (");
        pos = append_u32(hrv_str, pos, sizeof(hrv_str), s_night.sample_count);
        (void)append_str(hrv_str, pos, sizeof(hrv_str), "次)");
        if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 16u, "夜间均值 RMSSD", hrv_str);

        pos = 0u;
        pos = append_u32(hrv_str, pos, sizeof(hrv_str), s_night.min_rmssd);
        pos = append_str(hrv_str, pos, sizeof(hrv_str), " - ");
        pos = append_u32(hrv_str, pos, sizeof(hrv_str), s_night.max_rmssd);
        (void)append_str(hrv_str, pos, sizeof(hrv_str), " ms");
        if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 21u, "夜间波动区间", hrv_str);

        if (rc == CANOPUS_UI_OK && s_night.recovery_score > 0u) {
            uint32_t sc = s_night.recovery_score > 100u ? 100u : s_night.recovery_score;
            pos = append_u32(hrv_str, 0u, sizeof(hrv_str), sc);
            (void)append_str(hrv_str, pos, sizeof(hrv_str), " / 100");
            rc = add_status(ctx, tree, 22u, "夜间恢复评分", hrv_str);
            if (rc == CANOPUS_UI_OK) rc = add_progress(ctx, tree, 17u, (int32_t)sc, 100, H4_RGB_HRV);
        }
        if (rc == CANOPUS_UI_OK && s_night.avg_bpm > 0u) {
            pos = 0u;
            pos = append_u32(hrv_str, pos, sizeof(hrv_str), s_night.avg_bpm);
            if (s_night.min_bpm > 0u) {
                pos = append_str(hrv_str, pos, sizeof(hrv_str), " / 最低 ");
                pos = append_u32(hrv_str, pos, sizeof(hrv_str), s_night.min_bpm);
            }
            (void)append_str(hrv_str, pos, sizeof(hrv_str), " bpm");
            rc = add_status(ctx, tree, 18u, "夜间心率", hrv_str);
        }
    } else if (s_night.latest_rmssd > 0u || s_hrv.valid) {
        uint32_t rmssd = s_hrv.valid ? s_hrv.rmssd : s_night.latest_rmssd;
        uint32_t bpm = s_hrv.valid ? s_hrv.hr : s_night.latest_bpm;
        uint32_t sc = sleep_h4_hrv_score(rmssd);
        uint32_t pos = append_u32(hrv_str, 0u, sizeof(hrv_str), rmssd);
        (void)append_str(hrv_str, pos, sizeof(hrv_str), " ms");
        if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 16u, "最近 RMSSD", hrv_str);
        if (rc == CANOPUS_UI_OK && sc > 0u) {
            pos = append_u32(hrv_str, 0u, sizeof(hrv_str), sc);
            (void)append_str(hrv_str, pos, sizeof(hrv_str), " / 100");
            rc = add_status(ctx, tree, 22u, "恢复评分", hrv_str);
            if (rc == CANOPUS_UI_OK) rc = add_progress(ctx, tree, 17u, (int32_t)sc, 100, H4_RGB_HRV);
        }
        if (rc == CANOPUS_UI_OK && bpm > 0u) {
            pos = append_u32(hrv_str, 0u, sizeof(hrv_str), bpm);
            (void)append_str(hrv_str, pos, sizeof(hrv_str), " bpm");
            rc = add_status(ctx, tree, 18u, "心率", hrv_str);
        }
    } else {
        struct canopus_ui_text_props_v1 t = {
            sizeof(t), "昨夜窗口暂无 HRV 样本，可点击下方手动测量",
            str_len("昨夜窗口暂无 HRV 样本，可点击下方手动测量"),
            CANOPUS_UI_TEXT_DESCRIPTION
        };
        if (rc == CANOPUS_UI_OK) rc = ctx->ui->text(tree, 16u, &t);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    /* Section 4: Integrated HRV Actions & Tools */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "HRV 测量与导出", str_len("HRV 测量与导出")
        };
        rc = ctx->ui->section(tree, 19u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        uint32_t pos = 0u;
        if (s_hrv.running) {
            pos = append_str(sub_str, pos, sizeof(sub_str), "采集中 ");
            pos = append_u32(sub_str, pos, sizeof(sub_str), s_hrv.sec);
            (void)append_str(sub_str, pos, sizeof(sub_str), "/60s · 点击查看");
        } else if (s_night.total_records > 0u) {
            pos = append_str(sub_str, pos, sizeof(sub_str), "累计 ");
            pos = append_u32(sub_str, pos, sizeof(sub_str), s_night.total_records);
            (void)append_str(sub_str, pos, sizeof(sub_str), " 条 · 手动测60s与历史");
        } else {
            (void)append_str(sub_str, 0u, sizeof(sub_str), "唤醒 hrv_daemon 实时测量");
        }
        {
            struct canopus_ui_action_row_props_v1 act = {
                sizeof(act), "手动测 HRV (60s)", str_len("手动测 HRV (60s)"),
                sub_str, str_len(sub_str),
                EV_OPEN_HRV, 1u
            };
            rc = ctx->ui->action_row(tree, 24u, &act);
        }
    }
    if (rc == CANOPUS_UI_OK) {
        uint32_t pos = 0u;
        if (s_sync_configured) {
            format_ip_port(sub_str, sizeof(sub_str));
            pos = str_len(sub_str);
            if (s_night.unsynced_records > 0u) {
                pos = append_str(sub_str, pos, sizeof(sub_str), " · 待推 ");
                (void)append_u32(sub_str, pos, sizeof(sub_str), s_night.unsynced_records);
            }
        } else {
            (void)append_str(sub_str, 0u, sizeof(sub_str), "配置局域网 IP 并推送到 Docker 看板");
        }
        {
            struct canopus_ui_action_row_props_v1 act = {
                sizeof(act), "导出至本地 Docker", str_len("导出至本地 Docker"),
                sub_str, str_len(sub_str),
                EV_OPEN_EXPORT, 1u
            };
            rc = ctx->ui->action_row(tree, 25u, &act);
        }
    }
    if (rc == CANOPUS_UI_OK) {
        uint32_t pos = 0u;
        if (s_history.count > 0u) {
            pos = append_str(sub_str, pos, sizeof(sub_str), "已记录 ");
            pos = append_u32(sub_str, pos, sizeof(sub_str), s_history.count);
            pos = append_str(sub_str, pos, sizeof(sub_str), " 天 · 均值 ");
            format_hm(sub_str + pos, sizeof(sub_str) - pos, s_history.avg_min);
        } else {
            (void)append_str(sub_str, 0u, sizeof(sub_str), "查看最近 7 晚时长与画像");
        }
        {
            struct canopus_ui_action_row_props_v1 act = {
                sizeof(act), "近 7 日睡眠趋势", str_len("近 7 日睡眠趋势"),
                sub_str, str_len(sub_str),
                EV_OPEN_HISTORY, 1u
            };
            rc = ctx->ui->action_row(tree, 27u, &act);
        }
    }
    if (rc == CANOPUS_UI_OK) {
        int has_viz = o65m_mvg_has_h4_viz(o65m_mvg_discover_api(ctx));
        const char *sub = has_viz ? "VG-Lite 硬件弹簧分期图" : "需在商店安装 o65m_core";
        struct canopus_ui_action_row_props_v1 viz = {
            sizeof(viz), "液态睡眠动效卡 (60fps)", str_len("液态睡眠动效卡 (60fps)"),
            sub, str_len(sub),
            EV_LIQUID_CARD, 1u
        };
        rc = ctx->ui->action_row(tree, 23u, &viz);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), "刷新睡眠与 HRV", str_len("刷新睡眠与 HRV"),
            "重新读取原生睡眠与夜间切片", str_len("重新读取原生睡眠与夜间切片"),
            EV_REFRESH, 1u
        };
        rc = ctx->ui->action_row(tree, 20u, &act);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree); /* page */
    return rc;
}

static int32_t render_hrv_measure(const struct canopus_context_v1 *ctx,
                                  struct canopus_ui_tree_v1 *tree)
{
    int32_t rc = CANOPUS_UI_OK;
    char val_str[48];
    char row_lbl[24];
    char row_val[40];
    uint32_t i;

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "手动测 HRV", str_len("手动测 HRV")
        };
        rc = ctx->ui->navigation_page(tree, 40u, &page);
    }

    /* Section 1: Live Capture Card */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "实时测量", str_len("实时测量")
        };
        rc = ctx->ui->section(tree, 41u, &sec);
        if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 41u, 0x10231Eu);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_status(ctx, tree, 42u, "状态", hrv_live_status_label());
    }
    if (rc == CANOPUS_UI_OK && s_hrv.running) {
        uint32_t sec = s_hrv.sec > 60u ? 60u : s_hrv.sec;
        uint32_t pos = append_u32(val_str, 0u, sizeof(val_str), sec);
        pos = append_str(val_str, pos, sizeof(val_str), " / 60s · ");
        pos = append_u32(val_str, pos, sizeof(val_str), s_hrv.beats);
        pos = append_str(val_str, pos, sizeof(val_str), "搏/");
        pos = append_u32(val_str, pos, sizeof(val_str), s_hrv.pairs);
        (void)append_str(val_str, pos, sizeof(val_str), "对");
        rc = add_status(ctx, tree, 43u, "进度", val_str);
        if (rc == CANOPUS_UI_OK) rc = add_progress(ctx, tree, 44u, (int32_t)sec, 60, H4_RGB_HRV);
    }
    if (rc == CANOPUS_UI_OK && (s_hrv.valid || s_night.latest_rmssd > 0u)) {
        uint32_t rmssd = s_hrv.valid ? s_hrv.rmssd : s_night.latest_rmssd;
        uint32_t sdnn = s_hrv.valid ? s_hrv.sdnn : s_night.latest_sdnn;
        uint32_t bpm = s_hrv.valid ? s_hrv.hr : s_night.latest_bpm;
        uint32_t pos = append_u32(val_str, 0u, sizeof(val_str), rmssd);
        (void)append_str(val_str, pos, sizeof(val_str), " ms");
        rc = add_status(ctx, tree, 45u, "RMSSD", val_str);
        if (rc == CANOPUS_UI_OK && sdnn > 0u) {
            pos = append_u32(val_str, 0u, sizeof(val_str), sdnn);
            (void)append_str(val_str, pos, sizeof(val_str), " ms");
            rc = add_status(ctx, tree, 46u, "SDNN", val_str);
        }
        if (rc == CANOPUS_UI_OK && bpm > 0u) {
            pos = append_u32(val_str, 0u, sizeof(val_str), bpm);
            (void)append_str(val_str, pos, sizeof(val_str), " bpm");
            rc = add_status(ctx, tree, 47u, "心率", val_str);
        }
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    /* Section 2: Controls */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "控制与策略", str_len("控制与策略")
        };
        rc = ctx->ui->section(tree, 48u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        const char *ttl = s_hrv.running ? "停止当前测量" : "开始 60s 手动测量";
        const char *sub = s_hrv.running ? "立即释放 PPG 传感器" : "佩戴贴紧表背，保持静坐 60 秒";
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), ttl, str_len(ttl), sub, str_len(sub), EV_HRV_TOGGLE, 1u
        };
        rc = ctx->ui->action_row(tree, 49u, &act);
    }
    if (rc == CANOPUS_UI_OK) {
        const char *sub = hrv_mode_label(s_hrv.mode);
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), "切换后台采集策略", str_len("切换后台采集策略"),
            sub, str_len(sub), EV_HRV_CYCLE_MODE, 1u
        };
        rc = ctx->ui->action_row(tree, 50u, &act);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    /* Section 3: Recent 5 HRV Records */
    if (rc == CANOPUS_UI_OK && s_night.recent_count > 0u) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "最近记录", str_len("最近记录")
        };
        rc = ctx->ui->section(tree, 51u, &sec);
        if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 51u, 0x161923u);
        for (i = 0u; i < s_night.recent_count && rc == CANOPUS_UI_OK; i++) {
            uint32_t pos = 0u;
            format_hhmm_utc(row_lbl, sizeof(row_lbl), s_night.recent[i].ts);
            if (s_night.recent[i].is_sleep) {
                (void)append_str(row_lbl, str_len(row_lbl), sizeof(row_lbl), " 睡");
            } else if (s_night.recent[i].is_manual) {
                (void)append_str(row_lbl, str_len(row_lbl), sizeof(row_lbl), " 测");
            }
            pos = append_u32(row_val, pos, sizeof(row_val), s_night.recent[i].rmssd);
            pos = append_str(row_val, pos, sizeof(row_val), "ms · ");
            pos = append_u32(row_val, pos, sizeof(row_val), s_night.recent[i].bpm);
            (void)append_str(row_val, pos, sizeof(row_val), "bpm");
            rc = add_status(ctx, tree, 52u + i, row_lbl, row_val);
        }
        if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    }

    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree); /* page */
    return rc;
}

static int32_t render_docker_export(const struct canopus_context_v1 *ctx,
                                    struct canopus_ui_tree_v1 *tree)
{
    int32_t rc = CANOPUS_UI_OK;
    char ip_str[32];
    char cnt_str[40];
    char sync_str[40];
    uint32_t pos = 0u;

    format_ip_port(ip_str, sizeof(ip_str));

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "Docker 局域网导出", str_len("Docker 局域网导出")
        };
        rc = ctx->ui->navigation_page(tree, 70u, &page);
    }

    /* Section 1: Export Status */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "同步概览", str_len("同步概览")
        };
        rc = ctx->ui->section(tree, 71u, &sec);
        if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 71u, 0x161923u);
    }
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 72u, "接收地址", ip_str);
    if (rc == CANOPUS_UI_OK) {
        pos = 0u;
        pos = append_u32(cnt_str, pos, sizeof(cnt_str), s_night.total_records);
        pos = append_str(cnt_str, pos, sizeof(cnt_str), " 条 (新增 ");
        pos = append_u32(cnt_str, pos, sizeof(cnt_str), s_night.unsynced_records);
        (void)append_str(cnt_str, pos, sizeof(cnt_str), ")");
        rc = add_status(ctx, tree, 73u, "本地 HRV 记录", cnt_str);
    }
    if (rc == CANOPUS_UI_OK) {
        if (s_hrv.sync_ok && s_hrv.sync_ts > 0u) {
            pos = append_str(sync_str, 0u, sizeof(sync_str), "已同步 · ");
            format_hhmm_utc(sync_str + pos, sizeof(sync_str) - pos, s_hrv.sync_ts);
        } else if (s_poll_ticks_left > 0u) {
            (void)append_str(sync_str, 0u, sizeof(sync_str), "正在经 bt-net 推送…");
        } else {
            (void)append_str(sync_str, 0u, sizeof(sync_str), "点击下方立即推送");
        }
        rc = add_status(ctx, tree, 74u, "上次状态", sync_str);
    }
    if (rc == CANOPUS_UI_OK) {
        const char *dir_lbl = s_using_legacy ? "旧目录 (已备份)" : "/data/hrv (独立)";
        rc = add_status(ctx, tree, 82u, "数据目录", dir_lbl);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    /* Section 2: Push & IP Editor */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "推送与地址调整", str_len("推送与地址调整")
        };
        rc = ctx->ui->section(tree, 75u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), "立即推送新增至 Docker", str_len("立即推送新增至 Docker"),
            "保存地址并增量同步新增记录",
            str_len("保存地址并增量同步新增记录"),
            EV_SYNC_NOW, 1u
        };
        rc = ctx->ui->action_row(tree, 76u, &act);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), "全部重传至 Docker", str_len("全部重传至 Docker"),
            "重置同步游标并重传全部本地记录",
            str_len("重置同步游标并重传全部本地记录"),
            EV_SYNC_RESEND, 1u
        };
        rc = ctx->ui->action_row(tree, 83u, &act);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), "生成本地睡眠+HRV快照", str_len("生成本地睡眠+HRV快照"),
            "写入 V6 JSONL 至 /data/canopus/m.sleep_h4",
            str_len("写入 V6 JSONL 至 /data/canopus/m.sleep_h4"),
            EV_EXPORT_SNAPSHOT, 1u
        };
        rc = ctx->ui->action_row(tree, 84u, &act);
    }
    if (rc == CANOPUS_UI_OK) {
        const char *ttl = (s_edit_oct_idx == 2u) ? "当前调整: 第 3 段" : "当前调整: 第 4 段";
        const char *sub = (s_edit_oct_idx == 2u) ? "点击切换为调整第 4 段" : "点击切换为调整第 3 段";
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), ttl, str_len(ttl), sub, str_len(sub), EV_IP_TOGGLE_OCT, 1u
        };
        rc = ctx->ui->action_row(tree, 77u, &act);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), "IP 当前段 +1", str_len("IP 当前段 +1"), ip_str, str_len(ip_str), EV_IP_INC_1, 1u
        };
        rc = ctx->ui->action_row(tree, 78u, &act);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), "IP 当前段 -1", str_len("IP 当前段 -1"), ip_str, str_len(ip_str), EV_IP_DEC_1, 1u
        };
        rc = ctx->ui->action_row(tree, 79u, &act);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), "IP 当前段 +10", str_len("IP 当前段 +10"), ip_str, str_len(ip_str), EV_IP_INC_10, 1u
        };
        rc = ctx->ui->action_row(tree, 80u, &act);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), "IP 当前段 -10", str_len("IP 当前段 -10"), ip_str, str_len(ip_str), EV_IP_DEC_10, 1u
        };
        rc = ctx->ui->action_row(tree, 81u, &act);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree); /* page */
    return rc;
}

static int32_t render_sleep_history(const struct canopus_context_v1 *ctx,
                                    struct canopus_ui_tree_v1 *tree)
{
    int32_t rc = CANOPUS_UI_OK;
    char avg_str[32];
    char lbl[24];
    char val[48];
    uint32_t i;

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "近 7 日睡眠", str_len("近 7 日睡眠")
        };
        rc = ctx->ui->navigation_page(tree, 90u, &page);
    }

    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "趋势概览", str_len("趋势概览")
        };
        rc = ctx->ui->section(tree, 91u, &sec);
        if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 91u, 0x17162Eu);
    }

    if (s_history.count == 0u) {
        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_text_props_v1 t = {
                sizeof(t), "暂无多日睡眠记录", str_len("暂无多日睡眠记录"),
                CANOPUS_UI_TEXT_DESCRIPTION
            };
            rc = ctx->ui->text(tree, 92u, &t);
        }
        if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    } else {
        uint32_t pos = 0u;
        format_hm(avg_str, sizeof(avg_str), s_history.avg_min);
        if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 92u, "平均时长", avg_str);
        if (rc == CANOPUS_UI_OK) {
            uint32_t goal_pct = (s_history.avg_min * 100u) / 480u;
            if (goal_pct > 100u) goal_pct = 100u;
            rc = add_progress(ctx, tree, 93u, (int32_t)goal_pct, 100, H4_RGB_ACCENT);
        }
        if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_section_props_v1 sec = {
                sizeof(sec), "每日记录", str_len("每日记录")
            };
            rc = ctx->ui->section(tree, 94u, &sec);
            if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 94u, 0x161923u);
        }
        for (i = 0u; i < s_history.count && rc == CANOPUS_UI_OK; i++) {
            uint32_t d = s_history.days[i].date_yyyymmdd;
            uint32_t mm = (d / 100u) % 100u;
            uint32_t dd = d % 100u;
            pos = 0u;
            pos = append_u2(lbl, pos, sizeof(lbl), mm);
            pos = append_str(lbl, pos, sizeof(lbl), "-");
            (void)append_u2(lbl, pos, sizeof(lbl), dd);

            format_hm(val, sizeof(val), s_history.days[i].total_min);
            if (s_history.days[i].segment_count > 1u) {
                pos = str_len(val);
                pos = append_str(val, pos, sizeof(val), " (");
                pos = append_u32(val, pos, sizeof(val), s_history.days[i].segment_count);
                (void)append_str(val, pos, sizeof(val), "段)");
            }
            rc = add_status(ctx, tree, 95u + i, lbl, val);
        }
        if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    }

    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree); /* page */
    return rc;
}

static int32_t render(const struct canopus_context_v1 *ctx,
                      struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    int32_t rc;

    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK) return rc;

    if (s_view == VIEW_HRV_MEASURE) {
        rc = render_hrv_measure(ctx, tree);
    } else if (s_view == VIEW_DOCKER_EXPORT) {
        rc = render_docker_export(ctx, tree);
    } else if (s_view == VIEW_SLEEP_HISTORY) {
        rc = render_sleep_history(ctx, tree);
    } else {
        rc = render_main(ctx, tree);
    }

    if (rc == CANOPUS_UI_OK) return ctx->ui->tree_commit(tree);
    ctx->ui->tree_abort(tree);
    return rc;
}

static void haptic_click(const struct canopus_context_v1 *ctx)
{
    if (ctx != 0 && ctx->haptics != 0 && ctx->haptics->vibrate_preset != 0) {
        (void)ctx->haptics->vibrate_preset(ctx, CANOPUS_HAPTIC_CLICK);
    }
}

static void step_ip_octet(int32_t delta)
{
    int32_t cur = (int32_t)s_sync_oct[s_edit_oct_idx] + delta;
    while (cur < 0) cur += 255;
    while (cur > 254) cur -= 255;
    if (s_edit_oct_idx == 3u && cur == 0) cur = 1;
    s_sync_oct[s_edit_oct_idx] = (uint8_t)cur;
    s_sync_configured = 1u;
}

static int32_t on_open(const struct canopus_context_v1 *ctx,
                       struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    s_ctx = ctx;
    s_ui_ctx = ui;
    s_ui_open = 1u;
    s_view = VIEW_MAIN;
    refresh_sleep_data(ctx);
    if (s_hrv.running) {
        s_was_running = 1u;
        start_poll_timer(5u);
    }
    return render(ctx, ui);
}

static int32_t on_event(const struct canopus_context_v1 *ctx,
                        struct canopus_ui_context_v1 *ui,
                        const struct canopus_ui_event_v1 *event,
                        void *user_data)
{
    const o65m_mvg_api_v1_t *mvg = o65m_mvg_discover_api(ctx);
    (void)user_data;
    s_ctx = ctx;
    s_ui_ctx = ui;

    if (event->type != CANOPUS_UI_EVENT_ACTIVATE) {
        return CANOPUS_UI_OK;
    }

    switch (event->event_id) {
    case EV_LIQUID_CARD:
        if (o65m_mvg_has_h4_viz(mvg)) {
            uint8_t bars[4];
            uint32_t cols[4];
            uint32_t hero_pct;
            char ttl[32];
            uint32_t pos = 0u;
            uint32_t wake_pct = 0u;
            if (s_sleep.has_data && s_sleep.total_min > 0u) {
                wake_pct = (s_sleep.awake_min * 100u) / s_sleep.total_min;
                if (wake_pct > 100u) wake_pct = 100u;
            }
            bars[0] = s_sleep.has_stages ? s_sleep.deep_pct  : 28u;
            bars[1] = s_sleep.has_stages ? s_sleep.light_pct : 48u;
            bars[2] = s_sleep.has_stages ? s_sleep.rem_pct   : 20u;
            bars[3] = s_sleep.has_stages ? (uint8_t)wake_pct : 4u;
            cols[0] = H4_RGB_DEEP;
            cols[1] = H4_RGB_LIGHT;
            cols[2] = H4_RGB_REM;
            cols[3] = H4_RGB_HRV;
            if (s_night.has_night && s_night.recovery_score > 0u) {
                hero_pct = s_night.recovery_score > 100u ? 100u : s_night.recovery_score;
            } else if (s_hrv.valid && s_hrv.score > 0u) {
                hero_pct = s_hrv.score > 100u ? 100u : s_hrv.score;
            } else if (s_sleep.has_data) {
                hero_pct = (s_sleep.total_min * 100u) / 480u;
                if (hero_pct > 100u) hero_pct = 100u;
            } else {
                hero_pct = 82u;
            }
            pos = append_str(ttl, pos, sizeof(ttl), "睡眠 ");
            if (s_sleep.has_data) {
                format_hm(ttl + pos, sizeof(ttl) - pos, s_sleep.total_min);
            } else {
                (void)append_str(ttl, pos, sizeof(ttl), "演示");
            }
            haptic_click(ctx);
            (void)mvg->show_gauge_viz(ttl, hero_pct, H4_RGB_ACCENT, bars, cols);
        } else if (mvg && mvg->show_pill) {
            (void)mvg->show_pill("请先在商店安装 o65m_core", 2200u);
        }
        return CANOPUS_UI_OK;

    case EV_REFRESH:
        haptic_click(ctx);
        refresh_sleep_data(ctx);
        if (mvg && mvg->show_pill) (void)mvg->show_pill("睡眠与 HRV 已刷新", 1500u);
        return render(ctx, ui);

    case EV_OPEN_HRV:
        haptic_click(ctx);
        s_view = VIEW_HRV_MEASURE;
        refresh_sleep_data(ctx);
        if (s_hrv.running) start_poll_timer(5u);
        return render(ctx, ui);

    case EV_OPEN_EXPORT:
        haptic_click(ctx);
        s_view = VIEW_DOCKER_EXPORT;
        refresh_sleep_data(ctx);
        return render(ctx, ui);

    case EV_OPEN_HISTORY:
        haptic_click(ctx);
        s_view = VIEW_SLEEP_HISTORY;
        refresh_sleep_data(ctx);
        return render(ctx, ui);

    case EV_HRV_TOGGLE:
        haptic_click(ctx);
        if (s_hrv.running) {
            if (write_hrv_cmd(ctx, "stop\n") == 0) {
                if (mvg && mvg->show_pill) (void)mvg->show_pill("已发送停止指令", 1400u);
                start_poll_timer(4u);
            }
        } else {
            if (write_hrv_cmd(ctx, "start\n") == 0) {
                s_was_running = 1u;
                s_hrv.running = 1u;
                s_hrv.sec = 0u;
                if (mvg && mvg->show_pill) (void)mvg->show_pill("开始 60s HRV 测量", 1600u);
                start_poll_timer(6u);
            } else if (mvg && mvg->show_pill) {
                (void)mvg->show_pill("写入指令失败，请检查存储", 1800u);
            }
        }
        return render(ctx, ui);

    case EV_HRV_CYCLE_MODE: {
        const char *next_cmd = "mode:smart\n";
        const char *toast = "策略: 智能模式";
        haptic_click(ctx);
        if (s_hrv.mode == 1u) {
            next_cmd = "mode:high\n";
            toast = "策略: 高频模式";
            s_hrv.mode = 2u;
        } else if (s_hrv.mode == 2u) {
            next_cmd = "mode:eco\n";
            toast = "策略: 省电模式";
            s_hrv.mode = 3u;
        } else if (s_hrv.mode == 3u) {
            next_cmd = "mode:off\n";
            toast = "已关闭后台自动采集";
            s_hrv.mode = 0u;
        } else {
            next_cmd = "mode:smart\n";
            toast = "策略: 智能模式";
            s_hrv.mode = 1u;
        }
        (void)write_hrv_cmd(ctx, next_cmd);
        if (mvg && mvg->show_pill) (void)mvg->show_pill(toast, 1600u);
        start_poll_timer(3u);
        return render(ctx, ui);
    }

    case EV_SYNC_NOW: {
        char cmd[48];
        uint32_t pos = 0u;
        haptic_click(ctx);
        pos = append_str(cmd, pos, sizeof(cmd), "sync:");
        format_ip_port(cmd + pos, sizeof(cmd) - pos);
        pos = str_len(cmd);
        (void)append_str(cmd, pos, sizeof(cmd), "\n");
        if (write_hrv_cmd(ctx, cmd) == 0) {
            s_sync_configured = 1u;
            if (mvg && mvg->show_pill) (void)mvg->show_pill("已触发 Docker 增量同步", 1800u);
            start_poll_timer(8u);
        } else if (mvg && mvg->show_pill) {
            (void)mvg->show_pill("同步指令写入失败", 1800u);
        }
        return render(ctx, ui);
    }

    case EV_SYNC_RESEND: {
        char cmd[56];
        uint32_t pos = 0u;
        haptic_click(ctx);
        pos = append_str(cmd, pos, sizeof(cmd), "sync:resend:");
        format_ip_port(cmd + pos, sizeof(cmd) - pos);
        pos = str_len(cmd);
        (void)append_str(cmd, pos, sizeof(cmd), "\n");
        if (write_hrv_cmd(ctx, cmd) == 0) {
            s_sync_configured = 1u;
            s_sync_cursor_ts = 0u;
            if (mvg && mvg->show_pill) (void)mvg->show_pill("已重置游标，正在全量重传", 2000u);
            start_poll_timer(10u);
        } else if (mvg && mvg->show_pill) {
            (void)mvg->show_pill("重传指令写入失败", 1800u);
        }
        return render(ctx, ui);
    }

    case EV_EXPORT_SNAPSHOT: {
        char line[320];
        uint32_t n;
        haptic_click(ctx);
        if (!s_sleep.has_data) {
            if (mvg && mvg->show_pill) (void)mvg->show_pill("暂无睡眠记录可导出", 1600u);
            return CANOPUS_UI_OK;
        }
        n = sleep_h4_format_export_jsonl(line, sizeof(line), &s_sleep, &s_night);
        if (n > 0u && write_file_text(ctx, PATH_V6_SNAPSHOT, line) == 0) {
            if (mvg && mvg->show_pill) (void)mvg->show_pill("已生成 V6 快照 JSONL", 1800u);
        } else if (mvg && mvg->show_pill) {
            (void)mvg->show_pill("快照写入失败，请检查存储", 1800u);
        }
        return CANOPUS_UI_OK;
    }

    case EV_IP_TOGGLE_OCT:
        haptic_click(ctx);
        s_edit_oct_idx = (s_edit_oct_idx == 3u) ? 2u : 3u;
        return render(ctx, ui);

    case EV_IP_INC_1:
        haptic_click(ctx);
        step_ip_octet(1);
        return render(ctx, ui);

    case EV_IP_DEC_1:
        haptic_click(ctx);
        step_ip_octet(-1);
        return render(ctx, ui);

    case EV_IP_INC_10:
        haptic_click(ctx);
        step_ip_octet(10);
        return render(ctx, ui);

    case EV_IP_DEC_10:
        haptic_click(ctx);
        step_ip_octet(-10);
        return render(ctx, ui);

    default:
        break;
    }

    return CANOPUS_UI_OK;
}

static int32_t on_back(const struct canopus_context_v1 *ctx,
                       struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    if (s_view != VIEW_MAIN) {
        s_view = VIEW_MAIN;
        refresh_sleep_data(ctx);
        (void)render(ctx, ui);
        return 0;
    }
    return 1;
}

static void on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)ctx;
    (void)user_data;
    s_ui_open = 0u;
    s_view = VIEW_MAIN;
    s_ui_ctx = 0;
    stop_poll_timer();
}

static const struct canopus_ui_entry_v1 s_ui_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "睡眠 H4",
    on_open,
    on_event,
    on_back,
    on_close,
    0,
    0,
    0,
    0,
};

static const struct canopus_app_entry_v1 s_launcher_entry = {
    sizeof(struct canopus_app_entry_v1),
    "睡眠 H4",
    PATH_RES_LAUNCH,
    0,
    0u,
};

static int32_t mod_prepare(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    return 0;
}

static int32_t mod_activate(const struct canopus_context_v1 *ctx)
{
    int32_t rc;
    if (ctx == 0 || ctx->ui == 0) return -1;
    s_ctx = ctx;
    rc = ctx->ui->set_entry(ctx, &s_ui_entry);
    if (rc == 0 && canopus_services_has(ctx, CANOPUS_SVC_LAUNCHER, 1) &&
        ctx->launcher != 0 && ctx->launcher->register_app != 0) {
        /* Register desktop Launcher icon (gracefully ignored if BUSY/unsupported). */
        (void)ctx->launcher->register_app(ctx, &s_launcher_entry);
    }
    return rc;
}

static int32_t mod_deactivate(const struct canopus_context_v1 *ctx)
{
    s_ui_open = 0u;
    s_ui_ctx = 0;
    stop_poll_timer();
    if (ctx != 0 && ctx->ui != 0) {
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
    SLEEP_H4_MODULE_ID,
    SLEEP_H4_MODULE_VERSION,
    "o65m-sleep-h4",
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
