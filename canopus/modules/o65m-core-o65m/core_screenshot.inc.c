/*
 * core_screenshot.inc.c — Hidden Native Screenshot & Triple-Tap Trigger for o65m_core
 *
 * Features (zero new timers, reuses o65m_core's 500 ms shared foreground tick):
 *   1. Hidden file command: /tmp/o65m_shot.cmd
 *      - "1" (or empty)  -> immediate raw 432x514 capture to /tmp/shot.raw
 *      - "delay=N"       -> delay N seconds (1..15) before capture
 *      - "burst=N"       -> capture N frames (2..12) every 500 ms to /tmp/shot_00.raw ..
 *   2. Triple-tap trigger on /dev/uorb/sensor_accel0 (25 Hz, 24 B/sample):
 *      - Opt-in via /data/enable_shot_tap (zero battery impact when disabled)
 *      - Bounded non-blocking drain (max 32 samples/tick, NEVER poll() or unbounded read)
 *      - Detects 3 rapid knock impulses (|dx|+|dy|+|dz| > threshold) within 1500 ms,
 *        with 160 ms debounce and 2500 ms cooldown.
 *
 * Output format (/tmp/shot.raw):
 *   16-byte header ("O65S" LE magic, u16 w, u16 h, u16 stride, u8 cf, u8 rsv, u32 data_size)
 *   followed by raw framebuffer bytes (no downsampling, no blur).
 *   Convert to lossless PNG on host via scripts/shot_raw_to_png.py.
 */

#ifndef SHOT_HOST_TEST

#define SHOT_CMD_PATH            "/tmp/o65m_shot.cmd"
#define SHOT_OUT_PATH            "/tmp/shot.raw"
#define SHOT_TAP_ENABLE_PATH     "/data/enable_shot_tap"
#define SHOT_ACCEL_DEV           "/dev/uorb/sensor_accel0"
#define SHOT_MAGIC               0x5335364Fu /* "O65S" little-endian */
#define SHOT_MAX_BURST           12u
#define SHOT_MAX_DELAY_SEC       15u
#define SHOT_MAX_DRAIN_SAMPLES   32u

#endif /* !SHOT_HOST_TEST */

#define SHOT_TAP_THRESHOLD       12.0f   /* |dx|+|dy|+|dz| m/s^2 (~1.2g delta, gravity-free) */
#define SHOT_TAP_DEBOUNCE_MS     160u    /* Prevent a single knock from double-counting */
#define SHOT_TAP_WINDOW_MS       1500u   /* All 3 taps must land within 1.5 s */
#define SHOT_TAP_COOLDOWN_MS     2500u   /* Ignore further taps for 2.5 s after capture */

typedef struct {
    uint32_t magic;
    uint16_t width;
    uint16_t height;
    uint16_t stride;
    uint8_t  cf;
    uint8_t  reserved;
    uint32_t data_size;
} shot_raw_hdr_t;

typedef struct {
    uint64_t timestamp;
    float    temperature;
    float    x;
    float    y;
    float    z;
} shot_accel_sample_t;

typedef struct {
    uint8_t  has_prev;
    float    prev_x;
    float    prev_y;
    float    prev_z;
    uint8_t  tap_count;
    uint32_t first_tap_ms;
    uint32_t last_tap_ms;
    uint32_t cooldown_until_ms;
} shot_tap_detector_t;

static inline float shot_fabsf(float v)
{
    return (v < 0.0f) ? -v : v;
}

static inline void shot_tap_reset(shot_tap_detector_t *d)
{
    if (!d) return;
    d->has_prev          = 0u;
    d->prev_x            = 0.0f;
    d->prev_y            = 0.0f;
    d->prev_z            = 0.0f;
    d->tap_count         = 0u;
    d->first_tap_ms      = 0u;
    d->last_tap_ms       = 0u;
    d->cooldown_until_ms = 0u;
}

/* Feed one accel sample (x, y, z in m/s^2) at timestamp ts_ms.
 * Returns 1 when a valid triple-tap is detected, 0 otherwise. */
static inline int shot_tap_feed(shot_tap_detector_t *d,
                                float x, float y, float z,
                                uint32_t ts_ms)
{
    float delta;
    if (!d) return 0;

    if (!d->has_prev) {
        d->has_prev = 1u;
        d->prev_x = x;
        d->prev_y = y;
        d->prev_z = z;
        return 0;
    }

    delta = shot_fabsf(x - d->prev_x) +
            shot_fabsf(y - d->prev_y) +
            shot_fabsf(z - d->prev_z);
    d->prev_x = x;
    d->prev_y = y;
    d->prev_z = z;

    /* Respect post-trigger cooldown (wrap-safe signed diff) */
    if (d->cooldown_until_ms != 0u && (int32_t)(ts_ms - d->cooldown_until_ms) < 0) {
        return 0;
    }

    /* Reset expired tap sequence */
    if (d->tap_count > 0u && (uint32_t)(ts_ms - d->first_tap_ms) > SHOT_TAP_WINDOW_MS) {
        d->tap_count = 0u;
    }

    if (delta < SHOT_TAP_THRESHOLD) {
        return 0;
    }

    /* Debounce single knock ringing */
    if (d->tap_count > 0u && (uint32_t)(ts_ms - d->last_tap_ms) < SHOT_TAP_DEBOUNCE_MS) {
        return 0;
    }

    if (d->tap_count == 0u) {
        d->first_tap_ms = ts_ms;
    }
    d->last_tap_ms = ts_ms;
    d->tap_count++;

    if (d->tap_count >= 3u) {
        d->tap_count = 0u;
        d->cooldown_until_ms = ts_ms + SHOT_TAP_COOLDOWN_MS;
        return 1;
    }
    return 0;
}

#ifndef SHOT_HOST_TEST

typedef struct {
    int32_t              fd_accel;
    uint8_t              tap_enabled;
    uint8_t              tap_checked;
    uint8_t              burst_remaining;
    uint8_t              burst_idx;
    uint32_t             delay_ticks;
    uint32_t             shot_count;
    shot_tap_detector_t  tap;
} shot_state_t;

static shot_state_t g_shot = { -1, 0u, 0u, 0u, 0u, 0u, 0u, { 0 } };

static uint32_t shot_parse_uint(const char *s)
{
    uint32_t v = 0u;
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (uint32_t)(*s - '0');
        s++;
    }
    return v;
}

static void shot_format_burst_path(char *out, uint32_t idx)
{
    /* "/tmp/shot_00.raw" */
    static const char k_prefix[] = "/tmp/shot_";
    uint32_t i = 0u;
    while (k_prefix[i]) {
        out[i] = k_prefix[i];
        i++;
    }
    out[i++] = (char)('0' + ((idx / 10u) % 10u));
    out[i++] = (char)('0' + (idx % 10u));
    out[i++] = '.';
    out[i++] = 'r';
    out[i++] = 'a';
    out[i++] = 'w';
    out[i]   = '\0';
}

static int32_t shot_capture_to_file(const struct canopus_context_v1 *ctx,
                                    const char *out_path,
                                    uint8_t show_toast)
{
    const fg_lv_draw_buf_t *fb;
    shot_raw_hdr_t hdr;
    int32_t fd;
    uint32_t data_bytes, off;

    if (!ctx || !ctx->fs || !ctx->fs->open || !ctx->fs->write || !ctx->fs->close) {
        return -1;
    }

    fb = fg_get_active_fb();
    if (!fb || !fb->data) {
        return -2;
    }

    data_bytes = (uint32_t)fb->header.stride * (uint32_t)fb->header.h;
    if (data_bytes == 0u || data_bytes > fb->data_size) {
        return -3;
    }

    hdr.magic     = SHOT_MAGIC;
    hdr.width     = fb->header.w;
    hdr.height    = fb->header.h;
    hdr.stride    = fb->header.stride;
    hdr.cf        = (uint8_t)fb->header.cf;
    hdr.reserved  = 0u;
    hdr.data_size = data_bytes;

    fd = ctx->fs->open(ctx, out_path, CANOPUS_FS_WRITE | CANOPUS_FS_CREATE | CANOPUS_FS_TRUNC);
    if (fd < 0) return -4;

    if (ctx->fs->write(ctx, fd, &hdr, (uint32_t)sizeof(hdr)) != (int32_t)sizeof(hdr)) {
        (void)ctx->fs->close(ctx, fd);
        return -5;
    }

    off = 0u;
    while (off < data_bytes) {
        uint32_t chunk = data_bytes - off;
        int32_t w;
        if (chunk > 8192u) chunk = 8192u;
        w = ctx->fs->write(ctx, fd, fb->data + off, chunk);
        if (w <= 0) {
            (void)ctx->fs->close(ctx, fd);
            return -6;
        }
        off += (uint32_t)w;
    }

    (void)ctx->fs->close(ctx, fd);
    g_shot.shot_count++;

    if (show_toast && !g_core.conflict_mvg) {
        (void)mvg_show_island("已截屏", out_path, 1600u, 0x34D399u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
    }
    return 0;
}

static void shot_poll_cmd_file(const struct canopus_context_v1 *ctx)
{
    char buf[48];
    int32_t fd, n;

    if (!ctx || !ctx->fs || !ctx->fs->open || !ctx->fs->read || !ctx->fs->close) return;

    fd = ctx->fs->open(ctx, SHOT_CMD_PATH, CANOPUS_FS_READ);
    if (fd < 0) return;

    n = ctx->fs->read(ctx, fd, buf, (uint32_t)(sizeof(buf) - 1u));
    (void)ctx->fs->close(ctx, fd);
    if (ctx->fs->remove) {
        (void)ctx->fs->remove(ctx, SHOT_CMD_PATH);
    }
    if (n <= 0) {
        (void)shot_capture_to_file(ctx, SHOT_OUT_PATH, 1u);
        return;
    }
    buf[n] = '\0';

    if (buf[0] == 'd' && buf[1] == 'e' && buf[2] == 'l' &&
        buf[3] == 'a' && buf[4] == 'y' && buf[5] == '=') {
        uint32_t sec = shot_parse_uint(buf + 6);
        if (sec < 1u) sec = 1u;
        if (sec > SHOT_MAX_DELAY_SEC) sec = SHOT_MAX_DELAY_SEC;
        g_shot.delay_ticks = sec * 2u; /* 500 ms shared tick */
        return;
    }

    if (buf[0] == 'b' && buf[1] == 'u' && buf[2] == 'r' &&
        buf[3] == 's' && buf[4] == 't' && buf[5] == '=') {
        uint32_t cnt = shot_parse_uint(buf + 6);
        if (cnt < 2u) cnt = 2u;
        if (cnt > SHOT_MAX_BURST) cnt = SHOT_MAX_BURST;
        g_shot.burst_remaining = (uint8_t)cnt;
        g_shot.burst_idx       = 0u;
        return;
    }

    (void)shot_capture_to_file(ctx, SHOT_OUT_PATH, 1u);
}

static void shot_accel_close(void)
{
#ifdef CANOPUS_SUP_NUTTX_OPEN
    if (g_shot.fd_accel >= 0) {
        (void)canopus_fw_close(g_shot.fd_accel);
        g_shot.fd_accel = -1;
    }
#endif
}

static void shot_check_tap_enable_flag(const struct canopus_context_v1 *ctx)
{
    int32_t fd;
    if (g_shot.tap_checked || !ctx || !ctx->fs || !ctx->fs->open || !ctx->fs->close) return;
    g_shot.tap_checked = 1u;
    fd = ctx->fs->open(ctx, SHOT_TAP_ENABLE_PATH, CANOPUS_FS_READ);
    if (fd >= 0) {
        (void)ctx->fs->close(ctx, fd);
        g_shot.tap_enabled = 1u;
    } else {
        g_shot.tap_enabled = 0u;
    }
}

static void shot_poll_accel_tap(const struct canopus_context_v1 *ctx)
{
#ifdef CANOPUS_SUP_NUTTX_OPEN
    shot_accel_sample_t buf[8];
    uint32_t drained = 0u;

    if (!g_shot.tap_enabled || !g_mvg.screen_on) {
        shot_accel_close();
        return;
    }

    if (g_shot.fd_accel < 0) {
        mvg_nuttx_open_fn open_fn = (mvg_nuttx_open_fn)(uintptr_t)CANOPUS_SUP_NUTTX_OPEN;
        g_shot.fd_accel = open_fn(SHOT_ACCEL_DEV, MVG_NUTTX_O_RDONLY_NONBLOCK, 0);
        if (g_shot.fd_accel < 0) return;
        shot_tap_reset(&g_shot.tap);
    }

    /* Bounded non-blocking drain (max 32 samples per 500 ms tick) */
    while (drained < SHOT_MAX_DRAIN_SAMPLES) {
        int nr = canopus_fw_read(g_shot.fd_accel, buf, (int)sizeof(buf));
        int k, i;
        if (nr < (int)sizeof(shot_accel_sample_t)) break;
        k = nr / (int)sizeof(shot_accel_sample_t);
        for (i = 0; i < k && drained < SHOT_MAX_DRAIN_SAMPLES; i++) {
            /* Pure 32-bit-register /1000 via nb_u64_div10 (zero __aeabi_uldivmod) */
            uint64_t ts_u = nb_u64_div10(buf[i].timestamp, (uint32_t *)0);
            uint32_t ts_ms;
            ts_u = nb_u64_div10(ts_u, (uint32_t *)0);
            ts_ms = (uint32_t)nb_u64_div10(ts_u, (uint32_t *)0);
            drained++;
            if (shot_tap_feed(&g_shot.tap, buf[i].x, buf[i].y, buf[i].z, ts_ms)) {
                (void)shot_capture_to_file(ctx, SHOT_OUT_PATH, 1u);
                return;
            }
        }
    }
#else
    (void)ctx;
#endif
}

static void shot_subsys_activate(const struct canopus_context_v1 *ctx)
{
    g_shot.fd_accel        = -1;
    g_shot.tap_enabled     = 0u;
    g_shot.tap_checked     = 0u;
    g_shot.burst_remaining = 0u;
    g_shot.burst_idx       = 0u;
    g_shot.delay_ticks     = 0u;
    shot_tap_reset(&g_shot.tap);
    shot_check_tap_enable_flag(ctx);
}

static void shot_subsys_tick(const struct canopus_context_v1 *ctx)
{
    if (g_shot.delay_ticks > 0u) {
        g_shot.delay_ticks--;
        if (g_shot.delay_ticks == 0u) {
            (void)shot_capture_to_file(ctx, SHOT_OUT_PATH, 1u);
        }
        return;
    }

    if (g_shot.burst_remaining > 0u) {
        char path[24];
        shot_format_burst_path(path, g_shot.burst_idx);
        (void)shot_capture_to_file(ctx, path, (g_shot.burst_remaining == 1u) ? 1u : 0u);
        g_shot.burst_idx++;
        g_shot.burst_remaining--;
        return;
    }

    shot_poll_cmd_file(ctx);
    shot_poll_accel_tap(ctx);
}

static void shot_subsys_deactivate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    shot_accel_close();
    g_shot.burst_remaining = 0u;
    g_shot.delay_ticks     = 0u;
    shot_tap_reset(&g_shot.tap);
}

#endif /* !SHOT_HOST_TEST */
