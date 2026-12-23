/* Exercise the embedded notification bridge and HRV reader in memory. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#define O65M_MVG_CLIENT_ONLY
#include "o65m_motion_vg.h"
#include "o65m_frosted_glass.h"
/* Mock the rendering boundary, never execute a watch address on the host. */
static int64_t clock_sec = 100;
static int launches, fail_show, next_pill, dismissed;
static struct { int conflict_fg, conflict_mvg; } g_core;
static struct { void *overlay_root, *pill_timer, *anim_timer; int draw_errors; } g_mvg;
static struct { uint8_t radius, rim_highlight, dark_lift; int ipc_count; } g_fg;
#define FG_CANVAS_W 112u
#define FG_CANVAS_H 128u
enum { MVG_MODE_LIQUID_PILL, MVG_MODE_MORPH_TOGGLES, MVG_MODE_BREATH_VIZ, MVG_MODE_GAUGE_VIZ };
static void mvg_open_demo(uint32_t mode) { (void)mode; g_mvg.overlay_root = &g_mvg; }
static uint32_t fg_parse_hex32(const char *s) { (void)s; return 0; }
static int fg_api_capture_to_png(const char *path, uint16_t w, uint16_t h, const o65m_fg_params_t *params) {
    (void)path; (void)w; (void)h; (void)params;
    return 0;
}
static int32_t mvg_show_island(const char *title, const char *sub, uint32_t duration, uint32_t accent,
                                int32_t progress, uint8_t persistent, o65m_mvg_pill_cb_t cb, void *arg) {
    (void)title; (void)sub; (void)duration; (void)accent; (void)persistent; (void)cb; (void)arg;
    assert(progress >= -1 && progress <= 100);
    return fail_show ? -1 : ++next_pill;
}
static int media_calls, media_last_progress, media_last_playing;
static char media_last_title[64], media_last_artist[64];
static int32_t mvg_show_or_update_qa_media_island(const char *title, const char *artist,
                                                  uint8_t is_playing, int32_t progress_pct,
                                                  uint32_t accent_rgb,
                                                  o65m_mvg_pill_cb_t cb, void *user_data) {
    (void)accent_rgb; (void)cb; (void)user_data;
    assert(progress_pct >= -1 && progress_pct <= 100);
    media_calls++;
    media_last_playing = (int)is_playing;
    media_last_progress = progress_pct;
    snprintf(media_last_title, sizeof(media_last_title), "%s", title ? title : "");
    snprintf(media_last_artist, sizeof(media_last_artist), "%s", artist ? artist : "");
    return fail_show ? -1 : ++next_pill;
}
static void mvg_island_configure_mini_window(const char *a, const char *b, uint8_t expanded) {
    (void)a; (void)b; (void)expanded;
}
static int32_t show(const o65m_mvg_pill_opts_t *opts) { (void)opts; return ++next_pill; }
static int32_t update(uint32_t id, const char *a, const char *b) { (void)id; (void)a; (void)b; return 0; }
static int32_t dismiss(uint32_t id) { dismissed = (int)id; return 0; }
static const o65m_mvg_api_v1_t s_mvg_api_v1 = {
    .struct_size = sizeof(o65m_mvg_api_v1_t), .show_pill_ex = show, .update_pill_text = update,
    .dismiss_pill = dismiss
};
static int launch(const char *pkg, const uint8_t *fp) {
    assert(!strcmp(pkg, "app") && !fp);
    return ++launches;
}
static void *no_dirs(const char *path) { (void)path; return NULL; }
#define FW_QUICKAPP_LAUNCH_APP launch
#define FW_NUTTX_OPENDIR no_dirs

#define CANOPUS_FS_READ 1
#define CANOPUS_FS_WRITE 2
#define CANOPUS_FS_CREATE 4
#define CANOPUS_FS_TRUNC 8
struct canopus_context_v1;
typedef const struct canopus_context_v1 *context;
#define CANOPUS_SVC_OK 0
#define CANOPUS_FS_PATH_MAX 256u
#define CANOPUS_LOG_INFO 1
struct canopus_fs_dirent { char name[64]; uint8_t is_dir; };
struct canopus_fs_stat { uint32_t size; uint8_t is_dir; uint32_t mtime; };
struct fake_fs {
    int (*open)(context, const char *, uint32_t);
    int (*read)(context, int, void *, uint32_t);
    int (*write)(context, int, const void *, uint32_t);
    int (*close)(context, int);
    int (*rename)(context, const char *, const char *);
    int (*exists)(context, const char *);
    void *(*opendir)(context, const char *);
    int (*readdir)(context, void *, struct canopus_fs_dirent *);
    int (*closedir)(context, void *);
    int (*stat)(context, const char *, struct canopus_fs_stat *);
    int (*remove)(context, const char *);
};
struct canopus_context_v1 {
    const struct fake_fs *fs;
    struct { void (*write)(context, int, const char *); } *log;
    struct { uint32_t (*monotonic_ms)(context); } *time;
    struct { int (*post)(context, const char *, const char *); } *notify;
};
static int mock_clock(uint32_t clk, void *ts) {
    (void)clk;
    memcpy(ts, &clock_sec, sizeof(clock_sec));
    return 0;
}
#define FW_NUTTX_CLOCK_GETTIME mock_clock
#include "core_notify_bridge.inc.c"
static uint8_t core_path_exists(const struct canopus_context_v1 *ctx, const char *path);
#include "core_hrv_reader.inc.c"
#include "core_fw_version.inc.c"
#define fg_append_str nb_append_str
#define fg_append_u32 nb_append_i64
#include "core_mass_gc.inc.c"

static int in_dir, entry_idx, removed, kill_gc, pending, resumed;
static int exists(context ctx, const char *path) {
    (void)ctx;
    return !strcmp(path, MASS_GC_KILL_SWITCH) ? kill_gc : pending;
}
static void *dir_open(context ctx, const char *path) {
    (void)ctx; (void)path;
    assert(!in_dir);
    in_dir = 1;
    entry_idx = 0;
    return &entry_idx;
}
static int dir_read(context ctx, void *dir, struct canopus_fs_dirent *ent) {
    (void)ctx; (void)dir;
    if (entry_idx++) return 1;
    strcpy(ent->name, "test.canopus");
    ent->is_dir = 0;
    return 0;
}
static int dir_close(context ctx, void *dir) {
    (void)ctx; (void)dir;
    in_dir = 0;
    return 0;
}
static int file_stat(context ctx, const char *path, struct canopus_fs_stat *st) {
    (void)ctx; (void)path;
    st->size = 100;
    st->is_dir = 0;
    st->mtime = (!in_dir && resumed) ? (uint32_t)clock_sec : MASS_GC_MIN_VALID_EPOCH_S;
    return 0;
}
static int file_remove(context ctx, const char *path) {
    (void)ctx;
    assert(!in_dir && strcmp(path, "/data/mass/test.canopus"));
    removed++;
    return 0;
}
static void sweep(context ctx) {
    assert(mass_gc_run_once(ctx) == 2);
    assert(mass_gc_run_once(ctx) == 2);
    assert(mass_gc_run_once(ctx) == 1);
}
static void test_gc(context ctx) {
    assert(!mass_gc_candidate("/data/mass", "active.zip"));
    assert(!mass_gc_candidate("/data/mass/tmp", "../live"));
    assert(!mass_gc_candidate(MASS_GC_STAGE, "index.json"));
    assert(mass_gc_candidate("/data/mass", "transfer.part"));
    assert(!mass_gc_run_once(ctx));
    clock_sec = MASS_GC_MIN_VALID_EPOCH_S + 21599;
    sweep(ctx);
    assert(!removed);
    clock_sec++;
    kill_gc = 1;
    assert(mass_gc_run_once(ctx) && !removed);
    kill_gc = 0;
    resumed = 1;
    sweep(ctx);
    assert(!removed);
    resumed = 0;
    pending = 1;
    sweep(ctx);
    assert(removed == 1);
    pending = 0;
    mass_gc_subsys_activate(ctx);
    g_mass_gc.ticks_until_run = 0;
    g_mvg.pill_timer = &g_mvg;
    mass_gc_subsys_tick(ctx);
    assert(g_mass_gc.next_dir == 0 && removed == 1);
    g_mvg.pill_timer = NULL;
    sweep(ctx);
    assert(removed == 3);
    clock_sec = 100;
}

enum { CMD, STATUS, TMP, SAVED, HISTORY, ACTION, FW_VER, ROM_REV, RCS, U_SH, FILE_COUNT };
static char files[FILE_COUNT][32768];
static unsigned cursor;
static int fail_write;
static int fw_present[FILE_COUNT];

static uint8_t core_path_exists(context ctx, const char *path) {
    int fd;
    if (!ctx || !ctx->fs || !ctx->fs->open || !ctx->fs->close) return 0u;
    fd = ctx->fs->open(ctx, path, CANOPUS_FS_READ);
    if (fd >= 0) {
        (void)ctx->fs->close(ctx, fd);
        return 1u;
    }
    return 0u;
}

static int fs_open(context ctx, const char *path, uint32_t flags) {
    (void)ctx;
    int fd;
    if (!strcmp(path, "notify_schedules.json")) fd = SAVED;
    else if (!strcmp(path, "notify_schedules.tmp")) fd = TMP;
    else if (!strcmp(path, "/test/notify_cmd.json")) fd = CMD;
    else if (!strcmp(path, "/test/notify_status.json")) fd = STATUS;
    else if (!strcmp(path, CORE_HRV_HISTORY_PATH)) fd = HISTORY;
    else if (!strcmp(path, NB_QA_FILES_ROOT "/app/notify_action.json")) fd = ACTION;
    else if (!strcmp(path, CORE_FW_VERSION_PATH)) { if (!fw_present[FW_VER]) return -1; fd = FW_VER; }
    else if (!strcmp(path, CORE_FW_ROM_REV_PATH)) { if (!fw_present[ROM_REV]) return -1; fd = ROM_REV; }
    else if (!strcmp(path, CORE_FW_RCS_PATH)) { if (!fw_present[RCS]) return -1; fd = RCS; }
    else if (!strcmp(path, CORE_FW_U_SH_PATH)) { if (!fw_present[U_SH]) return -1; fd = U_SH; }
    else return -1;
    if (flags & CANOPUS_FS_TRUNC) files[fd][0] = 0;
    cursor = 0;
    return fd;
}
static int fs_read(context ctx, int fd, void *data, uint32_t len) {
    (void)ctx;
    unsigned avail = strlen(files[fd]) - cursor;
    if (len > avail) len = avail;
    if ((fd == SAVED || fd == HISTORY) && len > 73) len = 73;
    memcpy(data, files[fd] + cursor, len);
    cursor += len;
    return (int)len;
}
static int fs_write(context ctx, int fd, const void *data, uint32_t len) {
    (void)ctx;
    if (fail_write && fd == TMP) return -1;
    assert(cursor + len < sizeof(files[fd]));
    memcpy(files[fd] + cursor, data, len);
    cursor += len;
    files[fd][cursor] = 0;
    return (int)len;
}
static int fs_close(context ctx, int fd) { (void)ctx; (void)fd; return 0; }
static int fs_rename(context ctx, const char *from, const char *to) {
    (void)ctx;
    assert(!strcmp(from, "notify_schedules.tmp") && !strcmp(to, "notify_schedules.json"));
    strcpy(files[SAVED], files[TMP]);
    return 0;
}

static void command(unsigned seq, const char *fields, int code) {
    char expected[40];
    snprintf(files[CMD], sizeof(files[CMD]), "{\"seq\":%u,%s}", seq, fields);
    assert(nb_consume_dir("/test", "app"));
    snprintf(expected, sizeof(expected), "\"seq\":%u,\"code\":%d,", seq, code);
    assert(strstr(files[STATUS], expected));
}

static void test_island(context ctx) {
    const char *hosted = "\"op\":\"bg_lease\",\"mode\":\"hosted\",\"id\":\"one\",\"ttlSec\":60,"
                         "\"endAt\":155,\"stopUri\":\"pages/index\",\"stopParams\":{\"cmd\":\"stop\"}";
    command(4, hosted, 0);
    assert(g_nb.tasks[0].fire_at == 155 && files[SAVED][0]);
    int first = next_pill;
    command(5, hosted, 0);
    nb_on_pill_event(first, O65M_MVG_PILL_EV_SECONDARY, NULL);
    assert(!launches && g_nb.tasks[0].in_use);
    nb_on_pill_event(next_pill, O65M_MVG_PILL_EV_DISMISS, NULL);
    assert(!launches && g_nb.tasks[0].in_use);
    command(6, hosted, 0);
    nb_on_pill_event(next_pill, O65M_MVG_PILL_EV_SECONDARY, NULL);
    nb_on_pill_event(next_pill, O65M_MVG_PILL_EV_SECONDARY, NULL);
    assert(launches == 1 && strstr(files[ACTION], "\"cmd\":\"stop\""));
    assert(!g_nb.tasks[0].in_use && !files[SAVED][0]);
    nb_persist_load();
    assert(!nb_count_active_tasks(NULL));
    command(7, "\"op\":\"bg_lease\",\"id\":\"x\",\"mode\":\"unknown\"", NB_ERR_PARSE);
    command(8, "\"op\":\"bg_lease\",\"id\":\"x\",\"mode\":\"lease\"", 0);
    assert(g_nb.tasks[0].kind == NB_KIND_LEASE && !files[SAVED][0]);
    command(9, "\"op\":\"live_end\",\"id\":\"x\"", 0);
    assert(dismissed == next_pill && !nb_count_active_tasks(NULL));
    command(10, "\"op\":\"mini_window\",\"id\":\"x\",\"persistent\":false,\"durationMs\":1000", 0);
    nb_subsys_tick(ctx);
    assert(dismissed != next_pill);
    nb_subsys_tick(ctx);
    assert(dismissed == next_pill);
    command(11, "\"op\":\"bg_lease\",\"id\":\"x\",\"mode\":\"tombstone\",\"ttlSec\":60", 0);
    assert(g_nb.pill_timeout_ms == 60000u);
    command(12, "\"op\":\"cancel\",\"id\":\"x\"", 0);
    assert(dismissed == next_pill);
    fail_show = 1;
    command(13, hosted, NB_ERR_STORAGE);
    assert(!nb_count_active_tasks(NULL));
    fail_show = 0;
    command(14, "\"op\":\"glass_capture\",\"out\":\"notify_cmd.json\"", NB_ERR_PARSE);
    command(15, "\"op\":\"mini_window\",\"id\":\"x\",\"validUntil\":99", NB_ERR_BLOCKED);
    g_core.conflict_mvg = 1;
    command(16, hosted, NB_ERR_BLOCKED);
    g_core.conflict_mvg = 0;
}

int main(void) {
    const struct fake_fs fs = {fs_open, fs_read, fs_write, fs_close, fs_rename,
        exists, dir_open, dir_read, dir_close, file_stat, file_remove};
    const struct canopus_context_v1 ctx = {.fs = &fs};
    /* hrv_daemon emits up to 384 bytes per line, with bpm rather than hr.
     * A partial write must not displace the last complete measurement. */
    snprintf(files[HISTORY], sizeof(files[HISTORY]),
             "{\"rmssd\":35,\"hr\":61}\r\n{\"ts\":1,\"rmssd\":42.1,\"bpm\":57.4,\"pad\":\"%260s\"}\n"
             "{\"ts\":2,\"rmssd\":78", "");
    core_hrv_refresh(&ctx);
    assert(g_core_hrv.has_record && g_core_hrv.record_count == 2);
    assert(g_core_hrv.latest_rmssd == 42 && g_core_hrv.latest_hr == 57);
    strcat(files[HISTORY], ",\"hr\":59}");
    core_hrv_refresh(&ctx);
    assert(g_core_hrv.record_count == 3 && g_core_hrv.latest_hr == 59);
    assert(g_core_hrv.latest_rmssd == 78);

    nb_subsys_activate(&ctx);
    char title[6];
    assert(nb_json_get_str("{\"title\":\"提醒\"}", "title", title, sizeof(title)));
    assert(!strcmp(title, "提"));
    strcpy(files[CMD], "{\"seq\":1,\"op\":\"schedule\",\"id\":\"x\",\"delaySec\":10,"
           "\"params\":{\"id\":1,\"fireAt\":300},\"title\":\"提醒\"}");
    assert(nb_consume_dir("/test", "app"));
    assert(strstr(files[STATUS], "\"ok\":true"));
    assert(files[SAVED][0] == '{');
    assert(g_nb.tasks[0].fire_at == 110);
    assert(!nb_consume_dir("/test", "app"));

    /* The final ACK survives even after the reminder fired and left the queue. */
    nb_subsys_clear_all();
    memset(&g_nb, 0, sizeof(g_nb));
    nb_subsys_activate(&ctx);
    assert(!nb_consume_dir("/test", "app"));
    assert(!nb_count_active_tasks(NULL));

    strcpy(files[CMD], "{\"seq\":2,\"op\":\"probe\"");
    assert(!nb_consume_dir("/test", "app"));
    strcat(files[CMD], "}");
    assert(nb_consume_dir("/test", "app"));
    assert(strstr(files[STATUS], "\"seq\":2"));

    fail_write = 1;
    strcpy(files[CMD], "{\"seq\":3,\"op\":\"schedule\",\"id\":\"test\"}");
    assert(nb_consume_dir("/test", "app"));
    assert(strstr(files[STATUS], "\"code\":5"));
    fail_write = 0;
    nb_subsys_clear_all();

    test_island(&ctx);

    /* QuickApp Media Live Island (op: "media") with progress bar & dismiss */
    strcpy(files[CMD], "{\"seq\":200,\"op\":\"media\",\"id\":\"qa_music\",\"active\":true,"
           "\"title\":\"晴天\",\"artist\":\"周杰伦\",\"playing\":true,\"progress\":64,"
           "\"uri\":\"pages/player\",\"params\":{\"track\":1}}");
    assert(nb_consume_dir("/test", "app"));
    assert(strstr(files[STATUS], "\"ok\":true"));
    assert(media_calls == 1 && media_last_playing == 1 && media_last_progress == 64);
    assert(!strcmp(media_last_title, "晴天") && !strcmp(media_last_artist, "周杰伦"));
    strcpy(files[CMD], "{\"seq\":201,\"op\":\"media\",\"id\":\"qa_music\",\"active\":false}");
    assert(nb_consume_dir("/test", "app"));
    assert(strstr(files[STATUS], "\"ok\":true"));
    assert(dismissed > 0);

    test_gc(&ctx);

    /* All 16 maximum-size tasks, split reads and an interrupted next save. */
    for (unsigned i = 0; i < NB_MAX_TASKS; ++i) {
        nb_task_t *t = &g_nb.tasks[i];
        t->in_use = 1;
        t->kind = NB_KIND_LIVE_DOWN;
        t->fire_at = 351;
        t->accent_rgb = 0x123456;
        snprintf(t->pkg, sizeof(t->pkg), "pkg%u", i / NB_MAX_PER_PKG);
        snprintf(t->id, sizeof(t->id), "id%u", i);
        memset(t->title, '"', sizeof(t->title)-1);
        memset(t->body, '\\', sizeof(t->body)-1);
        memset(t->finish_title, 'a', sizeof(t->finish_title)-1);
        memset(t->finish_body, 'b', sizeof(t->finish_body)-1);
        memset(t->action_uri, 'x', sizeof(t->action_uri)-1);
        strcpy(t->action_params, "{\"id\":42}");
    }
    nb_persist_save();
    assert(strlen(files[SAVED]) > 8192);
    fail_write = 1;
    g_nb.tasks[0].in_use = 0;
    nb_persist_save();
    fail_write = 0;
    memset(&g_nb, 0, sizeof(g_nb));
    nb_subsys_activate(&ctx);
    assert(nb_count_active_tasks(NULL) == NB_MAX_TASKS);
    nb_task_t *last = &g_nb.tasks[NB_MAX_TASKS - 1];
    assert(last->accent_rgb == 0x123456 && last->vibrate == 0);
    assert(strlen(last->finish_body) == NB_BODY_MAX - 1);
    assert(!strcmp(last->action_params, "{\"id\":42}"));
    assert(last->fire_at == 351);

    /* Firmware version tracker unit tests */
    {
        char fw_out[64];

        /* 1) .fw_version with os4_private */
        memset(fw_present, 0, sizeof(fw_present));
        fw_present[FW_VER] = 1;
        strcpy(files[FW_VER], "tag=v2.1.10\nvariant=os4_private\n");
        core_fw_ver_refresh(&ctx);
        core_fw_ver_format(fw_out, (uint32_t)sizeof(fw_out));
        assert(!strcmp(fw_out, "v2.1.10 (os4_private)"));

        /* 2) .fw_version with os4 */
        strcpy(files[FW_VER], "tag=v2.1.10\nvariant=os4\n");
        core_fw_ver_refresh(&ctx);
        core_fw_ver_format(fw_out, (uint32_t)sizeof(fw_out));
        assert(!strcmp(fw_out, "v2.1.10 (os4)"));

        /* 3) Fallback rcS containing com.dbg.o65m/boot.sh -> untagged os4_private */
        memset(fw_present, 0, sizeof(fw_present));
        fw_present[RCS] = 1;
        strcpy(files[RCS], "mount -t romfs ...\nsh /quickapp/u.sh &\nsh /data/quickapp/files/com.dbg.o65m/boot.sh &\n");
        core_fw_ver_refresh(&ctx);
        core_fw_ver_format(fw_out, (uint32_t)sizeof(fw_out));
        assert(!strcmp(fw_out, "未标记 (os4_private)"));

        /* 4) Fallback rcS containing /quickapp/u.sh -> untagged os4 */
        strcpy(files[RCS], "mount -t romfs ...\nsh /quickapp/u.sh &\n");
        core_fw_ver_refresh(&ctx);
        core_fw_ver_format(fw_out, (uint32_t)sizeof(fw_out));
        assert(!strcmp(fw_out, "未标记 (os4)"));

        /* 5) Fallback .rom_rev only -> legacy (<8 chars>) */
        memset(fw_present, 0, sizeof(fw_present));
        fw_present[ROM_REV] = 1;
        strcpy(files[ROM_REV], "a1b2c3d4e5f6\n");
        core_fw_ver_refresh(&ctx);
        core_fw_ver_format(fw_out, (uint32_t)sizeof(fw_out));
        assert(!strcmp(fw_out, "旧版 (a1b2c3d4)"));

        /* 6) Nothing present -> unknown */
        memset(fw_present, 0, sizeof(fw_present));
        core_fw_ver_refresh(&ctx);
        core_fw_ver_format(fw_out, (uint32_t)sizeof(fw_out));
        assert(!strcmp(fw_out, "未知"));
    }
    return 0;
}
