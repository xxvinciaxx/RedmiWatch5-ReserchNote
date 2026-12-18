/*
 * rec_export.c - CanopusConnect Voice Recording Exporter for REDMI Watch 5 eSIM
 *
 * Target: miwear.watch.o65m FW 3.110.078 (XRING T1 Cortex-M55 / NuttX FLAT)
 *
 * Exports stock recorder audio files from /data/app/recorder (Ogg Opus, 16 kHz mono,
 * named %lld / %lld-%02d with no extension) to an AstroBox / OronBox API Level 4
 * plugin over CanopusConnect (L2 channel 0x43).
 *
 * v1.1.1:
 *   - Zero-deadlock GETM burst pump: if ctx->connect->send() returns BUSY,
 *     remaining chunks are retained and drained every 10 ms via a background
 *     ctx->time timer (works even with screen off, and never drops a chunk).
 *   - Contiguous pipelined GETM requests seamlessly extend pump_rem without
 *     overwriting in-flight pending chunks.
 */

#include "canopus_module_entry.h"

#include <stddef.h>
#include <stdint.h>

#define REC_MODULE_ID        "rec_export"
#define REC_MODULE_VERSION   "1.1.1"
#define REC_DIR_PATH         "/data/app/recorder"

#define REC_MAX_CHUNK_DATA   464u
#define REC_HDR_SIZE         12u
#define REC_FLAG_EOF         0x0001u
#define REC_MAX_BURST_CHUNKS 6u
#define REC_MAX_PUMP_REM     24u
#define REC_PUMP_INTERVAL_MS 10u
#define REC_NAME_MAX         96u
#define REC_PATH_MAX         160u
#define REC_TEXT_RESP_MAX    472u
#define REC_LINES_BUF_MAX    416u

/* Verified o65m 3.110.078 NuttX VFS Thumb-2 entry points */
#ifndef FW_NUTTX_OPEN
#define FW_NUTTX_OPEN        0x60b75ffdu
#endif
#ifndef FW_NUTTX_READ
#define FW_NUTTX_READ        0x60b766cdu
#endif
#ifndef FW_NUTTX_LSEEK
#define FW_NUTTX_LSEEK       0x60b75aa9u
#endif
#ifndef FW_NUTTX_CLOSE
#define FW_NUTTX_CLOSE       0x60b728b5u
#endif
#ifndef FW_NUTTX_UNLINK
#define FW_NUTTX_UNLINK      0x60b778c5u
#endif
#ifndef FW_NUTTX_OPENDIR
#define FW_NUTTX_OPENDIR     0x605f5d05u
#endif
#ifndef FW_NUTTX_READDIR
#define FW_NUTTX_READDIR     0x605f5d6du
#endif
#ifndef FW_NUTTX_CLOSEDIR
#define FW_NUTTX_CLOSEDIR    0x605f5d41u
#endif

#define NUTTX_O_RDONLY       0x0001
#define NUTTX_SEEK_SET       0
#define NUTTX_SEEK_END       2

typedef int      (*nuttx_open_fn)(const char *path, int oflags, ...);
typedef int32_t  (*nuttx_read_fn)(int fd, void *buf, uint32_t nbytes);
/* o65m NuttX off_t is 64-bit (CONFIG_FS_LARGEFILE=y); under AAPCS32 offset passes in r2:r3 */
typedef int64_t  (*nuttx_lseek_fn)(int fd, int64_t offset, int whence);
typedef int      (*nuttx_close_fn)(int fd);
typedef int      (*nuttx_unlink_fn)(const char *pathname);
typedef void    *(*nuttx_opendir_fn)(const char *name);
typedef void    *(*nuttx_readdir_fn)(void *dirp);
typedef int      (*nuttx_closedir_fn)(void *dirp);

/* NuttX struct dirent layout on o65m: d_type at +0, d_name at +1 */
struct o65m_dirent {
    uint8_t d_type;
    char    d_name[1];
};

/*
 * All medium/large scratch buffers live in static .bss (~1.65 KB total) instead
 * of the UI owner task stack so every handler stays under ~200 B of stack.
 */
struct rec_state {
    uint8_t  inited;
    uint8_t  pump_active;
    int      open_fd;
    uint32_t open_size;
    int32_t  pump_timer_id;
    uint32_t pump_offset;
    uint32_t pump_rem;
    char     open_name[REC_NAME_MAX];
    char     path_buf[REC_PATH_MAX];
    uint8_t  tx_buf[REC_HDR_SIZE + REC_MAX_CHUNK_DATA];
    char     text_buf[REC_TEXT_RESP_MAX + 1u];
    char     lines_buf[REC_LINES_BUF_MAX];
};

static struct rec_state g_rec;

/* ---- Minimal freestanding helpers (zero external libc symbols) ---- */

static uint32_t rec_strlen(const char *s)
{
    uint32_t n = 0u;
    if (s == 0) {
        return 0u;
    }
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static int rec_streq(const char *a, const char *b)
{
    uint32_t i = 0u;
    if (a == 0 || b == 0) {
        return 0;
    }
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return 0;
        }
        i++;
    }
    return a[i] == b[i];
}

static int rec_starts_with(const char *s, const char *prefix)
{
    uint32_t i = 0u;
    if (s == 0 || prefix == 0) {
        return 0;
    }
    while (prefix[i] != '\0') {
        if (s[i] != prefix[i]) {
            return 0;
        }
        i++;
    }
    return 1;
}

static void rec_copy_str(char *dst, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (dst == 0 || cap == 0u) {
        return;
    }
    if (src != 0) {
        while (src[i] != '\0' && i + 1u < cap) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static uint32_t rec_append_str(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (dst == 0 || src == 0 || pos >= cap) {
        return pos;
    }
    while (src[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = src[i++];
    }
    dst[pos] = '\0';
    return pos;
}

static uint32_t rec_append_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
{
    char tmp[12];
    uint32_t n = 0u;
    if (val == 0u) {
        tmp[n++] = '0';
    } else {
        while (val > 0u && n < (uint32_t)sizeof(tmp)) {
            tmp[n++] = (char)('0' + (val % 10u));
            val /= 10u;
        }
    }
    while (n > 0u && pos + 1u < cap) {
        dst[pos++] = tmp[--n];
    }
    if (pos < cap) {
        dst[pos] = '\0';
    }
    return pos;
}

static uint32_t rec_parse_u32(const char *s, const char **end_out)
{
    uint32_t v = 0u;
    if (s == 0) {
        if (end_out != 0) {
            *end_out = 0;
        }
        return 0u;
    }
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (uint32_t)(*s - '0');
        s++;
    }
    if (end_out != 0) {
        *end_out = s;
    }
    return v;
}

static uint16_t rec_crc16_ccitt(const uint8_t *data, uint32_t len)
{
    uint16_t crc = 0xFFFFu;
    uint32_t i;
    for (i = 0u; i < len; i++) {
        uint32_t b;
        crc ^= (uint16_t)((uint16_t)data[i] << 8u);
        for (b = 0u; b < 8u; b++) {
            if ((crc & 0x8000u) != 0u) {
                crc = (uint16_t)((crc << 1u) ^ 0x1021u);
            } else {
                crc = (uint16_t)(crc << 1u);
            }
        }
    }
    return crc;
}

static void rec_put_u16_le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8u) & 0xFFu);
}

static void rec_put_u32_le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8u) & 0xFFu);
    p[2] = (uint8_t)((v >> 16u) & 0xFFu);
    p[3] = (uint8_t)((v >> 24u) & 0xFFu);
}

static uint32_t rec_get_u32_le(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8u) |
           ((uint32_t)p[2] << 16u) |
           ((uint32_t)p[3] << 24u);
}

/* ---- NuttX VFS wrappers ---- */

static int vfs_open_ro(const char *path)
{
    nuttx_open_fn fn = (nuttx_open_fn)(uintptr_t)FW_NUTTX_OPEN;
    return fn(path, NUTTX_O_RDONLY);
}

static int32_t vfs_read(int fd, void *buf, uint32_t nbytes)
{
    nuttx_read_fn fn = (nuttx_read_fn)(uintptr_t)FW_NUTTX_READ;
    return fn(fd, buf, nbytes);
}

static int64_t vfs_lseek(int fd, int64_t offset, int whence)
{
    nuttx_lseek_fn fn = (nuttx_lseek_fn)(uintptr_t)FW_NUTTX_LSEEK;
    return fn(fd, offset, whence);
}

static int vfs_close(int fd)
{
    nuttx_close_fn fn = (nuttx_close_fn)(uintptr_t)FW_NUTTX_CLOSE;
    return fn(fd);
}

static int vfs_unlink(const char *path)
{
    nuttx_unlink_fn fn = (nuttx_unlink_fn)(uintptr_t)FW_NUTTX_UNLINK;
    return fn(path);
}

static void *vfs_opendir(const char *path)
{
    nuttx_opendir_fn fn = (nuttx_opendir_fn)(uintptr_t)FW_NUTTX_OPENDIR;
    return fn(path);
}

static struct o65m_dirent *vfs_readdir(void *dirp)
{
    nuttx_readdir_fn fn = (nuttx_readdir_fn)(uintptr_t)FW_NUTTX_READDIR;
    return (struct o65m_dirent *)fn(dirp);
}

static int vfs_closedir(void *dirp)
{
    nuttx_closedir_fn fn = (nuttx_closedir_fn)(uintptr_t)FW_NUTTX_CLOSEDIR;
    return fn(dirp);
}

/* ---- Path & state helpers ---- */

static void rec_ensure_init(void)
{
    if (!g_rec.inited) {
        g_rec.open_fd = -1;
        g_rec.open_size = 0u;
        g_rec.open_name[0] = '\0';
        g_rec.pump_timer_id = -1;
        g_rec.pump_active = 0u;
        g_rec.pump_offset = 0u;
        g_rec.pump_rem = 0u;
        g_rec.inited = 1u;
    }
}

static void rec_pump_stop(const struct canopus_context_v1 *ctx)
{
    g_rec.pump_active = 0u;
    g_rec.pump_rem = 0u;
    if (g_rec.pump_timer_id >= 0 && ctx != 0 && ctx->time != 0 &&
        ctx->time->timer_stop != 0) {
        (void)ctx->time->timer_stop(ctx, g_rec.pump_timer_id);
    }
}

static void rec_pump_destroy(const struct canopus_context_v1 *ctx)
{
    rec_pump_stop(ctx);
    if (g_rec.pump_timer_id >= 0 && ctx != 0 && ctx->time != 0 &&
        ctx->time->timer_destroy != 0) {
        (void)ctx->time->timer_destroy(ctx, g_rec.pump_timer_id);
        g_rec.pump_timer_id = -1;
    }
}

static void rec_close_active(const struct canopus_context_v1 *ctx)
{
    rec_ensure_init();
    rec_pump_stop(ctx);
    if (g_rec.open_fd >= 0) {
        (void)vfs_close(g_rec.open_fd);
        g_rec.open_fd = -1;
    }
    g_rec.open_size = 0u;
    g_rec.open_name[0] = '\0';
}

/*
 * Stock o65m recorder names files "%lld" or "%lld-%02d" (no extension) and
 * skips ".", "..", "flag.bin", and "flagtmp.bin".
 */
static int rec_is_safe_name(const char *name, int allow_flag_bin)
{
    uint32_t i = 0u;
    if (name == 0 || name[0] == '\0' || name[0] == '.') {
        return 0;
    }
    while (name[i] != '\0') {
        char c = name[i];
        if (c == '/' || c == '\\' || c == ' ' || c == '\r' || c == '\n' || c == '\t') {
            return 0;
        }
        if (i + 1u >= REC_NAME_MAX) {
            return 0;
        }
        i++;
    }
    if (rec_streq(name, "flag.bin")) {
        return allow_flag_bin ? 1 : 0;
    }
    if (rec_streq(name, "flagtmp.bin")) {
        return 0;
    }
    return 1;
}

static int rec_build_path(char *out, uint32_t cap, const char *name)
{
    uint32_t pos = 0u;
    pos = rec_append_str(out, pos, cap, REC_DIR_PATH);
    pos = rec_append_str(out, pos, cap, "/");
    pos = rec_append_str(out, pos, cap, name);
    return pos + 1u < cap;
}

/*
 * Pure 32-bit Ogg/Opus duration parser (zero 64-bit division / zero __aeabi_uldivmod).
 * Reuses g_rec.tx_buf (476 B) so stack usage is near zero.
 * Ogg Opus always uses a 48 kHz granule clock regardless of input sample rate.
 */
static uint32_t rec_parse_ogg_duration_sec(int fd, uint32_t file_size)
{
    uint32_t tail_len;
    int64_t seek_pos;
    int32_t n;
    uint32_t i;
    const uint8_t *buf = g_rec.tx_buf;

    if (file_size < 27u) {
        return 0u;
    }
    tail_len = (uint32_t)sizeof(g_rec.tx_buf);
    if (tail_len > file_size) {
        tail_len = file_size;
    }
    seek_pos = (int64_t)(file_size - tail_len);
    if (vfs_lseek(fd, seek_pos, NUTTX_SEEK_SET) < 0) {
        return 0u;
    }
    n = vfs_read(fd, g_rec.tx_buf, tail_len);
    if (n < 14) {
        return 0u;
    }

    for (i = (uint32_t)n - 14u;; i--) {
        if (buf[i] == (uint8_t)'O' &&
            buf[i + 1u] == (uint8_t)'g' &&
            buf[i + 2u] == (uint8_t)'g' &&
            buf[i + 3u] == (uint8_t)'S') {
            uint32_t gp_lo = rec_get_u32_le(&buf[i + 6u]);
            uint32_t gp_hi = rec_get_u32_le(&buf[i + 10u]);
            if (!(gp_lo == 0xFFFFFFFFu && gp_hi == 0xFFFFFFFFu) &&
                (gp_lo != 0u || gp_hi != 0u)) {
                uint32_t sec_lo = (gp_lo <= 0xFFFFFFFFu - 24000u)
                    ? ((gp_lo + 24000u) / 48000u)
                    : (gp_lo / 48000u);
                uint32_t sec = sec_lo + gp_hi * 89478u;
                return sec > 0u ? sec : 1u;
            }
        }
        if (i == 0u) {
            break;
        }
    }
    return 0u;
}

static void rec_file_info(const char *path, uint32_t *size_out, uint32_t *dur_out)
{
    int fd;
    int64_t sz;
    uint32_t fsz;

    *size_out = 0u;
    *dur_out = 0u;
    fd = vfs_open_ro(path);
    if (fd < 0) {
        return;
    }
    sz = vfs_lseek(fd, 0, NUTTX_SEEK_END);
    if (sz > 0) {
        fsz = (uint32_t)sz;
        *size_out = fsz;
        *dur_out = rec_parse_ogg_duration_sec(fd, fsz);
    }
    (void)vfs_close(fd);
}

static void rec_send_text(const struct canopus_context_v1 *ctx, const char *msg)
{
    uint32_t len;
    if (ctx == 0 || ctx->connect == 0 || ctx->connect->send == 0 || msg == 0) {
        return;
    }
    len = rec_strlen(msg);
    if (len > CANOPUS_CONNECT_DATA_MAX) {
        len = CANOPUS_CONNECT_DATA_MAX;
    }
    (void)ctx->connect->send(ctx, CANOPUS_CONNECT_TEXT, msg, len);
}

static int32_t rec_send_chunk_frame(const struct canopus_context_v1 *ctx,
                                    uint32_t offset,
                                    uint32_t got,
                                    uint16_t flags)
{
    uint16_t crc = rec_crc16_ccitt(&g_rec.tx_buf[REC_HDR_SIZE], got);
    g_rec.tx_buf[0] = (uint8_t)'R';
    g_rec.tx_buf[1] = (uint8_t)'E';
    rec_put_u16_le(&g_rec.tx_buf[2], flags);
    rec_put_u32_le(&g_rec.tx_buf[4], offset);
    rec_put_u16_le(&g_rec.tx_buf[8], (uint16_t)got);
    rec_put_u16_le(&g_rec.tx_buf[10], crc);
    return ctx->connect->send(ctx, CANOPUS_CONNECT_BINARY, g_rec.tx_buf, REC_HDR_SIZE + got);
}

/* ---- Background-safe GETM burst pump (zero BUSY deadlock) ---- */

static void rec_pump_step(const struct canopus_context_v1 *ctx);

static void rec_pump_tick(const struct canopus_context_v1 *ctx, int32_t timer_id, void *user_data)
{
    (void)timer_id;
    (void)user_data;
    if (!g_rec.pump_active || g_rec.pump_rem == 0u) {
        rec_pump_stop(ctx);
        return;
    }
    rec_pump_step(ctx);
}

static void rec_pump_schedule(const struct canopus_context_v1 *ctx)
{
    if (ctx == 0 || ctx->time == 0 || ctx->time->timer_create == 0 ||
        ctx->time->timer_start == 0) {
        rec_pump_stop(ctx);
        return;
    }
    if (g_rec.pump_timer_id < 0) {
        int32_t tid = ctx->time->timer_create(ctx, REC_PUMP_INTERVAL_MS, 1, rec_pump_tick, 0);
        if (tid < 0) {
            rec_pump_stop(ctx);
            return;
        }
        g_rec.pump_timer_id = tid;
        if (canopus_services_has(ctx, CANOPUS_SVC_TIME, 2u) &&
            ctx->time->timer_set_background != 0) {
            (void)ctx->time->timer_set_background(ctx, tid, 1);
        }
    }
    g_rec.pump_active = 1u;
    (void)ctx->time->timer_start(ctx, g_rec.pump_timer_id);
}

static void rec_pump_step(const struct canopus_context_v1 *ctx)
{
    uint32_t sent_this_call = 0u;

    if (ctx == 0 || ctx->connect == 0 || ctx->connect->send == 0 || g_rec.open_fd < 0) {
        rec_pump_stop(ctx);
        return;
    }
    if (g_rec.pump_rem == 0u) {
        rec_pump_stop(ctx);
        return;
    }

    if (g_rec.pump_offset < g_rec.open_size) {
        if (vfs_lseek(g_rec.open_fd, (int64_t)g_rec.pump_offset, NUTTX_SEEK_SET) < 0) {
            rec_pump_stop(ctx);
            rec_send_text(ctx, "ERR SEEK");
            return;
        }
    }

    while (g_rec.pump_rem > 0u && sent_this_call < REC_MAX_BURST_CHUNKS) {
        uint32_t cur = g_rec.pump_offset;
        uint32_t got = 0u;
        uint16_t flags = 0u;
        int32_t rc;

        if (cur >= g_rec.open_size) {
            flags |= REC_FLAG_EOF;
        } else {
            uint32_t avail = g_rec.open_size - cur;
            uint32_t want = avail > REC_MAX_CHUNK_DATA ? REC_MAX_CHUNK_DATA : avail;
            int32_t n = vfs_read(g_rec.open_fd, &g_rec.tx_buf[REC_HDR_SIZE], want);
            if (n < 0) {
                rec_pump_stop(ctx);
                rec_send_text(ctx, "ERR READ");
                return;
            }
            got = (uint32_t)n;
            if (got == 0u || cur + got >= g_rec.open_size) {
                flags |= REC_FLAG_EOF;
            }
        }

        rc = rec_send_chunk_frame(ctx, cur, got, flags);
        if (rc == CANOPUS_SVC_ERR_BUSY) {
            /* Event ring is momentarily full: retry on the next 10 ms tick without dropping. */
            rec_pump_schedule(ctx);
            return;
        }
        if (rc != 0) {
            /* Listener gone or disconnected. */
            rec_pump_stop(ctx);
            return;
        }

        g_rec.pump_offset = cur + got;
        g_rec.pump_rem--;
        sent_this_call++;

        if ((flags & REC_FLAG_EOF) != 0u) {
            rec_pump_stop(ctx);
            return;
        }
    }

    if (g_rec.pump_rem > 0u) {
        rec_pump_schedule(ctx);
    } else {
        rec_pump_stop(ctx);
    }
}

/* ---- Command handlers ---- */

static void rec_handle_list(const struct canopus_context_v1 *ctx, uint32_t start)
{
    void *dirp;
    struct o65m_dirent *de;
    uint32_t total = 0u;
    uint32_t returned = 0u;
    uint32_t lpos = 0u;
    uint32_t hpos = 0u;

    rec_pump_stop(ctx);
    g_rec.lines_buf[0] = '\0';
    dirp = vfs_opendir(REC_DIR_PATH);
    if (dirp == 0) {
        rec_send_text(ctx, "LIST 0 0 0");
        return;
    }

    while ((de = vfs_readdir(dirp)) != 0) {
        const char *name = de->d_name;
        if (!rec_is_safe_name(name, 0)) {
            continue;
        }
        if (total >= start && returned < 8u) {
            uint32_t sz = 0u;
            uint32_t dur = 0u;
            uint32_t est_len = rec_strlen(name) + 32u;
            if (lpos + est_len < REC_LINES_BUF_MAX) {
                if (rec_build_path(g_rec.path_buf, REC_PATH_MAX, name)) {
                    rec_file_info(g_rec.path_buf, &sz, &dur);
                }
                lpos = rec_append_str(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, "\n");
                lpos = rec_append_u32(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, total);
                lpos = rec_append_str(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, " ");
                lpos = rec_append_u32(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, sz);
                lpos = rec_append_str(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, " ");
                lpos = rec_append_u32(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, dur);
                lpos = rec_append_str(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, " ");
                lpos = rec_append_str(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, name);
                returned++;
            }
        }
        total++;
    }
    (void)vfs_closedir(dirp);

    g_rec.text_buf[0] = '\0';
    hpos = rec_append_str(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, "LIST ");
    hpos = rec_append_u32(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, total);
    hpos = rec_append_str(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, " ");
    hpos = rec_append_u32(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, start);
    hpos = rec_append_str(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, " ");
    hpos = rec_append_u32(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, returned);
    hpos = rec_append_str(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, g_rec.lines_buf);
    (void)hpos;
    rec_send_text(ctx, g_rec.text_buf);
}

static void rec_handle_open(const struct canopus_context_v1 *ctx, const char *name)
{
    int fd;
    int64_t sz;
    uint32_t pos = 0u;

    if (!rec_is_safe_name(name, 1)) {
        rec_send_text(ctx, "ERR BAD_NAME");
        return;
    }
    if (!rec_build_path(g_rec.path_buf, REC_PATH_MAX, name)) {
        rec_send_text(ctx, "ERR PATH_TOO_LONG");
        return;
    }

    rec_close_active(ctx);
    fd = vfs_open_ro(g_rec.path_buf);
    if (fd < 0) {
        rec_send_text(ctx, "ERR NOT_FOUND");
        return;
    }

    sz = vfs_lseek(fd, 0, NUTTX_SEEK_END);
    if (sz < 0) {
        (void)vfs_close(fd);
        rec_send_text(ctx, "ERR SEEK_FAILED");
        return;
    }
    (void)vfs_lseek(fd, 0, NUTTX_SEEK_SET);

    g_rec.open_fd = fd;
    g_rec.open_size = (uint32_t)sz;
    rec_copy_str(g_rec.open_name, REC_NAME_MAX, name);

    g_rec.text_buf[0] = '\0';
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "OK ");
    pos = rec_append_u32(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.open_size);
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, " ");
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.open_name);
    (void)pos;
    rec_send_text(ctx, g_rec.text_buf);
}

static void rec_handle_get(const struct canopus_context_v1 *ctx, uint32_t offset, uint32_t req_len)
{
    uint32_t want;
    uint32_t got = 0u;
    uint16_t flags = 0u;

    rec_pump_stop(ctx);
    if (ctx == 0 || ctx->connect == 0 || ctx->connect->send == 0) {
        return;
    }
    if (g_rec.open_fd < 0) {
        rec_send_text(ctx, "ERR NOT_OPEN");
        return;
    }

    want = req_len;
    if (want == 0u || want > REC_MAX_CHUNK_DATA) {
        want = REC_MAX_CHUNK_DATA;
    }

    if (offset >= g_rec.open_size) {
        got = 0u;
        flags |= REC_FLAG_EOF;
    } else {
        uint32_t avail = g_rec.open_size - offset;
        int32_t n;
        if (want > avail) {
            want = avail;
        }
        if (vfs_lseek(g_rec.open_fd, (int64_t)offset, NUTTX_SEEK_SET) < 0) {
            rec_send_text(ctx, "ERR SEEK");
            return;
        }
        n = vfs_read(g_rec.open_fd, &g_rec.tx_buf[REC_HDR_SIZE], want);
        if (n < 0) {
            rec_send_text(ctx, "ERR READ");
            return;
        }
        got = (uint32_t)n;
        if (got == 0u || offset + got >= g_rec.open_size) {
            flags |= REC_FLAG_EOF;
        }
    }

    (void)rec_send_chunk_frame(ctx, offset, got, flags);
}

static void rec_handle_getm(const struct canopus_context_v1 *ctx, uint32_t offset, uint32_t count)
{
    if (ctx == 0 || ctx->connect == 0 || ctx->connect->send == 0) {
        return;
    }
    if (g_rec.open_fd < 0) {
        rec_send_text(ctx, "ERR NOT_OPEN");
        return;
    }
    if (count == 0u) {
        count = 1u;
    }
    if (count > REC_MAX_BURST_CHUNKS) {
        count = REC_MAX_BURST_CHUNKS;
    }

    /* If a prior GETM still has pending chunks queued for the 10 ms pump and this
     * request is contiguous, extend pump_rem in-order instead of overwriting. */
    if (g_rec.pump_active && g_rec.pump_rem > 0u &&
        offset == g_rec.pump_offset + g_rec.pump_rem * REC_MAX_CHUNK_DATA) {
        uint32_t next_rem = g_rec.pump_rem + count;
        g_rec.pump_rem = next_rem > REC_MAX_PUMP_REM ? REC_MAX_PUMP_REM : next_rem;
    } else {
        g_rec.pump_offset = offset;
        g_rec.pump_rem = count;
    }
    rec_pump_step(ctx);
}

static void rec_handle_del(const struct canopus_context_v1 *ctx, const char *name)
{
    uint32_t pos = 0u;

    if (!rec_is_safe_name(name, 0)) {
        rec_send_text(ctx, "ERR BAD_NAME");
        return;
    }
    if (!rec_build_path(g_rec.path_buf, REC_PATH_MAX, name)) {
        rec_send_text(ctx, "ERR PATH_TOO_LONG");
        return;
    }
    if (g_rec.open_fd >= 0 && rec_streq(g_rec.open_name, name)) {
        rec_close_active(ctx);
    }
    if (vfs_unlink(g_rec.path_buf) != 0) {
        rec_send_text(ctx, "ERR UNLINK");
        return;
    }

    g_rec.text_buf[0] = '\0';
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "OK DEL ");
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, name);
    (void)pos;
    rec_send_text(ctx, g_rec.text_buf);
}

static void rec_on_connect_msg(const struct canopus_context_v1 *ctx,
                               uint32_t kind,
                               const void *data,
                               uint32_t len,
                               void *user_data)
{
    char cmd[128];
    uint32_t i = 0u;
    const char *src;

    (void)user_data;
    rec_ensure_init();

    if (kind != CANOPUS_CONNECT_TEXT || data == 0 || len == 0u) {
        rec_send_text(ctx, "ERR TEXT_ONLY");
        return;
    }

    src = (const char *)data;
    while (i < len && i + 1u < (uint32_t)sizeof(cmd)) {
        char c = src[i];
        if (c == '\r' || c == '\n') {
            break;
        }
        cmd[i++] = c;
    }
    while (i > 0u && (cmd[i - 1u] == ' ' || cmd[i - 1u] == '\t')) {
        i--;
    }
    cmd[i] = '\0';

    if (rec_streq(cmd, "PING")) {
        rec_send_text(ctx, "PONG " REC_MODULE_ID " " REC_MODULE_VERSION);
    } else if (rec_streq(cmd, "LIST")) {
        rec_handle_list(ctx, 0u);
    } else if (rec_starts_with(cmd, "LIST ")) {
        rec_handle_list(ctx, rec_parse_u32(cmd + 5u, 0));
    } else if (rec_starts_with(cmd, "OPEN ")) {
        const char *arg = cmd + 5u;
        while (*arg == ' ') {
            arg++;
        }
        rec_handle_open(ctx, arg);
    } else if (rec_starts_with(cmd, "GETM ")) {
        const char *next = 0;
        uint32_t offset = rec_parse_u32(cmd + 5u, &next);
        uint32_t count = rec_parse_u32(next, 0);
        rec_handle_getm(ctx, offset, count);
    } else if (rec_starts_with(cmd, "GET ")) {
        const char *next = 0;
        uint32_t offset = rec_parse_u32(cmd + 4u, &next);
        uint32_t req_len = rec_parse_u32(next, 0);
        rec_handle_get(ctx, offset, req_len);
    } else if (rec_streq(cmd, "CLOSE")) {
        rec_close_active(ctx);
        rec_send_text(ctx, "OK CLOSED");
    } else if (rec_starts_with(cmd, "DEL ")) {
        const char *arg = cmd + 4u;
        while (*arg == ' ') {
            arg++;
        }
        rec_handle_del(ctx, arg);
    } else {
        rec_send_text(ctx, "ERR UNKNOWN_CMD");
    }
}

/* ---- Canopus module lifecycle ---- */

static int32_t rec_prepare(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    rec_ensure_init();
    return 0;
}

static int32_t rec_activate(const struct canopus_context_v1 *ctx)
{
    rec_ensure_init();
    if (ctx == 0 || ctx->connect == 0 || ctx->connect->listen == 0) {
        return -1;
    }
    return ctx->connect->listen(ctx, rec_on_connect_msg, 0);
}

static int32_t rec_deactivate(const struct canopus_context_v1 *ctx)
{
    if (ctx != 0 && ctx->connect != 0 && ctx->connect->listen != 0) {
        (void)ctx->connect->listen(ctx, 0, 0);
    }
    rec_close_active(ctx);
    rec_pump_destroy(ctx);
    return 0;
}

static int32_t rec_stop(const struct canopus_context_v1 *ctx)
{
    return rec_deactivate(ctx);
}

static int32_t rec_query(struct canopus_status_writer_v1 *writer)
{
    (void)writer;
    return 0;
}

/*
 * Populate target_id dynamically from SHF_STRINGS literal CANOPUS_TARGET_ID
 * to keep "i-wa" (0x61772d69) out of .data (flash-pointer validator safety).
 */
static struct canopus_module_descriptor_v1 s_descriptor = {
    sizeof(struct canopus_module_descriptor_v1),
    CANOPUS_ABI_MAJOR,
    CANOPUS_ABI_MINOR,
    0u,
    REC_MODULE_ID,
    REC_MODULE_VERSION,
    "rec-export-o65m",
    "",
    rec_prepare,
    rec_activate,
    rec_deactivate,
    rec_stop,
    rec_query,
    0,
    0,
};

static int rec_register_self(const struct canopus_context_v1 *ctx)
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
    (void)rec_register_self(ctx);
}

#ifdef CANOPUS_SUP_ET_REL_ENTRY
int module_initialize(void *modinfo);
int __attribute__((used)) module_initialize(void *modinfo)
{
    (void)modinfo;
    return rec_register_self(0);
}
#endif
