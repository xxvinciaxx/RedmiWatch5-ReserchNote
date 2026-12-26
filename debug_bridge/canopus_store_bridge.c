/*
 * Native WAMR Canopus Store Bridge Daemon for REDMI Watch 5 eSIM (o65m 3.110.078).
 *
 * Bridges the sandboxed QuickApp `com.canopus.store` with `/dev/canopus`:
 *   1. Loads persistent installed-module version DB (`/data/canopus/store_installed.db`)
 *      at startup (with fallback migration from `store_status.json`) and prunes any
 *      module whose artifacts were removed from `/data/canopus/`.
 *   2. Sleeps with ZERO wakeups while screen is OFF via native NuttX poll()
 *      on `/dev/uorb/screen_status0` (timeout = -1).
 *   3. While screen is ON, polls every 1000 ms for:
 *        `/data/quickapp/files/com.canopus.store/install_cmd.txt`
 *      Supported commands:
 *        - `install <id> <version> <sha256> <filename>`
 *        - `mass_install <bundle_filename>`
 *        - `disable <id>`
 *        - `remove <id>`
 *        - `probe <id1> <id2> ...`  (detects modules installed via canopus-push / manually)
 *   4. Extracts `artifacts/<target>/module.elf` and `receipts/<target>.cmi`
 *      from `/data/quickapp/files/com.canopus.store/stage/<id>.canopus` (tar)
 *      to `/data/canopus/inbox/<id>.ko.next` and `<id>.cmi.next`.
 *   5. Sends verified CPC2 v2 frames to `/dev/canopus`:
 *        - CMD_INSTALL      (2):  payload = "<id>\0"
 *        - CMD_ENABLE       (3):  payload = "<id>"
 *        - CMD_DISABLE      (4):  payload = "<id>"
 *        - CMD_REMOVE       (5):  payload = "<id>"
 *        - CMD_ACTIVATE     (11): payload = "<id>"
 *        - CMD_NATIVE_STAGE (13): payload = u32le(1) (register module pages)
 *        - CMD_NATIVE_STAGE (13): payload = u32le(2) (refresh launcher list)
 *   6. Persists installed versions to `/data/canopus/store_installed.db` and writes
 *      live status JSON to `/data/quickapp/files/com.canopus.store/store_status.json`
 *      (including `reboot_required` hint for resident modules).
 *
 * Kill-switch: `/data/no_canopus_store` or `/data/no_canopus`
 *
 * Build on host (clang + lld):
 *   clang --target=wasm32 -Os -nostdlib -fno-builtin \
 *     -Wl,--no-entry -Wl,--export=main -Wl,--allow-undefined \
 *     -o debug_bridge/canopus_store_bridge.wasm debug_bridge/canopus_store_bridge.c
 *
 * Run on watch:
 *   iwasm --interp --heap-size=16384 /data/canopus/canopus_store_bridge.wasm &
 */

#include <stdint.h>
#include <stddef.h>

/* Verified o65m WAMR libc syscall imports */
extern int open(const char *path, int oflag, void *mode_ptr); /* ($i*)i */
extern int read(int fd, void *buf, uint32_t count);           /* (i*i)i */
extern int write(int fd, const void *buf, uint32_t count);    /* (i*i)i */
extern int close(int fd);                                     /* (i)i   */
extern int unlink(const char *pathname);                      /* ($)i   */
extern int rename(const char *oldpath, const char *newpath);  /* ($$)i  */
extern int fsync(int fd);                                     /* (i)i   */
extern int mkdir(const char *pathname, int mode);             /* ($i)i  */
extern int poll(void *fds, uint32_t nfds, int timeout_ms);    /* (*ii)i */
extern int usleep(uint32_t usec);                             /* (i)i   */

/* Verified NuttX o65m open() flags */
#define O_RDONLY    0x0001
#define O_WRONLY    0x0002
#define O_RDWR      0x0003
#define O_CREAT     0x0004
#define O_TRUNC     0x0020
#define O_NONBLOCK  0x0040

/* Verified against o65m FW 3.110.078 NuttX poll() @ 0x60b7624c (stride = 0x18) */
struct nuttx_pollfd {
    int32_t  fd;
    uint32_t events;
    uint32_t revents;
    uint32_t arg;
    uint32_t cb;
    uint32_t priv;
};
_Static_assert(sizeof(struct nuttx_pollfd) == 24, "NuttX pollfd must be 24 bytes");

#define NUTTX_POLLIN 0x01u

struct screen_ev_s {
    uint64_t timestamp;
    uint32_t val; /* != 0: screen ON, 0: screen OFF */
    uint32_t pad;
};

/* Verified CPC2 protocol constants from canopus_supervisor.elf */
#define CPC2_MAGIC        0x43504332u
#define CPC2_HEADER_SIZE  36u
#define CPC2_KIND_REQUEST  1u
#define CPC2_KIND_RESPONSE 2u
#define CPC2_ABI_MAJOR     2u

#define CMD_INSTALL       2u
#define CMD_ENABLE        3u
#define CMD_DISABLE       4u
#define CMD_REMOVE        5u
#define CMD_ACTIVATE      11u
#define CMD_NATIVE_STAGE  13u

#define RESULT_COMPLETED       5u
#define RESULT_REBOOT_REQUIRED 8u

#define STORE_ROOT        "/data/quickapp/files/com.canopus.store"
#define CMD_PATH          STORE_ROOT "/install_cmd.txt"
#define STATUS_PATH       STORE_ROOT "/store_status.json"
#define STAGE_DIR         STORE_ROOT "/stage/"
#define CANOPUS_DIR       "/data/canopus"
#define INSTALLED_DB_PATH "/data/canopus/store_installed.db"
#define INBOX_PATH        "/data/canopus/inbox"
#define INBOX_DIR         "/data/canopus/inbox/"
#define MASS_DIR          "/data/mass"
#define MASS_DIR_PREFIX   "/data/mass/"
#define MASS_MANIFEST_SCHEMA    1u
#define MASS_MAX_MANIFEST_BYTES 4096u
#define MASS_MAX_SHASUMS_BYTES  16384u
#define MASS_MAX_FILE_BYTES     (2u * 1024u * 1024u)
#define MASS_MAX_TOTAL_BYTES    (8u * 1024u * 1024u)
#define TARGET_ID         "redmi-watch-5-esim-3.110.078"
#define TAR_ELF_PATH          "artifacts/" TARGET_ID "/module.elf"
#define TAR_CMI_PATH          "receipts/" TARGET_ID ".cmi"
#define TAR_RES_COMMON_PREFIX "resources/common/"
#define TAR_RES_TARGET_PREFIX "resources/" TARGET_ID "/"
#define SCREEN_TOPIC      "/dev/uorb/screen_status0"
#define KILL_STORE        "/data/no_canopus_store"
#define KILL_CANOPUS      "/data/no_canopus"

#define OTA_DIR           "/data/ota"
#define OTA_ZIP_PATH      "/data/ota/ota.zip"
#define OTA_PART_PATH     "/data/ota/ota.zip.part"
#define OTA_MAX_BYTES     (25u * 1024u * 1024u)
#define FW_VERSION_PATH   "/quickapp/.fw_version"
#define FW_ROM_REV_PATH   "/quickapp/.rom_rev"

#define MAX_TRACKED       32
#define COPY_BUF_SIZE     8192

struct installed_rec {
    char id[32];
    char ver[24];
    int  used;
};

static struct installed_rec g_installed[MAX_TRACKED];
static uint8_t g_copy_buf[COPY_BUF_SIZE];
static uint8_t g_tar_hdr[512];
static uint8_t g_req_buf[CPC2_HEADER_SIZE + 128];
static uint8_t g_resp_buf[64];
static char    g_json_buf[2048];
static char    g_db_buf[2048];
static char    g_mass_manifest[MASS_MAX_MANIFEST_BYTES];
static uint32_t g_req_seq = 500u;
static char    g_fw_tag[32];
static char    g_fw_variant[24];
static char    g_fw_rom_rev[12];
static int     g_fw_ver_loaded = 0;

static uint32_t c_strlen(const char *s) {
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}

static int c_streq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static void c_strcpy_n(char *dst, uint32_t cap, const char *src) {
    uint32_t i = 0;
    if (cap == 0) return;
    while (src[i] && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void log_str(const char *s) {
    uint32_t n = c_strlen(s);
    if (n) write(1, s, n);
}

static void log_int(int v) {
    char b[16];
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
    while (u > 0 && i < 15) {
        b[i++] = (char)('0' + (u % 10u));
        u /= 10u;
    }
    while (i > 0) write(1, &b[--i], 1);
}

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

static uint16_t get_u16le(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t get_u32le(const uint8_t *p) {
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void ensure_store_dirs(void) {
    mkdir("/data/quickapp", 0755);
    mkdir("/data/quickapp/files", 0755);
    mkdir(STORE_ROOT, 0755);
}

static void ensure_inbox_dirs(void) {
    mkdir(CANOPUS_DIR, 0755);
    mkdir(INBOX_PATH, 0755);
}

static int file_exists(const char *path) {
    int fd = open(path, O_RDONLY, NULL);
    if (fd >= 0) {
        close(fd);
        return 1;
    }
    return 0;
}

static int is_safe_id(const char *s) {
    uint32_t n = c_strlen(s);
    if (n == 0 || n >= 32) return 0;
    for (uint32_t i = 0; i < n; i++) {
        char c = s[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return 0;
    }
    return 1;
}

static int is_safe_ver(const char *s) {
    uint32_t n = c_strlen(s);
    if (n == 0 || n >= 24) return 0;
    for (uint32_t i = 0; i < n; i++) {
        char c = s[i];
        int ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                 (c >= 'A' && c <= 'Z') || c == '.' || c == '-' || c == '_';
        if (!ok) return 0;
    }
    return 1;
}

static int is_safe_res_filename(const char *s) {
    uint32_t n = c_strlen(s);
    if (n < 1 || n >= 96) return 0;
    if (s[0] == '.' || s[0] == '-') return 0;
    for (uint32_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '/' || c == '\\') return 0;
        if (c == '.' && i + 1 < n && s[i + 1] == '.') return 0;
        int ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                 (c >= 'A' && c <= 'Z') || c == '.' || c == '-' || c == '_';
        if (!ok) return 0;
    }
    return 1;
}

static int has_disallowed_mass_suffix(const char *s) {
    uint32_t n = c_strlen(s);
    if (n >= 5u && c_streq(s + n - 5u, ".part")) return 1;
    if (n >= 4u && c_streq(s + n - 4u, ".tmp")) return 1;
    return 0;
}

static int is_safe_mass_filename(const char *s) {
    return is_safe_res_filename(s) && !has_disallowed_mass_suffix(s);
}

static int is_safe_filename(const char *s) {
    uint32_t n = c_strlen(s);
    if (n < 9 || n >= 96) return 0; /* at least "a.canopus" */
    if (s[0] == '.' || s[0] == '-') return 0;
    for (uint32_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '/' || c == '\\') return 0;
        if (c == '.' && i + 1 < n && s[i + 1] == '.') return 0;
        int ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                 (c >= 'A' && c <= 'Z') || c == '.' || c == '-' || c == '_';
        if (!ok) return 0;
    }
    const char *suf = ".canopus";
    for (uint32_t i = 0; i < 8; i++) {
        if (s[n - 8 + i] != suf[i]) return 0;
    }
    return 1;
}

static uint32_t append_str(char *dst, uint32_t pos, uint32_t cap, const char *s) {
    while (*s && pos + 1 < cap) {
        dst[pos++] = *s++;
    }
    dst[pos] = '\0';
    return pos;
}

static uint32_t append_int(char *dst, uint32_t pos, uint32_t cap, int v) {
    char tmp[16];
    int i = 0;
    uint32_t u;
    if (v < 0) {
        if (pos + 1 < cap) dst[pos++] = '-';
        u = (uint32_t)(-(v + 1)) + 1u;
    } else {
        u = (uint32_t)v;
    }
    if (u == 0) {
        if (pos + 1 < cap) dst[pos++] = '0';
        dst[pos] = '\0';
        return pos;
    }
    while (u > 0 && i < 15) {
        tmp[i++] = (char)('0' + (u % 10u));
        u /= 10u;
    }
    while (i > 0 && pos + 1 < cap) {
        dst[pos++] = tmp[--i];
    }
    dst[pos] = '\0';
    return pos;
}

static int find_installed_idx(const char *id) {
    for (int i = 0; i < MAX_TRACKED; i++) {
        if (g_installed[i].used && c_streq(g_installed[i].id, id)) {
            return i;
        }
    }
    return -1;
}

static void record_installed(const char *id, const char *ver) {
    if (!is_safe_id(id) || !is_safe_ver(ver)) return;
    int idx = find_installed_idx(id);
    if (idx >= 0) {
        c_strcpy_n(g_installed[idx].ver, sizeof(g_installed[idx].ver), ver);
        return;
    }
    for (int i = 0; i < MAX_TRACKED; i++) {
        if (!g_installed[i].used) {
            g_installed[i].used = 1;
            c_strcpy_n(g_installed[i].id, sizeof(g_installed[i].id), id);
            c_strcpy_n(g_installed[i].ver, sizeof(g_installed[i].ver), ver);
            return;
        }
    }
}

/* Supervisor commits a matching pair in one of three inbox generations.
 * .next/.upload are staging files and may remain after a failed INSTALL. */
static int module_exists_on_disk(const char *id) {
    static const char *const suffixes[][2] = {
        {".ko", ".cmi"}, {".ko.b", ".cmi.b"}, {".ko.c", ".cmi.c"},
    };
    char path[128];
    uint32_t p = append_str(path, 0, sizeof(path), INBOX_DIR);
    p = append_str(path, p, sizeof(path), id);
    for (uint32_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); i++) {
        append_str(path, p, sizeof(path), suffixes[i][0]);
        if (!file_exists(path)) continue;
        append_str(path, p, sizeof(path), suffixes[i][1]);
        if (file_exists(path)) return 1;
    }
    return 0;
}

static void save_installed_db(void) {
    uint32_t p = 0;
    const uint32_t cap = sizeof(g_db_buf);
    g_db_buf[0] = '\0';
    for (int i = 0; i < MAX_TRACKED; i++) {
        if (!g_installed[i].used) continue;
        p = append_str(g_db_buf, p, cap, g_installed[i].id);
        p = append_str(g_db_buf, p, cap, " ");
        p = append_str(g_db_buf, p, cap, g_installed[i].ver);
        p = append_str(g_db_buf, p, cap, "\n");
    }
    ensure_inbox_dirs();
    uint32_t mode = 0666u;
    int fd = open(INSTALLED_DB_PATH, O_WRONLY | O_CREAT | O_TRUNC, &mode);
    if (fd >= 0) {
        if (p > 0) write(fd, g_db_buf, p);
        close(fd);
    }
}

static void next_token(const char **cursor, char *out, uint32_t cap) {
    const char *p = *cursor;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    uint32_t i = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
        if (i + 1 < cap) out[i++] = *p;
        p++;
    }
    out[i] = '\0';
    *cursor = p;
}

/* Load persistent `<id> <ver>\n` database from /data/canopus/store_installed.db. */
static void load_installed_db(void) {
    int fd = open(INSTALLED_DB_PATH, O_RDONLY, NULL);
    if (fd < 0) return;
    int n = read(fd, g_db_buf, sizeof(g_db_buf) - 1);
    close(fd);
    if (n <= 0) return;
    g_db_buf[n] = '\0';

    const char *cur = g_db_buf;
    while (*cur) {
        char id[32];
        char ver[24];
        next_token(&cur, id, sizeof(id));
        if (!id[0]) break;
        next_token(&cur, ver, sizeof(ver));
        if (!ver[0]) break;
        if (is_safe_id(id) && is_safe_ver(ver)) {
            record_installed(id, ver);
        }
    }
}

/* One-time migration: parse `"installed":{"id":"ver",...}` from existing store_status.json. */
static void migrate_from_status_json(void) {
    int fd = open(STATUS_PATH, O_RDONLY, NULL);
    if (fd < 0) return;
    int n = read(fd, g_json_buf, sizeof(g_json_buf) - 1);
    close(fd);
    if (n <= 0) return;
    g_json_buf[n] = '\0';

    const char *needle = "\"installed\":{";
    uint32_t nlen = c_strlen(needle);
    const char *p = g_json_buf;
    const char *found = NULL;
    while (*p) {
        uint32_t i = 0;
        while (i < nlen && p[i] == needle[i]) i++;
        if (i == nlen) {
            found = p + nlen;
            break;
        }
        p++;
    }
    if (!found) return;

    p = found;
    while (*p && *p != '}') {
        while (*p && *p != '"' && *p != '}') p++;
        if (*p != '"') break;
        p++;
        char id[32];
        uint32_t ii = 0;
        while (*p && *p != '"') {
            if (ii + 1 < sizeof(id)) id[ii++] = *p;
            p++;
        }
        id[ii] = '\0';
        if (*p == '"') p++;
        while (*p && *p != '"' && *p != '}') p++;
        if (*p != '"') break;
        p++;
        char ver[24];
        uint32_t vi = 0;
        while (*p && *p != '"') {
            if (vi + 1 < sizeof(ver)) ver[vi++] = *p;
            p++;
        }
        ver[vi] = '\0';
        if (*p == '"') p++;
        if (is_safe_id(id) && is_safe_ver(ver) && find_installed_idx(id) < 0) {
            record_installed(id, ver);
        }
    }
}

/* Remove tracked entries that are no longer present in /data/canopus/. */
static int prune_missing_installed(void) {
    int changed = 0;
    for (int i = 0; i < MAX_TRACKED; i++) {
        if (!g_installed[i].used) continue;
        if (!module_exists_on_disk(g_installed[i].id)) {
            g_installed[i].used = 0;
            changed = 1;
        }
    }
    return changed;
}

static int is_safe_fw_token(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
}

static void refresh_fw_version(void) {
    if (g_fw_ver_loaded) return;
    g_fw_ver_loaded = 1;
    g_fw_tag[0] = '\0';
    g_fw_variant[0] = '\0';
    g_fw_rom_rev[0] = '\0';

    int fd = open(FW_VERSION_PATH, O_RDONLY, NULL);
    if (fd >= 0) {
        char buf[256];
        int n = read(fd, buf, sizeof(buf) - 1u);
        close(fd);
        if (n > 0) {
            buf[n] = '\0';
            int pos = 0;
            while (pos < n) {
                int start = pos;
                while (pos < n && buf[pos] != '\n' && buf[pos] != '\r') pos++;
                int end = pos;
                while (pos < n && (buf[pos] == '\n' || buf[pos] == '\r')) pos++;
                if (end - start > 4 && buf[start] == 't' && buf[start + 1] == 'a' &&
                    buf[start + 2] == 'g' && buf[start + 3] == '=') {
                    uint32_t o = 0;
                    for (int i = start + 4; i < end && o + 1 < sizeof(g_fw_tag); i++) {
                        if (!is_safe_fw_token(buf[i])) break;
                        g_fw_tag[o++] = buf[i];
                    }
                    g_fw_tag[o] = '\0';
                } else if (end - start > 8 && buf[start] == 'v' && buf[start + 1] == 'a' &&
                           buf[start + 2] == 'r' && buf[start + 3] == 'i' &&
                           buf[start + 4] == 'a' && buf[start + 5] == 'n' &&
                           buf[start + 6] == 't' && buf[start + 7] == '=') {
                    uint32_t o = 0;
                    for (int i = start + 8; i < end && o + 1 < sizeof(g_fw_variant); i++) {
                        if (!is_safe_fw_token(buf[i])) break;
                        g_fw_variant[o++] = buf[i];
                    }
                    g_fw_variant[o] = '\0';
                }
            }
        }
    }

    fd = open(FW_ROM_REV_PATH, O_RDONLY, NULL);
    if (fd >= 0) {
        char rbuf[32];
        int n = read(fd, rbuf, sizeof(rbuf) - 1u);
        close(fd);
        if (n > 0) {
            uint32_t o = 0;
            for (int i = 0; i < n && o < 8u && o + 1 < sizeof(g_fw_rom_rev); i++) {
                if (!is_safe_fw_token(rbuf[i])) break;
                g_fw_rom_rev[o++] = rbuf[i];
            }
            g_fw_rom_rev[o] = '\0';
        }
    }
}

static void write_status_json_ext(const char *last_id, const char *last_ver,
                                  int last_ok, int last_rc, const char *last_msg,
                                  int reboot_required) {
    refresh_fw_version();
    int ota_staged = file_exists(OTA_ZIP_PATH);
    uint32_t p = 0;
    const uint32_t cap = sizeof(g_json_buf);
    p = append_str(g_json_buf, p, cap, "{\"bridge\":\"online\",\"fw_tag\":\"");
    p = append_str(g_json_buf, p, cap, g_fw_tag);
    p = append_str(g_json_buf, p, cap, "\",\"fw_variant\":\"");
    p = append_str(g_json_buf, p, cap, g_fw_variant);
    p = append_str(g_json_buf, p, cap, "\",\"fw_rom_rev\":\"");
    p = append_str(g_json_buf, p, cap, g_fw_rom_rev);
    p = append_str(g_json_buf, p, cap, "\",\"ota_staged\":");
    p = append_str(g_json_buf, p, cap, ota_staged ? "true" : "false");
    p = append_str(g_json_buf, p, cap, ",\"last_id\":\"");
    p = append_str(g_json_buf, p, cap, last_id ? last_id : "");
    p = append_str(g_json_buf, p, cap, "\",\"last_ver\":\"");
    p = append_str(g_json_buf, p, cap, last_ver ? last_ver : "");
    p = append_str(g_json_buf, p, cap, "\",\"last_ok\":");
    p = append_str(g_json_buf, p, cap, last_ok ? "true" : "false");
    p = append_str(g_json_buf, p, cap, ",\"last_rc\":");
    p = append_int(g_json_buf, p, cap, last_rc);
    p = append_str(g_json_buf, p, cap, ",\"reboot_required\":");
    p = append_str(g_json_buf, p, cap, reboot_required ? "true" : "false");
    p = append_str(g_json_buf, p, cap, ",\"last_msg\":\"");
    p = append_str(g_json_buf, p, cap, last_msg ? last_msg : "");
    p = append_str(g_json_buf, p, cap, "\",\"installed\":{");

    int first = 1;
    for (int i = 0; i < MAX_TRACKED; i++) {
        if (!g_installed[i].used) continue;
        if (!first) p = append_str(g_json_buf, p, cap, ",");
        first = 0;
        p = append_str(g_json_buf, p, cap, "\"");
        p = append_str(g_json_buf, p, cap, g_installed[i].id);
        p = append_str(g_json_buf, p, cap, "\":\"");
        p = append_str(g_json_buf, p, cap, g_installed[i].ver);
        p = append_str(g_json_buf, p, cap, "\"");
    }
    p = append_str(g_json_buf, p, cap, "}}\n");

    uint32_t mode = 0666u;
    int fd = open(STATUS_PATH, O_WRONLY | O_CREAT | O_TRUNC, &mode);
    if (fd < 0) {
        ensure_store_dirs();
        fd = open(STATUS_PATH, O_WRONLY | O_CREAT | O_TRUNC, &mode);
    }
    if (fd >= 0) {
        write(fd, g_json_buf, p);
        close(fd);
    }
}

static void write_status_json(const char *last_id, const char *last_ver,
                              int last_ok, int last_rc, const char *last_msg) {
    write_status_json_ext(last_id, last_ver, last_ok, last_rc, last_msg,
                          last_ok && last_rc == (int)RESULT_REBOOT_REQUIRED);
}

static int read_exact(int fd, uint8_t *buf, uint32_t len) {
    uint32_t off = 0;
    while (off < len) {
        int r = read(fd, buf + off, len - off);
        if (r <= 0) return (off == 0 && r == 0) ? 0 : -1;
        off += (uint32_t)r;
    }
    return (int)off;
}

static int skip_bytes(int fd, uint32_t len) {
    while (len > 0u) {
        uint32_t chunk = len > COPY_BUF_SIZE ? COPY_BUF_SIZE : len;
        if (read_exact(fd, g_copy_buf, chunk) != (int)chunk) return -1;
        len -= chunk;
    }
    return 0;
}

static int copy_exact_to_file(int sfd, const char *dst, uint32_t len) {
    uint32_t mode = 0666u;
    int dfd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, &mode);
    if (dfd < 0) return -11;
    uint32_t rem = len;
    while (rem > 0u) {
        uint32_t chunk = rem > COPY_BUF_SIZE ? COPY_BUF_SIZE : rem;
        if (read_exact(sfd, g_copy_buf, chunk) != (int)chunk) {
            close(dfd);
            return -12;
        }
        uint32_t off = 0;
        while (off < chunk) {
            int w = write(dfd, g_copy_buf + off, chunk - off);
            if (w <= 0) {
                close(dfd);
                return -13;
            }
            off += (uint32_t)w;
        }
        rem -= chunk;
    }
    close(dfd);
    return 0;
}

static int parse_tar_octal(const uint8_t *p, uint32_t len, uint32_t *out) {
    uint32_t v = 0;
    uint32_t i = 0;
    while (i < len && (p[i] == ' ' || p[i] == 0u)) i++;
    while (i < len && p[i] >= '0' && p[i] <= '7') {
        v = (v << 3) | (uint32_t)(p[i] - '0');
        i++;
    }
    *out = v;
    return 0;
}

static int tar_is_zero_block(const uint8_t *b) {
    for (uint32_t i = 0; i < 512u; i++) {
        if (b[i] != 0u) return 0;
    }
    return 1;
}

static int c_starts_with(const char *s, const char *prefix) {
    uint32_t i = 0;
    while (prefix[i] != '\0') {
        if (s[i] != prefix[i]) return 0;
        i++;
    }
    return 1;
}

static const char *match_tar_resource_name(const char *name) {
    const char *base = NULL;
    if (c_starts_with(name, TAR_RES_COMMON_PREFIX)) {
        base = name + c_strlen(TAR_RES_COMMON_PREFIX);
    } else if (c_starts_with(name, TAR_RES_TARGET_PREFIX)) {
        base = name + c_strlen(TAR_RES_TARGET_PREFIX);
    } else {
        return NULL;
    }
    if (!base[0] || !is_safe_res_filename(base)) return NULL;
    return base;
}

/* Extract target module.elf -> <ko_dst>, target .cmi -> <cmi_dst>, and any
 * resources/{common,<target>}/<file> -> /data/canopus/m.<id>/<file>. */
static int extract_canopus_pkg(const char *pkg_path,
                               const char *id,
                               const char *ko_dst,
                               const char *cmi_dst) {
    int sfd = open(pkg_path, O_RDONLY, NULL);
    if (sfd < 0) return -10;

    int got_ko = 0;
    int got_cmi = 0;
    int made_res_dir = 0;
    int err = 0;
    char res_dir[96];
    char res_dst[192];
    char res_list[1024];
    uint32_t res_list_len = 0u;
    res_list[0] = '\0';
    {
        uint32_t rp = 0;
        rp = append_str(res_dir, rp, sizeof(res_dir), CANOPUS_DIR "/m.");
        append_str(res_dir, rp, sizeof(res_dir), id);
    }

    for (;;) {
        int r = read_exact(sfd, g_tar_hdr, 512u);
        if (r == 0) break;
        if (r < 0) {
            err = -12;
            break;
        }
        if (tar_is_zero_block(g_tar_hdr)) break;

        uint32_t fsize = 0;
        parse_tar_octal(g_tar_hdr + 124, 12u, &fsize);
        uint32_t pad = (512u - (fsize & 511u)) & 511u;
        uint8_t tf = g_tar_hdr[156];

        char full_name[260];
        uint32_t np = 0;
        if (g_tar_hdr[345] != 0u) {
            for (uint32_t i = 0; i < 155u && g_tar_hdr[345 + i] != 0u; i++) {
                if (np + 1u < sizeof(full_name)) full_name[np++] = (char)g_tar_hdr[345 + i];
            }
            if (np > 0u && full_name[np - 1u] != '/' && np + 1u < sizeof(full_name)) {
                full_name[np++] = '/';
            }
        }
        for (uint32_t i = 0; i < 100u && g_tar_hdr[i] != 0u; i++) {
            if (np + 1u < sizeof(full_name)) full_name[np++] = (char)g_tar_hdr[i];
        }
        full_name[np] = '\0';

        const char *name = full_name;
        if (name[0] == '.' && name[1] == '/') name += 2;

        const char *out_path = NULL;
        const char *res_base = NULL;
        if ((tf == '0' || tf == 0u) && fsize > 0u) {
            if (c_streq(name, TAR_ELF_PATH)) {
                out_path = ko_dst;
            } else if (c_streq(name, TAR_CMI_PATH)) {
                out_path = cmi_dst;
            } else {
                res_base = match_tar_resource_name(name);
                if (res_base != NULL) {
                    if (!made_res_dir) {
                        (void)mkdir(res_dir, 0755);
                        made_res_dir = 1;
                    }
                    uint32_t dp = 0;
                    dp = append_str(res_dst, dp, sizeof(res_dst), res_dir);
                    dp = append_str(res_dst, dp, sizeof(res_dst), "/");
                    append_str(res_dst, dp, sizeof(res_dst), res_base);
                    out_path = res_dst;
                }
            }
        }

        if (out_path) {
            int cr = copy_exact_to_file(sfd, out_path, fsize);
            if (cr < 0) {
                err = cr;
                break;
            }
            if (out_path == ko_dst) got_ko = 1;
            if (out_path == cmi_dst) got_cmi = 1;
            if (res_base != NULL) {
                res_list_len = append_str(res_list, res_list_len, sizeof(res_list), res_base);
                res_list_len = append_str(res_list, res_list_len, sizeof(res_list), "\n");
            }
            if (pad > 0u && skip_bytes(sfd, pad) < 0) {
                err = -12;
                break;
            }
        } else {
            if (skip_bytes(sfd, fsize + pad) < 0) {
                err = -12;
                break;
            }
        }

        /* Continue scanning full tar so resources/ entries after elf/cmi are also extracted. */
    }

    close(sfd);
    if (made_res_dir && res_list_len > 0u) {
        char manifest_path[128];
        uint32_t mp = 0;
        mp = append_str(manifest_path, mp, sizeof(manifest_path), res_dir);
        append_str(manifest_path, mp, sizeof(manifest_path), "/.store_files");
        uint32_t mode = 0666u;
        int mfd = open(manifest_path, O_WRONLY | O_CREAT | O_TRUNC, &mode);
        if (mfd >= 0) {
            write(mfd, res_list, res_list_len);
            close(mfd);
        }
    }
    if (err < 0) {
        unlink(ko_dst);
        unlink(cmi_dst);
        return err;
    }
    if (!got_ko || !got_cmi) {
        unlink(ko_dst);
        unlink(cmi_dst);
        return -15;
    }
    return 0;
}

static void skip_json_ws(const char **p) {
    while (**p == ' ' || **p == '\t' || **p == '\r' || **p == '\n') (*p)++;
}

static int read_json_string(const char **p, char *out, uint32_t cap) {
    if (**p != '"') return -1;
    (*p)++;
    uint32_t i = 0;
    while (**p != '\0' && **p != '"') {
        char c = **p;
        if (c == '\\') {
            (*p)++;
            if (**p == '\0') return -1;
            c = **p;
        }
        if (out && cap > 0u) {
            if (i + 1u >= cap) return -1;
            out[i++] = c;
        }
        (*p)++;
    }
    if (**p != '"') return -1;
    (*p)++;
    if (out && cap > 0u) out[i] = '\0';
    return 0;
}

static int parse_mass_manifest_json(const char *json,
                                    char *out_id, uint32_t id_cap,
                                    char *out_ver, uint32_t ver_cap) {
    const char *p = json;
    int brace_depth = 0;
    int bracket_depth = 0;
    int has_schema = 0;
    uint32_t schema = 0u;
    int has_id = 0;
    int has_ver = 0;
    int has_dest_subdir = 0;
    char dest_subdir[40];

    out_id[0] = '\0';
    out_ver[0] = '\0';
    dest_subdir[0] = '\0';

    while (*p != '\0') {
        if (*p == '{') {
            brace_depth++;
            p++;
        } else if (*p == '}') {
            brace_depth--;
            if (brace_depth < 0) return -1;
            p++;
        } else if (*p == '[') {
            bracket_depth++;
            p++;
        } else if (*p == ']') {
            bracket_depth--;
            if (bracket_depth < 0) return -1;
            p++;
        } else if (*p == '"') {
            if (brace_depth == 1 && bracket_depth == 0) {
                char key[32];
                if (read_json_string(&p, key, sizeof(key)) < 0) return -1;
                skip_json_ws(&p);
                if (*p != ':') return -1;
                p++;
                skip_json_ws(&p);
                if (c_streq(key, "schema")) {
                    if (*p < '0' || *p > '9') return -1;
                    uint32_t v = 0u;
                    while (*p >= '0' && *p <= '9') {
                        uint32_t d = (uint32_t)(*p - '0');
                        if (v > (0xffffffffu - d) / 10u) return -1;
                        v = v * 10u + d;
                        p++;
                    }
                    schema = v;
                    has_schema = 1;
                } else if (c_streq(key, "module_id")) {
                    if (read_json_string(&p, out_id, id_cap) < 0) return -1;
                    has_id = 1;
                } else if (c_streq(key, "version")) {
                    if (read_json_string(&p, out_ver, ver_cap) < 0) return -1;
                    has_ver = 1;
                } else if (c_streq(key, "dest_subdir")) {
                    if (read_json_string(&p, dest_subdir, sizeof(dest_subdir)) < 0) return -1;
                    has_dest_subdir = 1;
                } else if (*p == '"') {
                    if (read_json_string(&p, NULL, 0u) < 0) return -1;
                }
            } else {
                if (read_json_string(&p, NULL, 0u) < 0) return -1;
            }
        } else {
            p++;
        }
    }

    if (brace_depth != 0 || bracket_depth != 0) return -1;
    if (!has_schema || schema != MASS_MANIFEST_SCHEMA) return -1;
    if (!has_id || !is_safe_id(out_id)) return -1;
    if (!has_ver || !is_safe_ver(out_ver)) return -1;
    if (has_dest_subdir) {
        char expected[40];
        uint32_t ep = append_str(expected, 0u, sizeof(expected), "m.");
        append_str(expected, ep, sizeof(expected), out_id);
        if (!c_streq(dest_subdir, expected)) return -1;
    }
    return 0;
}

static void tar_extract_name(const uint8_t *hdr, char *full_name, uint32_t cap) {
    uint32_t np = 0u;
    if (hdr[345] != 0u) {
        for (uint32_t i = 0u; i < 155u && hdr[345 + i] != 0u; i++) {
            if (np + 1u < cap) full_name[np++] = (char)hdr[345 + i];
        }
        if (np > 0u && full_name[np - 1u] != '/' && np + 1u < cap) {
            full_name[np++] = '/';
        }
    }
    for (uint32_t i = 0u; i < 100u && hdr[i] != 0u; i++) {
        if (np + 1u < cap) full_name[np++] = (char)hdr[i];
    }
    full_name[np] = '\0';
}

static int is_safe_raw_tar_path(const char *raw) {
    if (!raw || raw[0] == '\0') return 0;
    if (raw[0] == '/' || raw[0] == '\\') return 0;
    if (raw[0] != '\0' && raw[1] == ':') return 0;
    const char *p = raw;
    if (p[0] == '.' && p[1] == '/') p += 2;
    const char *seg = p;
    for (;;) {
        if (*p == '/' || *p == '\\' || *p == '\0') {
            if (*p == '\\') return 0;
            uint32_t slen = (uint32_t)(p - seg);
            if (slen == 2u && seg[0] == '.' && seg[1] == '.') return 0;
            if (*p == '\0') break;
            seg = p + 1;
        }
        p++;
    }
    return 1;
}

static int copy_file_to_file(const char *src, const char *dst) {
    int sfd = open(src, O_RDONLY, NULL);
    if (sfd < 0) return -31;
    uint32_t mode = 0666u;
    int dfd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, &mode);
    if (dfd < 0) {
        close(sfd);
        return -32;
    }
    int err = 0;
    for (;;) {
        int r = read(sfd, g_copy_buf, COPY_BUF_SIZE);
        if (r == 0) break;
        if (r < 0) {
            err = -33;
            break;
        }
        uint32_t off = 0u;
        uint32_t chunk = (uint32_t)r;
        while (off < chunk) {
            int w = write(dfd, g_copy_buf + off, chunk - off);
            if (w <= 0) {
                err = -34;
                break;
            }
            off += (uint32_t)w;
        }
        if (err < 0) break;
    }
    close(dfd);
    close(sfd);
    if (err < 0) (void)unlink(dst);
    return err;
}

/* Validate and extract a MASS USTAR tar bundle from /data/mass/<bundle> into
 * /data/canopus/m.<id>/ (two-pass: full validation before any file write). */
static int extract_mass_bundle(const char *bundle_path,
                               char *out_id, uint32_t id_cap,
                               char *out_ver, uint32_t ver_cap) {
    int sfd = open(bundle_path, O_RDONLY, NULL);
    if (sfd < 0) return -10;

    int got_manifest = 0;
    int got_elf = 0;
    int got_cmi = 0;
    uint32_t total_payload = 0u;
    char prefix[40];
    prefix[0] = '\0';
    int err = 0;

    /* Pass 1: validate manifest.json and every tar entry before writing to flash. */
    for (;;) {
        int r = read_exact(sfd, g_tar_hdr, 512u);
        if (r == 0) break;
        if (r < 0) {
            err = -12;
            break;
        }
        if (tar_is_zero_block(g_tar_hdr)) break;

        uint32_t fsize = 0u;
        parse_tar_octal(g_tar_hdr + 124, 12u, &fsize);
        uint32_t pad = (512u - (fsize & 511u)) & 511u;
        uint8_t tf = g_tar_hdr[156];

        char full_name[260];
        tar_extract_name(g_tar_hdr, full_name, sizeof(full_name));
        if (!is_safe_raw_tar_path(full_name)) {
            err = -16;
            break;
        }

        const char *name = full_name;
        if (name[0] == '.' && name[1] == '/') name += 2;

        if (tf == '5') {
            /* Allow only module directory entries matching m.<id> or m.<id>/ */
            if (!got_manifest) {
                err = -17;
                break;
            }
            uint32_t plen = c_strlen(prefix);
            if (!(c_streq(name, prefix) ||
                  (c_strlen(name) + 1u == plen && c_starts_with(prefix, name)))) {
                err = -16;
                break;
            }
            if (skip_bytes(sfd, fsize + pad) < 0) {
                err = -12;
                break;
            }
            continue;
        }

        if (tf != '0' && tf != 0u) {
            /* Reject symlinks, hardlinks, FIFOs, devices, etc. */
            err = -18;
            break;
        }

        if (c_streq(name, "manifest.json")) {
            if (got_manifest || fsize == 0u || fsize >= MASS_MAX_MANIFEST_BYTES) {
                err = -17;
                break;
            }
            if (read_exact(sfd, (uint8_t *)g_mass_manifest, fsize) != (int)fsize) {
                err = -12;
                break;
            }
            g_mass_manifest[fsize] = '\0';
            if (pad > 0u && skip_bytes(sfd, pad) < 0) {
                err = -12;
                break;
            }
            if (parse_mass_manifest_json(g_mass_manifest, out_id, id_cap, out_ver, ver_cap) < 0) {
                err = -17;
                break;
            }
            uint32_t pp = append_str(prefix, 0u, sizeof(prefix), "m.");
            pp = append_str(prefix, pp, sizeof(prefix), out_id);
            append_str(prefix, pp, sizeof(prefix), "/");
            got_manifest = 1;
            continue;
        }

        if (c_streq(name, "SHA256SUMS")) {
            if (fsize > MASS_MAX_SHASUMS_BYTES) {
                err = -19;
                break;
            }
            if (skip_bytes(sfd, fsize + pad) < 0) {
                err = -12;
                break;
            }
            continue;
        }

        if (!got_manifest || !c_starts_with(name, prefix)) {
            err = -16;
            break;
        }

        const char *base = name + c_strlen(prefix);
        if (c_streq(base, ".store_files")) {
            if (fsize > 1024u) {
                err = -19;
                break;
            }
            if (skip_bytes(sfd, fsize + pad) < 0) {
                err = -12;
                break;
            }
            continue;
        }

        if (!is_safe_mass_filename(base)) {
            err = -16;
            break;
        }
        if (fsize == 0u || fsize > MASS_MAX_FILE_BYTES) {
            err = -19;
            break;
        }
        if (total_payload > MASS_MAX_TOTAL_BYTES - fsize) {
            err = -19;
            break;
        }
        total_payload += fsize;
        if (c_streq(base, "module.elf")) got_elf = 1;
        if (c_streq(base, TARGET_ID ".cmi")) got_cmi = 1;

        if (skip_bytes(sfd, fsize + pad) < 0) {
            err = -12;
            break;
        }
    }
    close(sfd);

    if (err < 0) return err;
    if (!got_manifest) return -17;
    if (!got_elf || !got_cmi) return -15;

    /* Pass 2: all entries validated; extract directly into /data/canopus/m.<id>/. */
    sfd = open(bundle_path, O_RDONLY, NULL);
    if (sfd < 0) return -10;

    char mod_dir[96];
    char dst_path[192];
    char store_files[1024];
    uint32_t sf_len = 0u;
    store_files[0] = '\0';
    {
        uint32_t dp = append_str(mod_dir, 0u, sizeof(mod_dir), CANOPUS_DIR "/m.");
        append_str(mod_dir, dp, sizeof(mod_dir), out_id);
    }
    (void)mkdir(CANOPUS_DIR, 0755);
    (void)mkdir(mod_dir, 0755);

    for (;;) {
        int r = read_exact(sfd, g_tar_hdr, 512u);
        if (r == 0) break;
        if (r < 0) {
            err = -12;
            break;
        }
        if (tar_is_zero_block(g_tar_hdr)) break;

        uint32_t fsize = 0u;
        parse_tar_octal(g_tar_hdr + 124, 12u, &fsize);
        uint32_t pad = (512u - (fsize & 511u)) & 511u;
        uint8_t tf = g_tar_hdr[156];

        char full_name[260];
        tar_extract_name(g_tar_hdr, full_name, sizeof(full_name));
        const char *name = full_name;
        if (name[0] == '.' && name[1] == '/') name += 2;

        if ((tf == '0' || tf == 0u) && c_starts_with(name, prefix)) {
            const char *base = name + c_strlen(prefix);
            if (c_streq(base, ".store_files")) {
                if (skip_bytes(sfd, fsize + pad) < 0) {
                    err = -12;
                    break;
                }
                continue;
            }
            uint32_t dp = append_str(dst_path, 0u, sizeof(dst_path), mod_dir);
            dp = append_str(dst_path, dp, sizeof(dst_path), "/");
            append_str(dst_path, dp, sizeof(dst_path), base);
            int cr = copy_exact_to_file(sfd, dst_path, fsize);
            if (cr < 0) {
                err = cr;
                break;
            }
            if (pad > 0u && skip_bytes(sfd, pad) < 0) {
                err = -12;
                break;
            }
            sf_len = append_str(store_files, sf_len, sizeof(store_files), base);
            sf_len = append_str(store_files, sf_len, sizeof(store_files), "\n");
        } else {
            if (skip_bytes(sfd, fsize + pad) < 0) {
                err = -12;
                break;
            }
        }
    }
    close(sfd);

    if (sf_len > 0u) {
        char manifest_path[128];
        uint32_t mp = append_str(manifest_path, 0u, sizeof(manifest_path), mod_dir);
        append_str(manifest_path, mp, sizeof(manifest_path), "/.store_files");
        uint32_t mode = 0666u;
        int mfd = open(manifest_path, O_WRONLY | O_CREAT | O_TRUNC, &mode);
        if (mfd >= 0) {
            write(mfd, store_files, sf_len);
            close(mfd);
        }
    }
    return err;
}

/* Send one CPC2 v2 request to /dev/canopus and return result code (5/8 = OK, <0 = error) */
static int send_cpc2_raw(uint32_t cmd, const void *payload, uint32_t plen) {
    if (plen > 128u) return -20;
    uint32_t total = CPC2_HEADER_SIZE + plen;
    uint32_t req_id = ++g_req_seq;

    put_u32le(g_req_buf + 0, CPC2_MAGIC);
    put_u16le(g_req_buf + 4, CPC2_HEADER_SIZE);
    put_u16le(g_req_buf + 6, CPC2_KIND_REQUEST);
    put_u16le(g_req_buf + 8, CPC2_ABI_MAJOR);
    put_u16le(g_req_buf + 10, 0u);
    put_u32le(g_req_buf + 12, total);
    put_u32le(g_req_buf + 16, cmd);
    put_u32le(g_req_buf + 20, req_id);
    put_u32le(g_req_buf + 24, 0u);
    put_u32le(g_req_buf + 28, 0u);
    put_u32le(g_req_buf + 32, plen);
    if (plen > 0 && payload) {
        const uint8_t *src = (const uint8_t *)payload;
        for (uint32_t i = 0; i < plen; i++) {
            g_req_buf[CPC2_HEADER_SIZE + i] = src[i];
        }
    }

    int dfd = open("/dev/canopus", O_RDWR, NULL);
    if (dfd < 0) return -21;

    int w = write(dfd, g_req_buf, total);
    /* Single read immediately after write; never loop-read /dev/canopus. */
    int r = (w == (int)total) ? read(dfd, g_resp_buf, sizeof(g_resp_buf)) : -1;
    close(dfd);

    if (w != (int)total) return -22;
    if (r < (int)CPC2_HEADER_SIZE ||
        get_u32le(g_resp_buf + 0) != CPC2_MAGIC ||
        get_u16le(g_resp_buf + 6) != CPC2_KIND_RESPONSE ||
        get_u32le(g_resp_buf + 20) != req_id) {
        return -23;
    }
    /* CPC2 v2 response header: +24 = flags, +28 = result_state, +32 = payload_size */
    return (int)get_u32le(g_resp_buf + 28);
}

static int send_cpc2_u32(uint32_t cmd, uint32_t val) {
    uint8_t b[4];
    put_u32le(b, val);
    return send_cpc2_raw(cmd, b, 4u);
}

static int is_cpc2_ok(int rc) {
    return rc == (int)RESULT_COMPLETED || rc == (int)RESULT_REBOOT_REQUIRED;
}

static void process_probe_cmd(const char *cur) {
    int changed = prune_missing_installed();
    char id[32];
    for (int i = 0; i < MAX_TRACKED; i++) {
        next_token(&cur, id, sizeof(id));
        if (!id[0]) break;
        if (!is_safe_id(id)) continue;
        int on_disk = module_exists_on_disk(id);
        int idx = find_installed_idx(id);
        if (on_disk && idx < 0) {
            record_installed(id, "installed");
            changed = 1;
        } else if (!on_disk && idx >= 0) {
            g_installed[idx].used = 0;
            changed = 1;
        }
    }
    if (changed) {
        save_installed_db();
    }
    write_status_json("", "", 1, 0, "probed");
}


/* REMOVE records a next-boot intent by itself. Never disable a working
 * module before the replacement has passed INSTALL, or assume a failed
 * removal succeeded. Keep pending removals visible until the next probe. */
static int cleanup_conflicting_modules(const char *installing_id) {
    static const char *const legacy[] = {"frosted_glass", "motion_vg", "notify_bridge"};
    int unified = c_streq(installing_id, "o65m_core");
    int result = RESULT_COMPLETED;
    for (uint32_t i = 0; i < sizeof(legacy) / sizeof(legacy[0]); i++) {
        if (!unified && !c_streq(installing_id, legacy[i])) continue;
        const char *old_id = unified ? legacy[i] : "o65m_core";
        if (!module_exists_on_disk(old_id)) continue;
        int rc = send_cpc2_raw(CMD_REMOVE, old_id, c_strlen(old_id));
        if (!is_cpc2_ok(rc)) return rc;
        if (rc == RESULT_REBOOT_REQUIRED) result = rc;
    }
    return result;
}

/* Remove tracked extracted files under /data/canopus/m.<id>/ and staged copy.
 * Uses only verified WAMR imports (open/read/close/unlink) rather than opendir/rmdir. */
static void remove_module_resources(const char *id) {
    if (!is_safe_id(id)) return;

    char res_dir[96];
    uint32_t rp = 0;
    rp = append_str(res_dir, rp, sizeof(res_dir), CANOPUS_DIR "/m.");
    append_str(res_dir, rp, sizeof(res_dir), id);

    char manifest_path[128];
    uint32_t mp = 0;
    mp = append_str(manifest_path, mp, sizeof(manifest_path), res_dir);
    append_str(manifest_path, mp, sizeof(manifest_path), "/.store_files");

    int mfd = open(manifest_path, O_RDONLY, NULL);
    if (mfd >= 0) {
        char buf[1024];
        int n = read(mfd, buf, sizeof(buf) - 1u);
        close(mfd);
        if (n > 0) {
            buf[n] = '\0';
            const char *cur = buf;
            char fname[96];
            char fpath[208];
            while (*cur) {
                next_token(&cur, fname, sizeof(fname));
                if (!fname[0]) break;
                if (!is_safe_res_filename(fname)) continue;
                uint32_t fp = 0;
                fp = append_str(fpath, fp, sizeof(fpath), res_dir);
                fp = append_str(fpath, fp, sizeof(fpath), "/");
                append_str(fpath, fp, sizeof(fpath), fname);
                (void)unlink(fpath);
            }
        }
        (void)unlink(manifest_path);
    }

    char stage_path[192];
    uint32_t sp = 0;
    sp = append_str(stage_path, sp, sizeof(stage_path), STAGE_DIR);
    sp = append_str(stage_path, sp, sizeof(stage_path), id);
    append_str(stage_path, sp, sizeof(stage_path), ".canopus");
    (void)unlink(stage_path);

    /* Attempt unlink on directory itself (no-op on POSIX, succeeds on some NuttX FS). */
    (void)unlink(res_dir);
}

static void process_disable_cmd(const char *cur) {
    char id[32];
    next_token(&cur, id, sizeof(id));
    if (!is_safe_id(id)) {
        log_str("store_bridge: invalid disable id\n");
        write_status_json_ext(id, "", 0, -1, "invalid_cmd", 0);
        return;
    }

    uint32_t id_len = c_strlen(id);
    int rc = send_cpc2_raw(CMD_DISABLE, id, id_len);
    log_str("store_bridge: DISABLE ");
    log_str(id);
    log_str(" rc=");
    log_int(rc);
    log_str("\n");

    if (!is_cpc2_ok(rc)) {
        write_status_json_ext(id, "", 0, rc, "cpc_disable_err", 0);
        return;
    }

    int reboot_req = (rc == (int)RESULT_REBOOT_REQUIRED);
    if (!reboot_req) {
        (void)send_cpc2_u32(CMD_NATIVE_STAGE, 2u);
    }
    write_status_json_ext(id, "", 1, rc,
                          reboot_req ? "disabled_reboot" : "disabled", reboot_req);
}

static void process_remove_cmd(const char *cur) {
    char id[32];
    next_token(&cur, id, sizeof(id));
    if (!is_safe_id(id)) {
        log_str("store_bridge: invalid remove id\n");
        write_status_json_ext(id, "", 0, -1, "invalid_cmd", 0);
        return;
    }

    uint32_t id_len = c_strlen(id);
    int rc = send_cpc2_raw(CMD_REMOVE, id, id_len);
    log_str("store_bridge: REMOVE ");
    log_str(id);
    log_str(" rc=");
    log_int(rc);
    log_str("\n");

    if (!is_cpc2_ok(rc)) {
        write_status_json_ext(id, "", 0, rc, "cpc_remove_err", 0);
        return;
    }

    remove_module_resources(id);

    int reboot_req = (rc == (int)RESULT_REBOOT_REQUIRED);
    if (!reboot_req) {
        int idx = find_installed_idx(id);
        if (idx >= 0) {
            g_installed[idx].used = 0;
            save_installed_db();
        }
        (void)send_cpc2_u32(CMD_NATIVE_STAGE, 2u);
    } else if (!module_exists_on_disk(id)) {
        int idx = find_installed_idx(id);
        if (idx >= 0) {
            g_installed[idx].used = 0;
            save_installed_db();
        }
    }

    write_status_json_ext(id, "", 1, rc,
                          reboot_req ? "removed_reboot" : "removed", reboot_req);
}

/* Shared CPC2 install completion flow for both `install` and `mass_install`. */
static void finish_install_cpc2(const char *id, const char *ver, const char *src_path) {
    /* 1. CMD_INSTALL: NUL-terminated module id token (matches <id>.cmi.next + <id>.ko.next) */
    uint32_t id_len = c_strlen(id);
    int install_rc = send_cpc2_raw(CMD_INSTALL, id, id_len + 1u);
    int rc = install_rc;
    log_str("store_bridge: INSTALL rc=");
    log_int(rc);
    log_str("\n");
    if (!is_cpc2_ok(rc)) {
        write_status_json(id, ver, 0, rc, "cpc_install_err");
        return;
    }

    int cleanup_rc = cleanup_conflicting_modules(id);
    if (!is_cpc2_ok(cleanup_rc)) {
        write_status_json(id, ver, 0, cleanup_rc, "conflict_remove_err");
        return;
    }

    /* 2. CMD_ENABLE: module id bytes */
    rc = send_cpc2_raw(CMD_ENABLE, id, id_len);
    log_str("store_bridge: ENABLE rc=");
    log_int(rc);
    log_str("\n");
    if (!is_cpc2_ok(rc)) {
        write_status_json(id, ver, 0, rc, "cpc_enable_err");
        return;
    }

    /* ENABLE sets boot intent. ACTIVATE can complete it now unless the
     * old code will stay resident until reboot (including pending removal). */
    if (install_rc == RESULT_REBOOT_REQUIRED || cleanup_rc == RESULT_REBOOT_REQUIRED) {
        rc = RESULT_REBOOT_REQUIRED;
    } else {
        rc = send_cpc2_raw(CMD_ACTIVATE, id, id_len);
        if (!is_cpc2_ok(rc)) {
            write_status_json(id, ver, 0, rc, "cpc_activate_err");
            return;
        }
    }
    if (rc == RESULT_COMPLETED) {
        (void)send_cpc2_u32(CMD_NATIVE_STAGE, 1u);
        (void)send_cpc2_u32(CMD_NATIVE_STAGE, 2u);
    }
    (void)prune_missing_installed();

    /* Free staged package/bundle */
    unlink(src_path);

    record_installed(id, ver);
    save_installed_db();
    write_status_json(id, ver, 1, rc,
                      rc == (int)RESULT_REBOOT_REQUIRED ? "installed_reboot" : "installed");
    log_str("store_bridge: installed ");
    log_str(id);
    log_str("\n");
}

static void process_mass_install_cmd(const char *cur) {
    char bundle_name[96];
    next_token(&cur, bundle_name, sizeof(bundle_name));
    if (!is_safe_mass_filename(bundle_name)) {
        log_str("store_bridge: invalid mass_install bundle name\n");
        write_status_json("", "", 0, -1, "invalid_cmd");
        return;
    }

    char bundle_path[192];
    uint32_t bp = append_str(bundle_path, 0u, sizeof(bundle_path), MASS_DIR_PREFIX);
    append_str(bundle_path, bp, sizeof(bundle_path), bundle_name);

    log_str("store_bridge: mass_install ");
    log_str(bundle_name);
    log_str("\n");

    ensure_inbox_dirs();
    char id[32];
    char ver[24];
    id[0] = '\0';
    ver[0] = '\0';
    int ext_rc = extract_mass_bundle(bundle_path, id, sizeof(id), ver, sizeof(ver));
    if (ext_rc < 0) {
        log_str("store_bridge: mass unpack failed rc=");
        log_int(ext_rc);
        log_str("\n");
        write_status_json(id, ver, 0, ext_rc, "mass_unpack_failed");
        return;
    }

    /* Stage module.elf and <target>.cmi into /data/canopus/inbox/ for CMD_INSTALL. */
    char src_ko[192];
    char src_cmi[192];
    char dst_ko[192];
    char dst_cmi[192];
    uint32_t p;

    p = append_str(src_ko, 0u, sizeof(src_ko), CANOPUS_DIR "/m.");
    p = append_str(src_ko, p, sizeof(src_ko), id);
    append_str(src_ko, p, sizeof(src_ko), "/module.elf");

    p = append_str(src_cmi, 0u, sizeof(src_cmi), CANOPUS_DIR "/m.");
    p = append_str(src_cmi, p, sizeof(src_cmi), id);
    append_str(src_cmi, p, sizeof(src_cmi), "/" TARGET_ID ".cmi");

    p = append_str(dst_ko, 0u, sizeof(dst_ko), INBOX_DIR);
    p = append_str(dst_ko, p, sizeof(dst_ko), id);
    append_str(dst_ko, p, sizeof(dst_ko), ".ko.next");

    p = append_str(dst_cmi, 0u, sizeof(dst_cmi), INBOX_DIR);
    p = append_str(dst_cmi, p, sizeof(dst_cmi), id);
    append_str(dst_cmi, p, sizeof(dst_cmi), ".cmi.next");

    int cp_rc = copy_file_to_file(src_ko, dst_ko);
    if (cp_rc == 0) {
        cp_rc = copy_file_to_file(src_cmi, dst_cmi);
    }
    if (cp_rc < 0) {
        (void)unlink(dst_ko);
        (void)unlink(dst_cmi);
        write_status_json(id, ver, 0, cp_rc, "mass_stage_failed");
        return;
    }

    finish_install_cpc2(id, ver, bundle_path);
}

/* --------------------------------------------------------------------------
 * Streaming FIPS 180-4 SHA-256 (constant 4 KB RAM, zero heap) for OTA staging
 * -------------------------------------------------------------------------- */
struct bridge_sha256_ctx {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t  data[64];
    uint32_t datalen;
};

static const uint32_t k_sha256_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static uint32_t sha_rotr(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32u - n));
}

static void bridge_sha256_transform(struct bridge_sha256_ctx *ctx, const uint8_t block[64]) {
    uint32_t m[64];
    for (uint32_t i = 0; i < 16u; i++) {
        m[i] = ((uint32_t)block[i * 4u] << 24) |
               ((uint32_t)block[i * 4u + 1u] << 16) |
               ((uint32_t)block[i * 4u + 2u] << 8) |
               ((uint32_t)block[i * 4u + 3u]);
    }
    for (uint32_t i = 16u; i < 64u; i++) {
        uint32_t s0 = sha_rotr(m[i - 15u], 7u) ^ sha_rotr(m[i - 15u], 18u) ^ (m[i - 15u] >> 3);
        uint32_t s1 = sha_rotr(m[i - 2u], 17u) ^ sha_rotr(m[i - 2u], 19u) ^ (m[i - 2u] >> 10);
        m[i] = m[i - 16u] + s0 + m[i - 7u] + s1;
    }

    uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
    uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];

    for (uint32_t i = 0; i < 64u; i++) {
        uint32_t S1 = sha_rotr(e, 6u) ^ sha_rotr(e, 11u) ^ sha_rotr(e, 25u);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + k_sha256_k[i] + m[i];
        uint32_t S0 = sha_rotr(a, 2u) ^ sha_rotr(a, 13u) ^ sha_rotr(a, 22u);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + maj;

        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }

    ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c; ctx->state[3] += d;
    ctx->state[4] += e; ctx->state[5] += f; ctx->state[6] += g; ctx->state[7] += h;
}

static void bridge_sha256_init(struct bridge_sha256_ctx *ctx) {
    ctx->datalen = 0u;
    ctx->bitlen = 0u;
    ctx->state[0] = 0x6a09e667u; ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u; ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu; ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu; ctx->state[7] = 0x5be0cd19u;
}

static void bridge_sha256_update(struct bridge_sha256_ctx *ctx, const uint8_t *data, uint32_t len) {
    uint32_t off = 0u;
    if (ctx->datalen > 0u) {
        while (off < len && ctx->datalen < 64u) {
            ctx->data[ctx->datalen++] = data[off++];
        }
        if (ctx->datalen == 64u) {
            bridge_sha256_transform(ctx, ctx->data);
            ctx->bitlen += 512u;
            ctx->datalen = 0u;
        }
    }
    /* Fast path: hash full 64-byte blocks directly without per-byte copy (faster under WAMR --interp) */
    while (off + 64u <= len) {
        bridge_sha256_transform(ctx, data + off);
        ctx->bitlen += 512u;
        off += 64u;
    }
    while (off < len) {
        ctx->data[ctx->datalen++] = data[off++];
    }
}

static void bridge_sha256_final_hex(struct bridge_sha256_ctx *ctx, char out_hex[65]) {
    static const char hex[] = "0123456789abcdef";
    uint32_t i = ctx->datalen;
    ctx->bitlen += (uint64_t)ctx->datalen * 8u;
    ctx->data[i++] = 0x80u;
    if (i > 56u) {
        while (i < 64u) ctx->data[i++] = 0u;
        bridge_sha256_transform(ctx, ctx->data);
        i = 0u;
    }
    while (i < 56u) ctx->data[i++] = 0u;
    for (int j = 7; j >= 0; j--) {
        ctx->data[56u + (uint32_t)(7 - j)] = (uint8_t)((ctx->bitlen >> (j * 8)) & 0xffu);
    }
    bridge_sha256_transform(ctx, ctx->data);
    for (uint32_t w = 0; w < 8u; w++) {
        uint32_t v = ctx->state[w];
        for (int b = 3; b >= 0; b--) {
            uint8_t byte = (uint8_t)((v >> (b * 8)) & 0xffu);
            uint32_t idx = (w * 4u + (uint32_t)(3 - b)) * 2u;
            out_hex[idx] = hex[byte >> 4];
            out_hex[idx + 1u] = hex[byte & 0x0fu];
        }
    }
    out_hex[64] = '\0';
}

static int is_valid_sha256_hex(const char *s, char out_lower[65]) {
    if (c_strlen(s) != 64u) return 0;
    for (uint32_t i = 0; i < 64u; i++) {
        char c = s[i];
        if (c >= 'A' && c <= 'F') c = (char)(c - 'A' + 'a');
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return 0;
        out_lower[i] = c;
    }
    out_lower[64] = '\0';
    return 1;
}

static int parse_u32_dec(const char *s, uint32_t *out) {
    uint32_t n = c_strlen(s);
    if (n == 0u || n > 10u) return 0;
    uint64_t val = 0u;
    for (uint32_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return 0;
        val = val * 10u + (uint64_t)(s[i] - '0');
        if (val > 0xffffffffu) return 0;
    }
    *out = (uint32_t)val;
    return 1;
}

static void clear_ota_recovery_markers(void) {
    unlink("/data/update_times");
    unlink("/data/sbl_ota_sh_times");
    unlink("/data/finish_ota_sh");
}

static void process_ota_clear_cmd(void) {
    unlink(OTA_ZIP_PATH);
    unlink(OTA_PART_PATH);
    unlink(STAGE_DIR "ota_stage.zip");
    clear_ota_recovery_markers();
    log_str("store_bridge: cleared staged OTA package\n");
    write_status_json_ext("fw_ota", "", 1, 0, "ota_cleared", 0);
}

static int is_safe_ota_filename(const char *s) {
    uint32_t n = c_strlen(s);
    if (n < 5u || n >= 96u) return 0; /* at least "a.zip" */
    if (s[0] == '.' || s[0] == '-') return 0;
    for (uint32_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '/' || c == '\\') return 0;
        if (c == '.' && i + 1 < n && s[i + 1] == '.') return 0;
        int ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                 (c >= 'A' && c <= 'Z') || c == '.' || c == '-' || c == '_';
        if (!ok) return 0;
    }
    return s[n - 4u] == '.' && s[n - 3u] == 'z' && s[n - 2u] == 'i' && s[n - 1u] == 'p';
}

static void process_ota_stage_cmd(const char *cur) {
    char req_id[24];
    char sha_in[72];
    char sha_expect[65];
    char size_tok[24];
    char filename[96];
    uint32_t expected_size = 0u;

    next_token(&cur, req_id, sizeof(req_id));
    next_token(&cur, sha_in, sizeof(sha_in));
    next_token(&cur, size_tok, sizeof(size_tok));
    next_token(&cur, filename, sizeof(filename));

    if (!is_safe_ver(req_id) ||
        !is_valid_sha256_hex(sha_in, sha_expect) ||
        !parse_u32_dec(size_tok, &expected_size) ||
        expected_size == 0u || expected_size > OTA_MAX_BYTES ||
        !is_safe_ota_filename(filename)) {
        log_str("store_bridge: invalid ota_stage command\n");
        write_status_json_ext("fw_ota", is_safe_ver(req_id) ? req_id : "", 0, -1, "ota_invalid_cmd", 0);
        return;
    }

    char src_path[192];
    uint32_t p = 0;
    p = append_str(src_path, p, sizeof(src_path), STAGE_DIR);
    append_str(src_path, p, sizeof(src_path), filename);

    /* Publish in-progress status immediately so QuickApp never mistakes stale status for this req */
    write_status_json_ext("fw_ota", req_id, 1, 0, "ota_verifying", 0);

    /* Pass 1: streaming ZIP magic + exact size + SHA-256 verification */
    int fd_in = open(src_path, O_RDONLY, NULL);
    if (fd_in < 0) {
        write_status_json_ext("fw_ota", req_id, 0, -2, "ota_open_failed", 0);
        return;
    }

    struct bridge_sha256_ctx sha;
    bridge_sha256_init(&sha);
    uint32_t total = 0u;
    uint32_t yield_bytes = 0u;
    uint8_t magic[4] = {0, 0, 0, 0};
    uint32_t magic_got = 0u;

    for (;;) {
        int r = read(fd_in, g_copy_buf, COPY_BUF_SIZE);
        if (r < 0) {
            close(fd_in);
            unlink(src_path);
            write_status_json_ext("fw_ota", req_id, 0, -3, "ota_read_failed", 0);
            return;
        }
        if (r == 0) break;
        uint32_t ur = (uint32_t)r;
        if (magic_got < 4u) {
            for (uint32_t i = 0; i < ur && magic_got < 4u; i++) {
                magic[magic_got++] = g_copy_buf[i];
            }
        }
        total += ur;
        if (total > OTA_MAX_BYTES) {
            close(fd_in);
            unlink(src_path);
            write_status_json_ext("fw_ota", req_id, 0, -4, "ota_too_large", 0);
            return;
        }
        bridge_sha256_update(&sha, g_copy_buf, ur);
        yield_bytes += ur;
        if (yield_bytes >= 65536u) {
            yield_bytes = 0u;
            usleep(2000u);
        }
    }
    close(fd_in);

    if (magic_got < 4u || magic[0] != 0x50u || magic[1] != 0x4bu ||
        magic[2] != 0x03u || magic[3] != 0x04u) {
        unlink(src_path);
        write_status_json_ext("fw_ota", req_id, 0, -5, "ota_bad_zip", 0);
        return;
    }
    if (total != expected_size) {
        unlink(src_path);
        write_status_json_ext("fw_ota", req_id, 0, -6, "ota_size_mismatch", 0);
        return;
    }

    char got_hex[65];
    bridge_sha256_final_hex(&sha, got_hex);
    if (!c_streq(got_hex, sha_expect)) {
        unlink(src_path);
        write_status_json_ext("fw_ota", req_id, 0, -7, "ota_sha_mismatch", 0);
        return;
    }

    /* Pass 2: atomic placement into /data/ota/ota.zip (zero half-written window) */
    mkdir(OTA_DIR, 0755);
    unlink(OTA_ZIP_PATH);
    unlink(OTA_PART_PATH);
    clear_ota_recovery_markers();

    /* Fast path: O(1) atomic rename on /data (zero double disk space, zero extra flash wear) */
    if (rename(src_path, OTA_ZIP_PATH) == 0) {
        log_str("store_bridge: atomically staged /data/ota/ota.zip\n");
        write_status_json_ext("fw_ota", req_id, 1, 0, "ota_staged_reboot", 1);
        return;
    }

    /* Fallback: stream into /data/ota/ota.zip.part -> fsync -> atomic rename */
    fd_in = open(src_path, O_RDONLY, NULL);
    uint32_t mode = 0644u;
    int fd_out = open(OTA_PART_PATH, O_WRONLY | O_CREAT | O_TRUNC, &mode);
    if (fd_in < 0 || fd_out < 0) {
        if (fd_in >= 0) close(fd_in);
        if (fd_out >= 0) close(fd_out);
        unlink(OTA_PART_PATH);
        write_status_json_ext("fw_ota", req_id, 0, -8, "ota_write_open_failed", 0);
        return;
    }

    uint32_t copied = 0u;
    uint32_t copy_yield = 0u;
    int copy_ok = 1;
    for (;;) {
        int r = read(fd_in, g_copy_buf, COPY_BUF_SIZE);
        if (r < 0) { copy_ok = 0; break; }
        if (r == 0) break;
        uint32_t off = 0u;
        while (off < (uint32_t)r) {
            int w = write(fd_out, g_copy_buf + off, (uint32_t)r - off);
            if (w <= 0) { copy_ok = 0; break; }
            off += (uint32_t)w;
        }
        if (!copy_ok) break;
        copied += (uint32_t)r;
        copy_yield += (uint32_t)r;
        if (copy_yield >= 65536u) {
            copy_yield = 0u;
            usleep(2000u);
        }
    }
    if (copy_ok && copied == expected_size) {
        (void)fsync(fd_out);
    }
    close(fd_in);
    close(fd_out);

    if (!copy_ok || copied != expected_size || rename(OTA_PART_PATH, OTA_ZIP_PATH) != 0) {
        unlink(OTA_PART_PATH);
        unlink(OTA_ZIP_PATH);
        write_status_json_ext("fw_ota", req_id, 0, -9, "ota_write_failed", 0);
        return;
    }

    unlink(src_path);
    log_str("store_bridge: verified & atomically staged /data/ota/ota.zip\n");
    write_status_json_ext("fw_ota", req_id, 1, 0, "ota_staged_reboot", 1);
}

static void process_install_cmd(void) {
    int fd = open(CMD_PATH, O_RDONLY, NULL);
    if (fd < 0) return;

    char line[512];
    int n = read(fd, line, sizeof(line) - 1);
    close(fd);
    unlink(CMD_PATH);

    if (n <= 0) return;
    line[n] = '\0';

    char action[16];
    const char *cur = line;
    next_token(&cur, action, sizeof(action));

    if (c_streq(action, "probe")) {
        process_probe_cmd(cur);
        return;
    }
    if (c_streq(action, "disable")) {
        process_disable_cmd(cur);
        return;
    }
    if (c_streq(action, "remove")) {
        process_remove_cmd(cur);
        return;
    }
    if (c_streq(action, "mass_install")) {
        process_mass_install_cmd(cur);
        return;
    }
    if (c_streq(action, "ota_stage")) {
        process_ota_stage_cmd(cur);
        return;
    }
    if (c_streq(action, "ota_clear")) {
        process_ota_clear_cmd();
        return;
    }

    char id[32];
    char ver[24];
    char sha[72];
    char filename[96];

    next_token(&cur, id, sizeof(id));
    next_token(&cur, ver, sizeof(ver));
    next_token(&cur, sha, sizeof(sha));
    next_token(&cur, filename, sizeof(filename));

    if (!c_streq(action, "install") || !is_safe_id(id) ||
        !is_safe_ver(ver) || !is_safe_filename(filename)) {
        log_str("store_bridge: invalid install_cmd\n");
        write_status_json(id, ver, 0, -1, "invalid_cmd");
        return;
    }

    char src_path[192];
    char ko_path[192];
    char cmi_path[192];
    uint32_t p = 0;
    p = append_str(src_path, p, sizeof(src_path), STAGE_DIR);
    p = append_str(src_path, p, sizeof(src_path), id);
    append_str(src_path, p, sizeof(src_path), ".canopus");

    p = 0;
    p = append_str(ko_path, p, sizeof(ko_path), INBOX_DIR);
    p = append_str(ko_path, p, sizeof(ko_path), id);
    append_str(ko_path, p, sizeof(ko_path), ".ko.next");

    p = 0;
    p = append_str(cmi_path, p, sizeof(cmi_path), INBOX_DIR);
    p = append_str(cmi_path, p, sizeof(cmi_path), id);
    append_str(cmi_path, p, sizeof(cmi_path), ".cmi.next");

    log_str("store_bridge: unpacking ");
    log_str(filename);
    log_str("\n");

    ensure_inbox_dirs();
    int ext_rc = extract_canopus_pkg(src_path, id, ko_path, cmi_path);
    if (ext_rc < 0) {
        log_str("store_bridge: unpack failed rc=");
        log_int(ext_rc);
        log_str("\n");
        write_status_json(id, ver, 0, ext_rc, "unpack_failed");
        return;
    }

    finish_install_cpc2(id, ver, src_path);
}

static void drain_screen_ev(int fd, int *screen_on) {
    struct screen_ev_s ev;
    for (int i = 0; i < 8; i++) {
        int r = read(fd, &ev, sizeof(ev));
        if (r == (int)sizeof(ev)) {
            *screen_on = (ev.val != 0u) ? 1 : 0;
        } else {
            break;
        }
    }
}

int main(void) {
    if (file_exists(KILL_STORE) || file_exists(KILL_CANOPUS)) {
        log_str("store_bridge: disabled by kill-switch\n");
        return 0;
    }

    ensure_store_dirs();
    ensure_inbox_dirs();
    load_installed_db();
    migrate_from_status_json();
    (void)prune_missing_installed();
    save_installed_db();
    log_str("store_bridge: v1.2.0 ready (persistent DB + probe + disable/remove)\n");
    write_status_json("", "", 1, 0, "ready");

    int fd_screen = open(SCREEN_TOPIC, O_RDONLY | O_NONBLOCK, NULL);
    int screen_on = 1;
    if (fd_screen >= 0) {
        drain_screen_ev(fd_screen, &screen_on);
    }

    for (;;) {
        if (file_exists(KILL_STORE) || file_exists(KILL_CANOPUS)) {
            log_str("store_bridge: kill-switch detected, exiting\n");
            break;
        }

        if (screen_on) {
            process_install_cmd();
        }

        if (fd_screen >= 0) {
            struct nuttx_pollfd pfd;
            pfd.fd = fd_screen;
            pfd.events = NUTTX_POLLIN;
            pfd.revents = 0u;
            pfd.arg = 0u;
            pfd.cb = 0u;
            pfd.priv = 0u;
            /* Screen OFF: infinite sleep (0 wakeups). Screen ON: check cmd every 1 s. */
            int timeout_ms = screen_on ? 1000 : -1;
            int rc = poll(&pfd, 1u, timeout_ms);
            if (rc > 0) {
                drain_screen_ev(fd_screen, &screen_on);
            } else if (rc < 0) {
                usleep(1000000u);
            }
        } else {
            usleep(2000000u);
        }
    }

    if (fd_screen >= 0) close(fd_screen);
    return 0;
}
