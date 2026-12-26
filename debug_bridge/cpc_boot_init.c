/*
 * Silent WAMR boot initializer for Canopus Supervisor on o65m (3.110.078).
 *
 * Mirrors the production installer's post-insmod CPC2 sequence without opening
 * the Manager UI on cold boot:
 *   1. NATIVE_STAGE 0  (cmd=13, stage=0) -> register native Manager app
 *   2. NATIVE_STAGE 2  (cmd=13, stage=2) -> publish Manager launcher icon
 *   3. RESTORE_BOOT    (cmd=14)          -> restore & activate enabled modules
 *   4. NATIVE_STAGE 1  (cmd=13, stage=1) -> register enabled module pages
 *   5. NATIVE_STAGE 2  (cmd=13, stage=2) -> refresh launcher app list
 *
 * Build on host (clang + lld):
 *   clang --target=wasm32 -O2 -nostdlib -Wl,--no-entry \
 *     -Wl,--export=main -Wl,--allow-undefined \
 *     -o cpc_boot_init.wasm cpc_boot_init.c
 *
 * Run on watch (65 KB WAMR stack; avoids /bin/sh 4 KB stack overflow):
 *   iwasm --interp --heap-size=16384 /data/canopus/cpc_boot_init.wasm
 */
#include <stdint.h>
#include <stddef.h>

extern int open(const char *path, int oflag, void *mode_ptr); /* ($i*)i */
extern int read(int fd, void *buf, uint32_t count);          /* (i*i)i */
extern int write(int fd, const void *buf, uint32_t count);   /* (i*i)i */
extern int close(int fd);                                    /* (i)i */

#define O_RDONLY 0x0001
#define O_WRONLY 0x0002
#define O_RDWR   0x0003
#define O_CREAT  0x0004
#define O_TRUNC  0x0020

#define UNINSTALL_DB_PATH     "/data/app/system/uninstall_app.db"
#define UNINSTALL_DB_BAK_PATH "/data/app/system/uninstall_app.db.bak"
#define MANAGER_PKG_NAME      "com.canopus.manager"
#define UNINSTALL_DB_BUF_CAP  4096u

#define CPC2_MAGIC        0x43504332u
#define CPC2_HEADER_SIZE  36u
#define CPC2_VERSION      1u
#define CPC2_ABI_MAJOR    2u
#define CMD_NATIVE_STAGE  13u
#define CMD_RESTORE_BOOT  14u
#define RESULT_COMPLETED  5u

static char g_db_buf[UNINSTALL_DB_BUF_CAP];
static char g_db_out[UNINSTALL_DB_BUF_CAP];

static void put_u16le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void put_u32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static uint32_t get_u32le(const uint8_t *p) {
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void write_str(const char *s) {
    uint32_t n = 0;
    while (s[n]) n++;
    if (n) write(1, s, n);
}

static void write_int(int v) {
    char buf[16];
    int i = 0;
    uint32_t u;
    if (v < 0) {
        write(1, "-", 1);
        u = (uint32_t)(-(v + 1)) + 1u;
    } else {
        u = (uint32_t)v;
    }
    if (u == 0) {
        write(1, "0", 1);
        return;
    }
    while (u > 0) {
        buf[i++] = (char)('0' + (u % 10u));
        u /= 10u;
    }
    while (i > 0) {
        write(1, &buf[--i], 1);
    }
}

static uint32_t c_strlen(const char *s) {
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}

static int find_substr(const char *hay, uint32_t hay_len, const char *needle) {
    uint32_t nlen = c_strlen(needle);
    if (nlen == 0u || nlen > hay_len) return -1;
    for (uint32_t i = 0; i + nlen <= hay_len; i++) {
        uint32_t j = 0;
        while (j < nlen && hay[i + j] == needle[j]) j++;
        if (j == nlen) return (int)i;
    }
    return -1;
}

static int write_all_file(const char *path, const char *buf, uint32_t len) {
    uint32_t mode = 0666u;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, &mode);
    if (fd < 0) return -1;
    uint32_t off = 0;
    while (off < len) {
        int w = write(fd, buf + off, len - off);
        if (w <= 0) {
            close(fd);
            return -2;
        }
        off += (uint32_t)w;
    }
    close(fd);
    return 0;
}

/* Remove JSON object or quoted string entry containing MANAGER_PKG_NAME from
 * cJSON-formatted /data/app/system/uninstall_app.db without altering unrelated entries.
 * Returns 1 if removed (new len in *out_len), 0 if absent, <0 if format unrecognized. */
static int strip_manager_from_json(const char *in, uint32_t in_len,
                                   char *out, uint32_t *out_len) {
    const char *pkg_tok = "\"" MANAGER_PKG_NAME "\"";
    int pos = find_substr(in, in_len, pkg_tok);
    if (pos < 0) return 0;

    uint32_t p = (uint32_t)pos;
    uint32_t tok_end = p + c_strlen(pkg_tok);

    /* Find enclosing `{ ... }` object if present; otherwise remove quoted token itself. */
    uint32_t start = p;
    uint32_t end = tok_end;
    int found_obj = 0;
    while (start > 0u) {
        char c = in[start - 1u];
        if (c == '{') {
            start -= 1u;
            found_obj = 1;
            break;
        }
        if (c == '}' || c == '[' || c == ']') break;
        start -= 1u;
    }
    if (found_obj) {
        while (end < in_len && in[end] != '}') end++;
        if (end >= in_len || in[end] != '}') return -1;
        end += 1u; /* include closing '}' */
    } else {
        start = p;
        end = tok_end;
    }

    /* Consume either a trailing comma (preferred) or a leading comma so JSON stays valid. */
    uint32_t ws_after = end;
    while (ws_after < in_len && (in[ws_after] == ' ' || in[ws_after] == '\t' ||
                                 in[ws_after] == '\r' || in[ws_after] == '\n')) {
        ws_after++;
    }
    if (ws_after < in_len && in[ws_after] == ',') {
        end = ws_after + 1u;
    } else {
        uint32_t ws_before = start;
        while (ws_before > 0u && (in[ws_before - 1u] == ' ' || in[ws_before - 1u] == '\t' ||
                                  in[ws_before - 1u] == '\r' || in[ws_before - 1u] == '\n')) {
            ws_before--;
        }
        if (ws_before > 0u && in[ws_before - 1u] == ',') {
            start = ws_before - 1u;
        }
    }

    uint32_t n = 0;
    for (uint32_t i = 0; i < start; i++) out[n++] = in[i];
    for (uint32_t i = end; i < in_len; i++) out[n++] = in[i];
    out[n] = '\0';
    *out_len = n;
    return 1;
}

/* Pre-registration guard for o65m (FW 3.110.078):
 * install_app_cb @ 0x60adcdc0 reads /data/app/system/uninstall_app.db (list @ 0x61a72450)
 * and silently deletes the launcher icon milliseconds after app_install if the package
 * is listed. Only modifies the file when com.canopus.manager is actually present, after
 * saving a .bak copy. */
static void guard_uninstall_db(void) {
    int fd = open(UNINSTALL_DB_PATH, O_RDONLY, NULL);
    if (fd < 0) {
        write_str("canopus_boot: uninstall_db absent\n");
        return;
    }
    uint32_t total = 0;
    while (total + 1u < UNINSTALL_DB_BUF_CAP) {
        int r = read(fd, g_db_buf + total, UNINSTALL_DB_BUF_CAP - 1u - total);
        if (r <= 0) break;
        total += (uint32_t)r;
    }
    close(fd);
    g_db_buf[total] = '\0';

    if (total + 1u >= UNINSTALL_DB_BUF_CAP) {
        write_str("canopus_boot: uninstall_db too_large\n");
        return;
    }

    uint32_t out_len = 0;
    int rc = strip_manager_from_json(g_db_buf, total, g_db_out, &out_len);
    if (rc == 0) {
        write_str("canopus_boot: uninstall_db clean\n");
        return;
    }
    if (rc < 0) {
        write_str("canopus_boot: uninstall_db skip_unrecognized\n");
        return;
    }
    if (write_all_file(UNINSTALL_DB_BAK_PATH, g_db_buf, total) != 0) {
        write_str("canopus_boot: uninstall_db backup_err\n");
        return;
    }
    if (write_all_file(UNINSTALL_DB_PATH, g_db_out, out_len) != 0) {
        write_str("canopus_boot: uninstall_db write_err\n");
        return;
    }
    write_str("canopus_boot: uninstall_db cleared " MANAGER_PKG_NAME "\n");
}

static int send_cpc2(const char *label, uint32_t cmd, uint32_t req_id,
                     int has_u32_payload, uint32_t payload_val) {
    uint8_t req[40];
    uint8_t resp[64];
    uint32_t plen = has_u32_payload ? 4u : 0u;
    uint32_t total = CPC2_HEADER_SIZE + plen;

    put_u32le(req + 0, CPC2_MAGIC);
    put_u16le(req + 4, CPC2_HEADER_SIZE);
    put_u16le(req + 6, CPC2_VERSION);
    put_u16le(req + 8, CPC2_ABI_MAJOR);
    put_u16le(req + 10, 0u);
    put_u32le(req + 12, total);
    put_u32le(req + 16, cmd);
    put_u32le(req + 20, req_id);
    put_u32le(req + 24, 0u);
    put_u32le(req + 28, 0u);
    put_u32le(req + 32, plen);
    if (has_u32_payload) {
        put_u32le(req + 36, payload_val);
    }

    int dfd = open("/dev/canopus", O_RDWR, NULL);
    write_str("canopus_boot: ");
    write_str(label);
    if (dfd < 0) {
        write_str(" open_err=");
        write_int(dfd);
        write_str("\n");
        return -1;
    }
    int w = write(dfd, req, total);
    /* Single read immediately after write; never loop-read /dev/canopus. */
    int r = (w == (int)total) ? read(dfd, resp, CPC2_HEADER_SIZE) : -1;
    close(dfd);

    write_str(" w=");
    write_int(w);
    write_str(" r=");
    write_int(r);
    if (r >= (int)CPC2_HEADER_SIZE && get_u32le(resp) == CPC2_MAGIC) {
        uint32_t res = get_u32le(resp + 28);
        write_str(" result=");
        write_int((int)res);
        write_str("\n");
        return (res == RESULT_COMPLETED) ? 0 : (int)res;
    }
    write_str(" bad_reply\n");
    return -2;
}

int main(void) {
    int rc = 0;
    /* Clear stale uninstall blacklist entry before app_install broadcasts event 27. */
    guard_uninstall_db();
    if (send_cpc2("STAGE0_MGR", CMD_NATIVE_STAGE, 1u, 1, 0u) != 0) rc = 1;
    if (send_cpc2("STAGE2_ICON", CMD_NATIVE_STAGE, 2u, 1, 2u) != 0) rc = 1;
    /* Non-critical: third-party module restore failure must not block Manager. */
    (void)send_cpc2("RESTORE_BOOT", CMD_RESTORE_BOOT, 3u, 0, 0u);
    (void)send_cpc2("STAGE1_MODS", CMD_NATIVE_STAGE, 4u, 1, 1u);
    (void)send_cpc2("STAGE2_REFRESH", CMD_NATIVE_STAGE, 5u, 1, 2u);
    return rc;
}
