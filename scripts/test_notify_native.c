/* Exercise the embedded notification bridge and HRV reader in memory. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#define O65M_MVG_CLIENT_ONLY
#include "o65m_motion_vg.h"
static const o65m_mvg_api_v1_t s_mvg_api_v1 = {0};

#define CANOPUS_FS_READ 1
#define CANOPUS_FS_WRITE 2
#define CANOPUS_FS_CREATE 4
#define CANOPUS_FS_TRUNC 8
struct canopus_context_v1;
typedef const struct canopus_context_v1 *context;
struct fake_fs {
    int (*open)(context, const char *, uint32_t);
    int (*read)(context, int, void *, uint32_t);
    int (*write)(context, int, const void *, uint32_t);
    int (*close)(context, int);
    int (*rename)(context, const char *, const char *);
};
struct canopus_context_v1 {
    const struct fake_fs *fs;
    struct { uint32_t (*monotonic_ms)(context); } *time;
    struct { int (*post)(context, const char *, const char *); } *notify;
};
static int mock_clock(uint32_t clk, void *ts) {
    (void)clk;
    *(int64_t *)ts = 100;
    return 0;
}
#define FW_NUTTX_CLOCK_GETTIME mock_clock
#include "core_notify_bridge.inc.c"
#include "core_hrv_reader.inc.c"

enum { CMD, STATUS, TMP, SAVED, HISTORY, FILE_COUNT };
static char files[FILE_COUNT][32768];
static unsigned cursor;
static int fail_write;

static int fs_open(context ctx, const char *path, uint32_t flags) {
    (void)ctx;
    int fd;
    if (!strcmp(path, "notify_schedules.json")) fd = SAVED;
    else if (!strcmp(path, "notify_schedules.tmp")) fd = TMP;
    else if (!strcmp(path, "/test/notify_cmd.json")) fd = CMD;
    else if (!strcmp(path, "/test/notify_status.json")) fd = STATUS;
    else if (!strcmp(path, CORE_HRV_HISTORY_PATH)) fd = HISTORY;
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

int main(void) {
    const struct fake_fs fs = {fs_open, fs_read, fs_write, fs_close, fs_rename};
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
    return 0;
}
