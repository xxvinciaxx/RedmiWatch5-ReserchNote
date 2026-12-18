/*
 * ext_res.c — REDMI Watch 5 eSIM (o65m, FW 3.110.078)
 * External EGMI Resource Loader & Zero-Reboot LVGL S: Drive Redirector (Canopus ABI v2)
 *
 * Zero firmware binary patch, zero libc, zero libm.
 * Works with `egmi_res_tool.py --externalize-res breath.res --uncompress-widgets`:
 *   1. On activate(), checks if `/data/res/breath.res` is already present and valid.
 *      If valid, parses its EGMI index table into RAM and wraps the stock LVGL `S:`
 *      drive (`lv_fs_drv_t` @ 0x61ba5650) callbacks so any `S:/resource/app/breath/...`
 *      image read is served directly from `/data/res/breath.res` without reboot.
 *   2. If missing, schedules a non-blocking background NuttX `curl` task (prio 95,
 *      stack 16 KB) via `task_create` (`0x605c8811`) to fetch:
 *        https://canopus-store-o65m.pages.dev/external_res/breath.res
 *      into `/data/res/breath.res.tmp`, verifies EGMI header + entry bounds,
 *      atomically renames to `/data/res/breath.res`, and hot-mounts immediately.
 *   3. Provides a Canopus Manager page ("扩展资源包") showing mount status,
 *      manual download/retry, local re-mount, and cache cleanup.
 */

#include <stdint.h>
#include <stddef.h>

#include "canopus_module_entry.h"
#include "canopus_ui.h"

#define EXT_MODULE_ID      "ext_res"
#define EXT_MODULE_VERSION "1.0.3"

#ifndef CANOPUS_TARGET_ID
#define CANOPUS_TARGET_ID "redmi-watch-5-esim-3.110.078"
#endif

/* --------------------------------------------------------------------------
 * Verified o65m 3.110.078 Firmware Addresses (base 0x605C0000)
 *   - FW_IMG_FS_DRV:  lv_fs_drv_t for 'S' drive (init @ 0x60b4c6c2..0x60b4c6e8)
 *   - FW_TASK_CREATE: real NuttX task_create -> 0x605c8811 (WAMR shim 0x607cf9fd calls bl 0x605c8810)
 *   - FW_WAITPID:     real NuttX waitpid -> 0x605c569d (WAMR shim 0x607cfc81 calls bl 0x605c569c)
 *   - FW_CURL_MAIN:   NuttX builtin table (`curl`) -> 0x60769255
 * -------------------------------------------------------------------------- */
#define FW_IMG_FS_DRV      0x61ba5650u
#define FW_TASK_CREATE     0x605c8811u
#define FW_WAITPID         0x605c569du
#define FW_CURL_MAIN       0x60769255u

#define NUTTX_WNOHANG      1
#define CURL_TASK_PRIO     95
#define CURL_TASK_STACK    16384

#define EXT_RES_DIR        "/data/res"
#define EXT_RES_PATH       "/data/res/breath.res"
#define EXT_RES_TMP_PATH   "/data/res/breath.res.tmp"
#define EXT_RES_URL        "https://canopus-store-o65m.pages.dev/external_res/breath.res"

#define EGMI_MAGIC_U32     0x494d4745u /* "EGMI" */
#define BREATH_APP_HASH    0x473ff856u /* bkdr1313("breath") */
#define EGMI_MAX_ENTRIES   10000u

/* LVGL v9 lv_fs_res_t & lv_fs_whence_t */
#define LV_FS_RES_OK       0u
#define LV_FS_RES_HW_ERR   1u
#define LV_FS_RES_FS_ERR   2u
#define LV_FS_RES_NOT_EX   3u
#define LV_FS_RES_INV_PAR  11u
#define LV_FS_RES_UNKNOWN  12u

#define LV_FS_SEEK_SET     0u
#define LV_FS_SEEK_CUR     1u
#define LV_FS_SEEK_END     2u

/* Auto-download retry policy */
#define AUTO_POLL_FIRST_MS 15000u
#define AUTO_POLL_RETRY_MS 120000u
#define CURL_POLL_MS       2000u
#define MAX_AUTO_ATTEMPTS  5u
#define MISSING_NOTIFY_COOLDOWN_MS 30000u
#define MISSING_NOTIFY_DEFER_MS    50u

/* Canopus Manager UI event IDs */
#define EV_DOWNLOAD_NOW    301u
#define EV_REMOUNT_LOCAL   302u
#define EV_DELETE_CACHE    303u

#define CALL_FW(type, addr) ((type)(uintptr_t)(addr))

/* Exact o65m 3.110.078 lv_fs_drv_t layout verified from 0x60b4c552..0x60b4c6e8 */
typedef struct ext_lv_fs_drv ext_lv_fs_drv_t;

typedef uint8_t (*fn_lv_fs_ready_cb_t)(ext_lv_fs_drv_t *drv);
typedef void   *(*fn_lv_fs_open_cb_t)(ext_lv_fs_drv_t *drv, const char *path, uint32_t mode);
typedef uint8_t (*fn_lv_fs_close_cb_t)(ext_lv_fs_drv_t *drv, void *file_p);
typedef uint8_t (*fn_lv_fs_read_cb_t)(ext_lv_fs_drv_t *drv, void *file_p, void *buf, uint32_t btr, uint32_t *br);
typedef uint8_t (*fn_lv_fs_write_cb_t)(ext_lv_fs_drv_t *drv, void *file_p, const void *buf, uint32_t btw, uint32_t *bw);
typedef uint8_t (*fn_lv_fs_seek_cb_t)(ext_lv_fs_drv_t *drv, void *file_p, uint32_t pos, uint32_t whence);
typedef uint8_t (*fn_lv_fs_tell_cb_t)(ext_lv_fs_drv_t *drv, void *file_p, uint32_t *pos_p);

struct ext_lv_fs_drv {
    char                 letter;       /* +0x00 ('S' = 0x53) */
    uint8_t              _pad_01[3];   /* +0x01..+0x03 */
    uint32_t             cache_size;   /* +0x04 */
    fn_lv_fs_ready_cb_t  ready_cb;     /* +0x08 */
    fn_lv_fs_open_cb_t   open_cb;      /* +0x0c (0x60b4c431) */
    fn_lv_fs_close_cb_t  close_cb;     /* +0x10 (0x60b4c075) */
    fn_lv_fs_read_cb_t   read_cb;      /* +0x14 (0x60b4c1f1) */
    fn_lv_fs_write_cb_t  write_cb;     /* +0x18 (0x60b4c125) */
    fn_lv_fs_seek_cb_t   seek_cb;      /* +0x1c (0x60b4c141) */
    fn_lv_fs_tell_cb_t   tell_cb;      /* +0x20 (0x60b4c0d9) */
    void                *dir_open_cb;  /* +0x24 (0x60b4c0a1) */
    void                *dir_read_cb;  /* +0x28 (0x60b4c085) */
    void                *dir_close_cb; /* +0x2c (0x60b4c0bd) */
};

_Static_assert(offsetof(struct ext_lv_fs_drv, open_cb)  == 0x0cu, "lv_fs_drv.open_cb offset");
_Static_assert(offsetof(struct ext_lv_fs_drv, close_cb) == 0x10u, "lv_fs_drv.close_cb offset");
_Static_assert(offsetof(struct ext_lv_fs_drv, read_cb)  == 0x14u, "lv_fs_drv.read_cb offset");
_Static_assert(offsetof(struct ext_lv_fs_drv, seek_cb)  == 0x1cu, "lv_fs_drv.seek_cb offset");
_Static_assert(offsetof(struct ext_lv_fs_drv, tell_cb)  == 0x20u, "lv_fs_drv.tell_cb offset");

typedef int (*fn_main_t)(int argc, char *argv[]);
typedef int (*fn_task_create_t)(const char *name, int priority, int stack_size,
                                fn_main_t entry, char *const argv[]);
typedef int (*fn_waitpid_t)(int pid, int *stat_loc, int options);

/* EGMI on-disk structures */
typedef struct {
    uint32_t magic;
    uint32_t app_hash;
    uint32_t img_num;
    uint32_t reserved;
} egmi_header_t;

typedef struct {
    uint32_t img_hash;
    uint32_t offset;
    uint32_t size;
} egmi_entry_t;

#define EXT_MAX_HANDLES 2u

typedef struct {
    uint32_t in_use;
    int32_t  fd;
    uint32_t base_offset;
    uint32_t size;
    uint32_t pos;
} ext_file_handle_t;

typedef enum {
    EXT_STATE_MISSING     = 0,
    EXT_STATE_DOWNLOADING = 1,
    EXT_STATE_MOUNTED     = 2,
    EXT_STATE_ERROR       = 3,
} ext_state_t;

typedef struct {
    const struct canopus_context_v1 *ctx;
    struct canopus_ui_context_v1    *ui_ctx;
    uint32_t                         initialized;
    uint32_t                         ui_open;

    /* Mount & index state */
    ext_state_t                      state;
    uint32_t                         hook_installed;
    egmi_entry_t                    *entries;
    uint32_t                         img_num;
    uint32_t                         file_size;
    ext_file_handle_t                handles[EXT_MAX_HANDLES];

    /* Saved stock lv_fs_drv_t callbacks */
    fn_lv_fs_open_cb_t               orig_open_cb;
    fn_lv_fs_close_cb_t              orig_close_cb;
    fn_lv_fs_read_cb_t               orig_read_cb;
    fn_lv_fs_seek_cb_t               orig_seek_cb;
    fn_lv_fs_tell_cb_t               orig_tell_cb;

    /* Background download state */
    int32_t                          curl_pid;
    int32_t                          poll_timer_id;
    int32_t                          retry_timer_id;
    int32_t                          notify_timer_id;
    uint32_t                         auto_attempts;
    uint32_t                         last_notify_ms;
    uint32_t                         has_notified;
    int32_t                          last_err;
} ext_res_state_t;

static ext_res_state_t g_ext;

static int32_t render_ui(const struct canopus_context_v1 *ctx,
                         struct canopus_ui_context_v1 *ui);
static int32_t ext_start_download(void);
static void ext_stop_timer(int32_t *tid);

/* --------------------------------------------------------------------------
 * Zero-libc helpers
 * -------------------------------------------------------------------------- */
static void ext_zero(void *dst, uint32_t n)
{
    uint8_t *p = (uint8_t *)dst;
    uint32_t i;
    for (i = 0u; i < n; i++) p[i] = 0u;
}

static uint32_t ext_strlen(const char *s)
{
    uint32_t n = 0u;
    if (!s) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

static uint32_t ext_append_str(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (!dst || cap == 0u || !src) return pos;
    while (src[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = src[i++];
    }
    dst[pos] = '\0';
    return pos;
}

static uint32_t ext_append_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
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

static uint32_t ext_bkdr1313(const char *s)
{
    uint32_t h = 0u;
    if (!s) return 0u;
    while (*s != '\0') {
        h = h * 1313u + (uint32_t)(uint8_t)(*s);
        s++;
    }
    return h;
}

/* Match "/resource/app/breath/<rel>" or "resource/app/breath/<rel>" */
static const char *ext_match_breath_rel(const char *path)
{
    static const char prefix[] = "resource/app/breath/";
    uint32_t i = 0u;
    if (!path) return 0;
    if (*path == '/') path++;
    while (prefix[i] != '\0') {
        if (path[i] != prefix[i]) return 0;
        i++;
    }
    if (path[i] == '\0') return 0;
    return path + i;
}

static const egmi_entry_t *ext_find_entry(uint32_t img_hash)
{
    uint32_t lo = 0u;
    uint32_t hi = g_ext.img_num;
    if (!g_ext.entries || hi == 0u) return 0;
    while (lo < hi) {
        uint32_t mid = lo + ((hi - lo) >> 1);
        uint32_t cur = g_ext.entries[mid].img_hash;
        if (cur == img_hash) return &g_ext.entries[mid];
        if (cur < img_hash) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    return 0;
}

static int ext_is_our_handle(const void *file_p)
{
    uint32_t i;
    for (i = 0u; i < EXT_MAX_HANDLES; i++) {
        if (file_p == (const void *)&g_ext.handles[i]) return 1;
    }
    return 0;
}

/* --------------------------------------------------------------------------
 * LVGL S: Drive Wrapper Callbacks (Zero-Reboot Redirect for breath.res)
 * -------------------------------------------------------------------------- */
static int ext_starts_with(const char *s, const char *prefix)
{
    uint32_t i = 0u;
    if (!s || !prefix) return 0;
    while (prefix[i] != '\0') {
        if (s[i] != prefix[i]) return 0;
        i++;
    }
    return 1;
}

static void ext_on_missing_deferred(const struct canopus_context_v1 *ctx,
                                    int32_t timer_id, void *user_data)
{
    (void)timer_id;
    (void)user_data;
    ext_stop_timer(&g_ext.notify_timer_id);

    if (g_ext.state == EXT_STATE_MOUNTED) return;
    if (ctx && ctx->notify && ctx->notify->post) {
        (void)ctx->notify->post(
            ctx,
            "呼吸资源未就绪",
            "正在后台下载 breath.res，请保持联网");
    }
    if (g_ext.curl_pid <= 0) {
        (void)ext_start_download();
    }
}

static void ext_schedule_missing_notify(const char *rel)
{
    const struct canopus_context_v1 *ctx = g_ext.ctx;
    uint32_t now = 0u;
    /* Ignore widget background lookups so swiping cards never spams popups */
    if (ext_starts_with(rel, "widget") ||
        ext_starts_with(rel, "box_widget") ||
        ext_starts_with(rel, "buzz_widget") ||
        ext_starts_with(rel, "yogo_widget") ||
        ext_starts_with(rel, "abdominal_widget")) {
        return;
    }
    if (!ctx || !ctx->time || !ctx->time->timer_create) return;
    if (g_ext.notify_timer_id >= 0) return;

    if (ctx->time->monotonic_ms) {
        now = ctx->time->monotonic_ms(ctx);
        if (g_ext.has_notified &&
            (uint32_t)(now - g_ext.last_notify_ms) < MISSING_NOTIFY_COOLDOWN_MS) {
            return;
        }
    } else if (g_ext.has_notified) {
        return;
    }

    /* Defer notification + curl spawn out of LVGL lv_fs_open_cb stack to prevent re-entrancy */
    g_ext.notify_timer_id = ctx->time->timer_create(
        ctx, MISSING_NOTIFY_DEFER_MS, 0, ext_on_missing_deferred, 0);
    if (g_ext.notify_timer_id >= 0) {
        g_ext.has_notified   = 1u;
        g_ext.last_notify_ms = now;
        (void)ctx->time->timer_start(ctx, g_ext.notify_timer_id);
    }
}

static void *ext_fs_open_cb(ext_lv_fs_drv_t *drv, const char *path, uint32_t mode)
{
    const char *rel = ext_match_breath_rel(path);
    if (rel && g_ext.state == EXT_STATE_MOUNTED && g_ext.ctx && g_ext.ctx->fs) {
        uint32_t h = ext_bkdr1313(rel);
        const egmi_entry_t *e = ext_find_entry(h);
        uint32_t i;
        if (!e) return 0;
        for (i = 0u; i < EXT_MAX_HANDLES; i++) {
            if (!g_ext.handles[i].in_use) {
                int32_t fd = g_ext.ctx->fs->open(g_ext.ctx, EXT_RES_PATH, CANOPUS_FS_READ);
                if (fd < 0) return 0;
                if (g_ext.ctx->fs->seek(g_ext.ctx, fd, (int64_t)e->offset, CANOPUS_FS_SEEK_SET) < 0) {
                    (void)g_ext.ctx->fs->close(g_ext.ctx, fd);
                    return 0;
                }
                g_ext.handles[i].in_use      = 1u;
                g_ext.handles[i].fd          = fd;
                g_ext.handles[i].base_offset = e->offset;
                g_ext.handles[i].size        = e->size;
                g_ext.handles[i].pos         = 0u;
                return (void *)&g_ext.handles[i];
            }
        }
        return 0;
    }
    if (rel && g_ext.state != EXT_STATE_MOUNTED) {
        /* Try stock RomFS first so installing ext_res on a non-hybrid firmware never breaks Breath */
        void *orig = g_ext.orig_open_cb ? g_ext.orig_open_cb(drv, path, mode) : 0;
        if (orig) return orig;
        ext_schedule_missing_notify(rel);
        return 0;
    }
    return g_ext.orig_open_cb ? g_ext.orig_open_cb(drv, path, mode) : 0;
}

static uint8_t ext_fs_close_cb(ext_lv_fs_drv_t *drv, void *file_p)
{
    if (ext_is_our_handle(file_p)) {
        ext_file_handle_t *fh = (ext_file_handle_t *)file_p;
        if (fh->in_use && fh->fd >= 0 && g_ext.ctx && g_ext.ctx->fs) {
            (void)g_ext.ctx->fs->close(g_ext.ctx, fh->fd);
        }
        fh->fd = -1;
        fh->in_use = 0u;
        fh->pos = 0u;
        return LV_FS_RES_OK;
    }
    return g_ext.orig_close_cb ? g_ext.orig_close_cb(drv, file_p) : LV_FS_RES_OK;
}

static uint8_t ext_fs_read_cb(ext_lv_fs_drv_t *drv, void *file_p,
                              void *buf, uint32_t btr, uint32_t *br)
{
    if (ext_is_our_handle(file_p)) {
        ext_file_handle_t *fh = (ext_file_handle_t *)file_p;
        uint32_t avail, want;
        int32_t got;
        if (br) *br = 0u;
        if (!fh->in_use || fh->fd < 0 || !g_ext.ctx || !g_ext.ctx->fs) {
            return LV_FS_RES_FS_ERR;
        }
        if (fh->pos >= fh->size) return LV_FS_RES_OK;
        avail = fh->size - fh->pos;
        want = (btr < avail) ? btr : avail;
        if (want == 0u) return LV_FS_RES_OK;
        got = g_ext.ctx->fs->read(g_ext.ctx, fh->fd, buf, want);
        if (got < 0) return LV_FS_RES_FS_ERR;
        fh->pos += (uint32_t)got;
        if (br) *br = (uint32_t)got;
        return LV_FS_RES_OK;
    }
    return g_ext.orig_read_cb ? g_ext.orig_read_cb(drv, file_p, buf, btr, br) : LV_FS_RES_UNKNOWN;
}

static uint8_t ext_fs_seek_cb(ext_lv_fs_drv_t *drv, void *file_p,
                              uint32_t pos, uint32_t whence)
{
    if (ext_is_our_handle(file_p)) {
        ext_file_handle_t *fh = (ext_file_handle_t *)file_p;
        uint32_t target = 0u;
        if (!fh->in_use || fh->fd < 0 || !g_ext.ctx || !g_ext.ctx->fs) {
            return LV_FS_RES_FS_ERR;
        }
        if (whence == LV_FS_SEEK_SET) {
            target = pos;
        } else if (whence == LV_FS_SEEK_CUR) {
            target = fh->pos + pos;
        } else if (whence == LV_FS_SEEK_END) {
            target = (pos <= fh->size) ? (fh->size - pos) : 0u;
        } else {
            return LV_FS_RES_INV_PAR;
        }
        if (target > fh->size) target = fh->size;
        if (g_ext.ctx->fs->seek(g_ext.ctx, fh->fd,
                                (int64_t)(fh->base_offset + target),
                                CANOPUS_FS_SEEK_SET) < 0) {
            return LV_FS_RES_FS_ERR;
        }
        fh->pos = target;
        return LV_FS_RES_OK;
    }
    return g_ext.orig_seek_cb ? g_ext.orig_seek_cb(drv, file_p, pos, whence) : LV_FS_RES_UNKNOWN;
}

static uint8_t ext_fs_tell_cb(ext_lv_fs_drv_t *drv, void *file_p, uint32_t *pos_p)
{
    if (ext_is_our_handle(file_p)) {
        ext_file_handle_t *fh = (ext_file_handle_t *)file_p;
        if (!fh->in_use) return LV_FS_RES_FS_ERR;
        if (pos_p) *pos_p = fh->pos;
        return LV_FS_RES_OK;
    }
    return g_ext.orig_tell_cb ? g_ext.orig_tell_cb(drv, file_p, pos_p) : LV_FS_RES_UNKNOWN;
}

static void ext_install_fs_hook(void)
{
    ext_lv_fs_drv_t *drv = (ext_lv_fs_drv_t *)(uintptr_t)FW_IMG_FS_DRV;
    if (g_ext.hook_installed) return;
    if (drv->letter != 'S' || !drv->open_cb) return;

    g_ext.orig_open_cb  = drv->open_cb;
    g_ext.orig_close_cb = drv->close_cb;
    g_ext.orig_read_cb  = drv->read_cb;
    g_ext.orig_seek_cb  = drv->seek_cb;
    g_ext.orig_tell_cb  = drv->tell_cb;

    drv->open_cb  = ext_fs_open_cb;
    drv->close_cb = ext_fs_close_cb;
    drv->read_cb  = ext_fs_read_cb;
    drv->seek_cb  = ext_fs_seek_cb;
    drv->tell_cb  = ext_fs_tell_cb;
    g_ext.hook_installed = 1u;
}

static void ext_close_handles(void)
{
    uint32_t i;
    for (i = 0u; i < EXT_MAX_HANDLES; i++) {
        if (g_ext.handles[i].in_use && g_ext.handles[i].fd >= 0 && g_ext.ctx && g_ext.ctx->fs) {
            (void)g_ext.ctx->fs->close(g_ext.ctx, g_ext.handles[i].fd);
        }
        g_ext.handles[i].fd = -1;
        g_ext.handles[i].in_use = 0u;
    }
}

static void ext_uninstall_fs_hook(void)
{
    ext_lv_fs_drv_t *drv = (ext_lv_fs_drv_t *)(uintptr_t)FW_IMG_FS_DRV;
    if (g_ext.hook_installed) {
        if (g_ext.orig_open_cb)  drv->open_cb  = g_ext.orig_open_cb;
        if (g_ext.orig_close_cb) drv->close_cb = g_ext.orig_close_cb;
        if (g_ext.orig_read_cb)  drv->read_cb  = g_ext.orig_read_cb;
        if (g_ext.orig_seek_cb)  drv->seek_cb  = g_ext.orig_seek_cb;
        if (g_ext.orig_tell_cb)  drv->tell_cb  = g_ext.orig_tell_cb;
        g_ext.hook_installed = 0u;
    }
    ext_close_handles();
}

/* --------------------------------------------------------------------------
 * EGMI Validation & Mount
 * -------------------------------------------------------------------------- */
static void ext_unmount(void)
{
    /* Keep S: hook installed while module is active so deleting cache still
     * triggers missing-resource notification + auto-download on next Breath open. */
    ext_close_handles();
    if (g_ext.entries && g_ext.ctx && g_ext.ctx->mem) {
        g_ext.ctx->mem->free(g_ext.ctx, g_ext.entries);
    }
    g_ext.entries      = 0;
    g_ext.img_num      = 0u;
    g_ext.file_size    = 0u;
    g_ext.has_notified = 0u;
    g_ext.state        = EXT_STATE_MISSING;
}

static int32_t ext_validate_file(const char *path, uint32_t *out_img_num, uint32_t *out_fsize)
{
    const struct canopus_context_v1 *ctx = g_ext.ctx;
    egmi_header_t hdr;
    egmi_entry_t last_e;
    int32_t fd;
    int64_t fsz;
    int32_t rd;
    uint32_t tbl_bytes;

    if (!ctx || !ctx->fs) return -1;
    fd = ctx->fs->open(ctx, path, CANOPUS_FS_READ);
    if (fd < 0) return -2;

    fsz = ctx->fs->size(ctx, fd);
    if (fsz < 32 || fsz > (int64_t)(32u * 1024u * 1024u)) {
        (void)ctx->fs->close(ctx, fd);
        return -3;
    }

    rd = ctx->fs->read(ctx, fd, &hdr, (uint32_t)sizeof(hdr));
    if (rd != (int32_t)sizeof(hdr) ||
        hdr.magic != EGMI_MAGIC_U32 ||
        hdr.app_hash != BREATH_APP_HASH ||
        hdr.img_num == 0u ||
        hdr.img_num > EGMI_MAX_ENTRIES) {
        (void)ctx->fs->close(ctx, fd);
        return -4;
    }

    tbl_bytes = hdr.img_num * (uint32_t)sizeof(egmi_entry_t);
    if ((uint64_t)(16u + tbl_bytes) > (uint64_t)fsz) {
        (void)ctx->fs->close(ctx, fd);
        return -5;
    }

    /* Check last index entry lies inside file to reject truncated downloads */
    if (ctx->fs->seek(ctx, fd, (int64_t)(16u + tbl_bytes - (uint32_t)sizeof(egmi_entry_t)),
                      CANOPUS_FS_SEEK_SET) < 0) {
        (void)ctx->fs->close(ctx, fd);
        return -6;
    }
    rd = ctx->fs->read(ctx, fd, &last_e, (uint32_t)sizeof(last_e));
    (void)ctx->fs->close(ctx, fd);

    if (rd != (int32_t)sizeof(last_e) ||
        (uint64_t)last_e.offset + (uint64_t)last_e.size > (uint64_t)fsz) {
        return -7;
    }

    if (out_img_num) *out_img_num = hdr.img_num;
    if (out_fsize) *out_fsize = (uint32_t)fsz;
    return 0;
}

static int32_t ext_try_mount_local(void)
{
    const struct canopus_context_v1 *ctx = g_ext.ctx;
    uint32_t img_num = 0u, fsize = 0u, tbl_bytes;
    egmi_entry_t *tbl;
    int32_t fd, rd, rc;

    if (!ctx || !ctx->fs || !ctx->mem) return -1;
    rc = ext_validate_file(EXT_RES_PATH, &img_num, &fsize);
    if (rc != 0) {
        g_ext.last_err = rc;
        if (g_ext.state != EXT_STATE_DOWNLOADING) g_ext.state = EXT_STATE_MISSING;
        return rc;
    }

    tbl_bytes = img_num * (uint32_t)sizeof(egmi_entry_t);
    tbl = (egmi_entry_t *)ctx->mem->alloc(ctx, tbl_bytes);
    if (!tbl) {
        g_ext.last_err = -8;
        return -8;
    }

    fd = ctx->fs->open(ctx, EXT_RES_PATH, CANOPUS_FS_READ);
    if (fd < 0) {
        ctx->mem->free(ctx, tbl);
        g_ext.last_err = -9;
        return -9;
    }
    if (ctx->fs->seek(ctx, fd, 16, CANOPUS_FS_SEEK_SET) < 0) {
        (void)ctx->fs->close(ctx, fd);
        ctx->mem->free(ctx, tbl);
        g_ext.last_err = -10;
        return -10;
    }
    rd = ctx->fs->read(ctx, fd, tbl, tbl_bytes);
    (void)ctx->fs->close(ctx, fd);
    if (rd != (int32_t)tbl_bytes) {
        ctx->mem->free(ctx, tbl);
        g_ext.last_err = -11;
        return -11;
    }

    /* Validate every entry's file bounds and ascending hash order (required for binary search) */
    {
        uint32_t i;
        for (i = 0u; i < img_num; i++) {
            if ((uint64_t)tbl[i].offset + (uint64_t)tbl[i].size > (uint64_t)fsize ||
                (i > 0u && tbl[i].img_hash < tbl[i - 1u].img_hash)) {
                ctx->mem->free(ctx, tbl);
                g_ext.last_err = -12;
                return -12;
            }
        }
    }

    ext_unmount();
    g_ext.entries   = tbl;
    g_ext.img_num   = img_num;
    g_ext.file_size = fsize;
    g_ext.state     = EXT_STATE_MOUNTED;
    g_ext.last_err  = 0;
    ext_install_fs_hook();
    return 0;
}

/* --------------------------------------------------------------------------
 * Non-Blocking Background curl Download via NuttX task_create
 * -------------------------------------------------------------------------- */
static void ext_stop_timer(int32_t *tid)
{
    if (*tid >= 0 && g_ext.ctx && g_ext.ctx->time) {
        (void)g_ext.ctx->time->timer_stop(g_ext.ctx, *tid);
        (void)g_ext.ctx->time->timer_destroy(g_ext.ctx, *tid);
    }
    *tid = -1;
}

static void ext_on_curl_poll(const struct canopus_context_v1 *ctx, int32_t timer_id, void *user_data)
{
    int status = 0;
    int pid;
    (void)timer_id;
    (void)user_data;

    if (g_ext.curl_pid <= 0) {
        ext_stop_timer(&g_ext.poll_timer_id);
        return;
    }

    pid = CALL_FW(fn_waitpid_t, FW_WAITPID)(g_ext.curl_pid, &status, NUTTX_WNOHANG);
    if (pid == 0) {
        /* Still downloading */
        return;
    }

    /* curl task finished */
    g_ext.curl_pid = -1;
    ext_stop_timer(&g_ext.poll_timer_id);

    if (ext_validate_file(EXT_RES_TMP_PATH, 0, 0) == 0) {
        if (ctx && ctx->fs) {
            (void)ctx->fs->remove(ctx, EXT_RES_PATH);
            if (ctx->fs->rename(ctx, EXT_RES_TMP_PATH, EXT_RES_PATH) == 0 &&
                ext_try_mount_local() == 0) {
                ext_stop_timer(&g_ext.retry_timer_id);
                if (g_ext.ui_open && g_ext.ui_ctx) {
                    (void)render_ui(ctx, g_ext.ui_ctx);
                }
                return;
            }
        }
    }

    if (ctx && ctx->fs) {
        (void)ctx->fs->remove(ctx, EXT_RES_TMP_PATH);
    }
    g_ext.state    = EXT_STATE_ERROR;
    g_ext.last_err = -20;
    if (g_ext.ui_open && g_ext.ui_ctx && ctx) {
        (void)render_ui(ctx, g_ext.ui_ctx);
    }
}

static int32_t ext_start_download(void)
{
    static char arg_k[]   = "-k";
    static char arg_L[]   = "-L";
    static char arg_s[]   = "-s";
    static char arg_ct[]  = "--connect-timeout";
    static char arg_ctv[] = "15";
    static char arg_mt[]  = "--max-time";
    static char arg_mtv[] = "240";
    static char arg_o[]   = "-o";
    static char arg_out[] = EXT_RES_TMP_PATH;
    static char arg_url[] = EXT_RES_URL;
    static char *argv_curl[] = {
        arg_k, arg_L, arg_s,
        arg_ct, arg_ctv,
        arg_mt, arg_mtv,
        arg_o, arg_out,
        arg_url,
        0
    };
    int pid;

    if (!g_ext.ctx || !g_ext.ctx->fs || !g_ext.ctx->time) return -1;
    if (g_ext.state == EXT_STATE_MOUNTED) return 0;
    if (g_ext.curl_pid > 0) return 0;

    (void)g_ext.ctx->fs->mkdir(g_ext.ctx, EXT_RES_DIR);
    (void)g_ext.ctx->fs->remove(g_ext.ctx, EXT_RES_TMP_PATH);

    pid = CALL_FW(fn_task_create_t, FW_TASK_CREATE)(
        "ext_res_dl",
        CURL_TASK_PRIO,
        CURL_TASK_STACK,
        (fn_main_t)(uintptr_t)FW_CURL_MAIN,
        argv_curl);
    if (pid <= 0) {
        g_ext.state = EXT_STATE_ERROR;
        g_ext.last_err = -21;
        return -21;
    }

    g_ext.curl_pid = pid;
    g_ext.state    = EXT_STATE_DOWNLOADING;
    g_ext.last_err = 0;

    ext_stop_timer(&g_ext.poll_timer_id);
    g_ext.poll_timer_id = g_ext.ctx->time->timer_create(
        g_ext.ctx, CURL_POLL_MS, 1, ext_on_curl_poll, 0);
    if (g_ext.poll_timer_id >= 0) {
        (void)g_ext.ctx->time->timer_start(g_ext.ctx, g_ext.poll_timer_id);
    }
    return 0;
}

static void ext_on_auto_retry(const struct canopus_context_v1 *ctx, int32_t timer_id, void *user_data)
{
    (void)ctx;
    (void)timer_id;
    (void)user_data;

    if (g_ext.state == EXT_STATE_MOUNTED) {
        ext_stop_timer(&g_ext.retry_timer_id);
        return;
    }
    if (g_ext.curl_pid > 0) return;

    if (ext_try_mount_local() == 0) {
        ext_stop_timer(&g_ext.retry_timer_id);
        return;
    }

    if (g_ext.auto_attempts >= MAX_AUTO_ATTEMPTS) {
        ext_stop_timer(&g_ext.retry_timer_id);
        return;
    }
    g_ext.auto_attempts++;
    (void)ext_start_download();

    /* Switch from initial 15s boot delay to 120s retry interval */
    if (g_ext.auto_attempts == 1u && g_ext.ctx && g_ext.ctx->time) {
        ext_stop_timer(&g_ext.retry_timer_id);
        g_ext.retry_timer_id = g_ext.ctx->time->timer_create(
            g_ext.ctx, AUTO_POLL_RETRY_MS, 1, ext_on_auto_retry, 0);
        if (g_ext.retry_timer_id >= 0) {
            (void)g_ext.ctx->time->timer_start(g_ext.ctx, g_ext.retry_timer_id);
        }
    }
}

/* --------------------------------------------------------------------------
 * Canopus Manager Native UI ("扩展资源包")
 * -------------------------------------------------------------------------- */
static int32_t render_ui(const struct canopus_context_v1 *ctx,
                         struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    static char stat_buf[128];
    uint32_t pos = 0u;
    int32_t rc;

    if (!ctx || !ctx->ui || !ui) return -1;
    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || !tree) return rc;

    if (g_ext.state == EXT_STATE_MOUNTED) {
        pos = ext_append_str(stat_buf, 0u, sizeof(stat_buf), "已挂载 · ");
        pos = ext_append_u32(stat_buf, pos, sizeof(stat_buf), g_ext.img_num);
        pos = ext_append_str(stat_buf, pos, sizeof(stat_buf), " 张素材 (");
        pos = ext_append_u32(stat_buf, pos, sizeof(stat_buf), g_ext.file_size / (1024u * 1024u));
        (void)ext_append_str(stat_buf, pos, sizeof(stat_buf), " MB)");
    } else if (g_ext.state == EXT_STATE_DOWNLOADING) {
        (void)ext_append_str(stat_buf, 0u, sizeof(stat_buf), "后台下载中 (Cloudflare Pages)...");
    } else if (g_ext.state == EXT_STATE_ERROR) {
        pos = ext_append_str(stat_buf, 0u, sizeof(stat_buf), "未就绪 · 上次拉取失败 (尝试 ");
        pos = ext_append_u32(stat_buf, pos, sizeof(stat_buf), g_ext.auto_attempts);
        (void)ext_append_str(stat_buf, pos, sizeof(stat_buf), " 次)");
    } else {
        (void)ext_append_str(stat_buf, 0u, sizeof(stat_buf), "未下载 · 等待联网自动拉取");
    }

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "扩展资源包", ext_strlen("扩展资源包")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "breath.res 外置挂载 v1.0", ext_strlen("breath.res 外置挂载 v1.0")
        };
        rc = ctx->ui->section(tree, 10u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st = {
            sizeof(st), "挂载状态", ext_strlen("挂载状态"),
            stat_buf, ext_strlen(stat_buf)
        };
        rc = ctx->ui->status_row(tree, 11u, &st);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st2 = {
            sizeof(st2), "本地路径", ext_strlen("本地路径"),
            EXT_RES_PATH, ext_strlen(EXT_RES_PATH)
        };
        rc = ctx->ui->status_row(tree, 12u, &st2);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act1 = {
            sizeof(act1),
            "立即联网下载 breath.res", ext_strlen("立即联网下载 breath.res"),
            "从 canopus-store-o65m.pages.dev 拉取 (~20MB)",
            ext_strlen("从 canopus-store-o65m.pages.dev 拉取 (~20MB)"),
            EV_DOWNLOAD_NOW, 1u
        };
        rc = ctx->ui->action_row(tree, 13u, &act1);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act2 = {
            sizeof(act2),
            "重新校验并挂载本地文件", ext_strlen("重新校验并挂载本地文件"),
            "免重启直接生效 S: 盘重定向", ext_strlen("免重启直接生效 S: 盘重定向"),
            EV_REMOUNT_LOCAL, 1u
        };
        rc = ctx->ui->action_row(tree, 14u, &act2);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act3 = {
            sizeof(act3),
            "删除本地缓存释放 /data", ext_strlen("删除本地缓存释放 /data"),
            "卸载挂载并删除 /data/res/breath.res", ext_strlen("卸载挂载并删除 /data/res/breath.res"),
            EV_DELETE_CACHE, 1u
        };
        rc = ctx->ui->action_row(tree, 15u, &act3);
    }

    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) return ctx->ui->tree_commit(tree);
    ctx->ui->tree_abort(tree);
    return rc;
}

static int32_t ui_on_open(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    g_ext.ctx    = ctx;
    g_ext.ui_ctx = ui;
    g_ext.ui_open = 1u;
    return render_ui(ctx, ui);
}

static int32_t ui_on_event(const struct canopus_context_v1 *ctx,
                           struct canopus_ui_context_v1 *ui,
                           const struct canopus_ui_event_v1 *event, void *user_data)
{
    (void)user_data;
    if (!event) return CANOPUS_UI_OK;
    if (event->type != CANOPUS_UI_EVENT_ACTIVATE &&
        event->type != CANOPUS_UI_EVENT_VALUE_CHANGED) {
        return CANOPUS_UI_OK;
    }

    g_ext.ui_ctx = ui;
    if (event->event_id == EV_DOWNLOAD_NOW) {
        g_ext.auto_attempts = 0u;
        (void)ext_start_download();
    } else if (event->event_id == EV_REMOUNT_LOCAL) {
        (void)ext_try_mount_local();
    } else if (event->event_id == EV_DELETE_CACHE) {
        ext_unmount();
        if (ctx && ctx->fs) {
            (void)ctx->fs->remove(ctx, EXT_RES_PATH);
            (void)ctx->fs->remove(ctx, EXT_RES_TMP_PATH);
        }
    }
    return render_ui(ctx, ui);
}

static int32_t ui_on_back(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)ctx;
    (void)ui;
    (void)user_data;
    return 1;
}

static void ui_on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)ctx;
    (void)user_data;
    g_ext.ui_open = 0u;
    g_ext.ui_ctx  = 0;
}

static const struct canopus_ui_entry_v1 s_ui_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "扩展资源包",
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
 * Canopus Module Lifecycle
 * -------------------------------------------------------------------------- */
static void ext_ensure_init(const struct canopus_context_v1 *ctx)
{
    uint32_t i;
    if (!g_ext.initialized) {
        ext_zero(&g_ext, (uint32_t)sizeof(g_ext));
        g_ext.curl_pid       = -1;
        g_ext.poll_timer_id   = -1;
        g_ext.retry_timer_id  = -1;
        g_ext.notify_timer_id = -1;
        for (i = 0u; i < EXT_MAX_HANDLES; i++) g_ext.handles[i].fd = -1;
        g_ext.initialized    = 1u;
    }
    g_ext.ctx = ctx;
}

static int32_t ext_prepare(const struct canopus_context_v1 *ctx)
{
    ext_ensure_init(ctx);
    return 0;
}

static int32_t ext_activate(const struct canopus_context_v1 *ctx)
{
    ext_ensure_init(ctx);
    if (ctx && ctx->ui && ctx->ui->set_entry) {
        (void)ctx->ui->set_entry(ctx, &s_ui_entry);
    }

    /* Always install S: hook on activate so missing breath.res accesses trigger
     * notification + immediate background download from any entry point. */
    ext_install_fs_hook();
    if (ext_try_mount_local() != 0 && ctx && ctx->time) {
        /* Not on /data yet: schedule first background download check 15s after boot */
        g_ext.auto_attempts = 0u;
        ext_stop_timer(&g_ext.retry_timer_id);
        g_ext.retry_timer_id = ctx->time->timer_create(
            ctx, AUTO_POLL_FIRST_MS, 1, ext_on_auto_retry, 0);
        if (g_ext.retry_timer_id >= 0) {
            (void)ctx->time->timer_start(ctx, g_ext.retry_timer_id);
        }
    }
    return 0;
}

static int32_t ext_deactivate(const struct canopus_context_v1 *ctx)
{
    ext_stop_timer(&g_ext.poll_timer_id);
    ext_stop_timer(&g_ext.retry_timer_id);
    ext_stop_timer(&g_ext.notify_timer_id);
    if (g_ext.curl_pid > 0) {
        int status = 0;
        (void)CALL_FW(fn_waitpid_t, FW_WAITPID)(g_ext.curl_pid, &status, NUTTX_WNOHANG);
        g_ext.curl_pid = -1;
    }
    ext_unmount();
    ext_uninstall_fs_hook();
    if (ctx && ctx->ui && ctx->ui->set_entry) {
        (void)ctx->ui->set_entry(ctx, 0);
    }
    return 0;
}

static int32_t ext_stop(const struct canopus_context_v1 *ctx)
{
    return ext_deactivate(ctx);
}

static int32_t ext_query(struct canopus_status_writer_v1 *writer)
{
    (void)writer;
    return 0;
}

static struct canopus_module_descriptor_v1 s_descriptor = {
    sizeof(struct canopus_module_descriptor_v1),
    CANOPUS_ABI_MAJOR,
    CANOPUS_ABI_MINOR,
    0u,
    EXT_MODULE_ID,
    EXT_MODULE_VERSION,
    "ext-res-o65m",
    "",
    ext_prepare,
    ext_activate,
    ext_deactivate,
    ext_stop,
    ext_query,
    0,
    0,
};

static int ext_register_self(const struct canopus_context_v1 *ctx)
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
    (void)ext_register_self(ctx);
}

#ifdef CANOPUS_SUP_ET_REL_ENTRY
int module_initialize(void *modinfo);
int __attribute__((used)) module_initialize(void *modinfo)
{
    (void)modinfo;
    return ext_register_self(0);
}
#endif
