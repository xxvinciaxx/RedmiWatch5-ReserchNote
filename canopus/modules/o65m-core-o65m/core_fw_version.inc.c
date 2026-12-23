/*
 * core_fw_version.inc.c — Zero-Polling Read-Only Firmware Release Version Tracker
 * Target: REDMI Watch 5 eSIM (o65m, FW 3.110.078)
 *
 * Reads `/quickapp/.fw_version` (written at pack/OTA time by o65m-pack and
 * scripts/release_ota.py) on demand when the module activates or the user opens
 * the `o65m_core` panel. Falls back cleanly to `/etc/init.d/rcS` variant
 * markers and `/quickapp/.rom_rev` on older untagged firmware builds.
 *
 * Strictly zero timers, zero hardcoded firmware addresses, and static buffers
 * only (safe on low-stack NuttX / Canopus UI threads).
 */

#define CORE_FW_VERSION_PATH "/quickapp/.fw_version"
#define CORE_FW_ROM_REV_PATH "/quickapp/.rom_rev"
#define CORE_FW_RCS_PATH     "/etc/init.d/rcS"
#define CORE_FW_U_SH_PATH    "/quickapp/u.sh"

#define CORE_FW_RCS_CHUNK    512u
#define CORE_FW_RCS_OVERLAP  32u

typedef struct {
    uint8_t has_tag;
    uint8_t has_variant;
    uint8_t has_rom_rev;
    char    tag[32];
    char    variant[24];
    char    rom_rev[12];
} core_fw_version_t;

static core_fw_version_t g_core_fw_ver;

static void cfw_zero(void *dst, uint32_t len)
{
    uint8_t *p = (uint8_t *)dst;
    uint32_t i;
    for (i = 0u; i < len; i++) p[i] = 0u;
}

static uint32_t cfw_strlen(const char *s)
{
    uint32_t n = 0u;
    if (!s) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

static uint32_t cfw_append_str(char *dst, uint32_t pos, uint32_t cap, const char *s)
{
    uint32_t i = 0u;
    if (!dst || !s || cap == 0u) return pos;
    while (s[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = s[i++];
    }
    dst[pos] = '\0';
    return pos;
}

static void cfw_copy_str(char *dst, uint32_t cap, const char *src)
{
    if (!dst || cap == 0u) return;
    dst[0] = '\0';
    (void)cfw_append_str(dst, 0u, cap, src);
}

static int cfw_is_ws(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int cfw_is_printable_ascii(char c)
{
    return (unsigned char)c >= 0x20u && (unsigned char)c <= 0x7eu;
}

static int cfw_is_alnum_ascii(char c)
{
    return (c >= '0' && c <= '9') ||
           (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F') ||
           (c >= 'g' && c <= 'z') ||
           (c >= 'G' && c <= 'Z');
}

static int cfw_starts_with(const char *s, uint32_t len, const char *prefix)
{
    uint32_t i = 0u;
    while (prefix[i] != '\0') {
        if (i >= len || s[i] != prefix[i]) return 0;
        i++;
    }
    return 1;
}

static void cfw_store_trimmed(char *dst, uint32_t cap, uint8_t *flag,
                              const char *src, uint32_t len)
{
    uint32_t start = 0u;
    uint32_t end = len;
    uint32_t out = 0u;
    uint32_t i;

    if (!dst || cap < 2u) return;
    while (start < end && cfw_is_ws(src[start])) start++;
    while (end > start && cfw_is_ws(src[end - 1u])) end--;

    dst[0] = '\0';
    for (i = start; i < end && out + 1u < cap; i++) {
        if (!cfw_is_printable_ascii(src[i])) break;
        dst[out++] = src[i];
    }
    dst[out] = '\0';
    *flag = (out > 0u) ? 1u : 0u;
}

static int cfw_buf_contains(const char *hay, uint32_t hay_len, const char *needle)
{
    uint32_t nlen = cfw_strlen(needle);
    uint32_t i, j;
    if (nlen == 0u || hay_len < nlen) return 0;
    for (i = 0u; i + nlen <= hay_len; i++) {
        for (j = 0u; j < nlen; j++) {
            if (hay[i + j] != needle[j]) break;
        }
        if (j == nlen) return 1;
    }
    return 0;
}

static void core_fw_ver_parse_buf(const char *buf, uint32_t len)
{
    uint32_t pos = 0u;
    while (pos < len) {
        uint32_t line_start = pos;
        uint32_t line_end;
        while (pos < len && buf[pos] != '\n' && buf[pos] != '\r') pos++;
        line_end = pos;
        while (pos < len && (buf[pos] == '\n' || buf[pos] == '\r')) pos++;

        while (line_start < line_end && (buf[line_start] == ' ' || buf[line_start] == '\t')) {
            line_start++;
        }
        if (line_end <= line_start) continue;

        {
            const char *line = buf + line_start;
            uint32_t line_len = line_end - line_start;
            if (cfw_starts_with(line, line_len, "tag=")) {
                cfw_store_trimmed(g_core_fw_ver.tag, (uint32_t)sizeof(g_core_fw_ver.tag),
                                  &g_core_fw_ver.has_tag, line + 4u, line_len - 4u);
            } else if (cfw_starts_with(line, line_len, "variant=")) {
                cfw_store_trimmed(g_core_fw_ver.variant, (uint32_t)sizeof(g_core_fw_ver.variant),
                                  &g_core_fw_ver.has_variant, line + 8u, line_len - 8u);
            }
        }
    }
}

static void core_fw_ver_refresh(const struct canopus_context_v1 *ctx)
{
    static char s_fw_buf[256];
    static char s_rev_buf[36];
    static char s_rcs_buf[CORE_FW_RCS_CHUNK + CORE_FW_RCS_OVERLAP + 1u];
    int32_t fd;
    int32_t n;

    cfw_zero(&g_core_fw_ver, (uint32_t)sizeof(g_core_fw_ver));

    if (!ctx || !ctx->fs || !ctx->fs->open || !ctx->fs->close || !ctx->fs->read) return;

    /* 1) Primary source: /quickapp/.fw_version */
    fd = ctx->fs->open(ctx, CORE_FW_VERSION_PATH, CANOPUS_FS_READ);
    if (fd >= 0) {
        uint32_t total = 0u;
        while (total + 1u < (uint32_t)sizeof(s_fw_buf)) {
            n = ctx->fs->read(ctx, fd, s_fw_buf + total,
                              (uint32_t)sizeof(s_fw_buf) - 1u - total);
            if (n <= 0) break;
            total += (uint32_t)n;
        }
        s_fw_buf[total] = '\0';
        (void)ctx->fs->close(ctx, fd);
        if (total > 0u) core_fw_ver_parse_buf(s_fw_buf, total);
    }

    /* 2) Secondary metadata: /quickapp/.rom_rev (first 8 hex/alnum chars) */
    fd = ctx->fs->open(ctx, CORE_FW_ROM_REV_PATH, CANOPUS_FS_READ);
    if (fd >= 0) {
        n = ctx->fs->read(ctx, fd, s_rev_buf, (uint32_t)sizeof(s_rev_buf) - 1u);
        (void)ctx->fs->close(ctx, fd);
        if (n > 0) {
            uint32_t i = 0u, out = 0u;
            while (i < (uint32_t)n && cfw_is_ws(s_rev_buf[i])) i++;
            while (i < (uint32_t)n && out < 8u && cfw_is_alnum_ascii(s_rev_buf[i])) {
                g_core_fw_ver.rom_rev[out++] = s_rev_buf[i++];
            }
            g_core_fw_ver.rom_rev[out] = '\0';
            if (out > 0u) g_core_fw_ver.has_rom_rev = 1u;
        }
    }

    /* 3) Fallback variant detection on untagged builds: /etc/init.d/rcS then /quickapp/u.sh */
    if (!g_core_fw_ver.has_variant) {
        uint8_t found_priv = 0u;
        uint8_t found_u_sh = 0u;
        fd = ctx->fs->open(ctx, CORE_FW_RCS_PATH, CANOPUS_FS_READ);
        if (fd >= 0) {
            uint32_t carry = 0u;
            while ((n = ctx->fs->read(ctx, fd, s_rcs_buf + carry, CORE_FW_RCS_CHUNK)) > 0) {
                uint32_t avail = carry + (uint32_t)n;
                s_rcs_buf[avail] = '\0';
                if (cfw_buf_contains(s_rcs_buf, avail, "com.dbg.o65m/boot.sh")) {
                    found_priv = 1u;
                    break;
                }
                if (cfw_buf_contains(s_rcs_buf, avail, CORE_FW_U_SH_PATH)) {
                    found_u_sh = 1u;
                }
                if (avail > CORE_FW_RCS_OVERLAP) {
                    uint32_t src_off = avail - CORE_FW_RCS_OVERLAP;
                    uint32_t k;
                    for (k = 0u; k < CORE_FW_RCS_OVERLAP; k++) {
                        s_rcs_buf[k] = s_rcs_buf[src_off + k];
                    }
                    carry = CORE_FW_RCS_OVERLAP;
                } else {
                    carry = avail;
                }
            }
            (void)ctx->fs->close(ctx, fd);
        }
        if (found_priv) {
            cfw_copy_str(g_core_fw_ver.variant, (uint32_t)sizeof(g_core_fw_ver.variant), "os4_private");
            g_core_fw_ver.has_variant = 1u;
        } else if (found_u_sh || core_path_exists(ctx, CORE_FW_U_SH_PATH)) {
            cfw_copy_str(g_core_fw_ver.variant, (uint32_t)sizeof(g_core_fw_ver.variant), "os4");
            g_core_fw_ver.has_variant = 1u;
        }
    }
}

static void core_fw_ver_format(char *out, uint32_t out_sz)
{
    uint32_t pos = 0u;
    if (!out || out_sz == 0u) return;
    out[0] = '\0';

    if (g_core_fw_ver.has_tag && g_core_fw_ver.has_variant) {
        pos = cfw_append_str(out, pos, out_sz, g_core_fw_ver.tag);
        pos = cfw_append_str(out, pos, out_sz, " (");
        pos = cfw_append_str(out, pos, out_sz, g_core_fw_ver.variant);
        (void)cfw_append_str(out, pos, out_sz, ")");
    } else if (g_core_fw_ver.has_tag) {
        (void)cfw_append_str(out, pos, out_sz, g_core_fw_ver.tag);
    } else if (g_core_fw_ver.has_variant) {
        pos = cfw_append_str(out, pos, out_sz, "未标记 (");
        pos = cfw_append_str(out, pos, out_sz, g_core_fw_ver.variant);
        (void)cfw_append_str(out, pos, out_sz, ")");
    } else if (g_core_fw_ver.has_rom_rev) {
        pos = cfw_append_str(out, pos, out_sz, "旧版 (");
        pos = cfw_append_str(out, pos, out_sz, g_core_fw_ver.rom_rev);
        (void)cfw_append_str(out, pos, out_sz, ")");
    } else {
        (void)cfw_append_str(out, pos, out_sz, "未知");
    }
}
