/*
 * core_hrv_reader.inc.c — Zero-Polling Read-Only Built-In HRV Summary Reader
 * Target: REDMI Watch 5 eSIM (o65m, FW 3.110.078)
 *
 * Background PPG sampling stays isolated in the low-power firmware-builtin
 * `hrv_daemon.wasm` sandbox. This helper NEVER runs a timer or wakes sensors:
 * it only reads `/data/no_hrv` and the records in
 * `/data/quickapp/files/com.hrv.o65m/hrv_history.jsonl` on demand when the
 * user opens the `o65m_core` panel, and provides a clean status string +
 * latest RMSSD snapshot for `o65m_core` and downstream `sleep_h4` diagnostics.
 */

#define CORE_HRV_NO_FLAG_PATH   "/data/no_hrv"
#define CORE_HRV_HISTORY_PATH        "/data/hrv/hrv_history.jsonl"
#define CORE_HRV_LEGACY_HISTORY_PATH "/data/quickapp/files/com.hrv.o65m/hrv_history.jsonl"

typedef struct {
    uint8_t  disabled_by_flag;
    uint8_t  has_record;
    uint32_t latest_rmssd;
    uint32_t latest_hr;
    uint32_t record_count;
} core_hrv_summary_t;

static core_hrv_summary_t g_core_hrv;

/* Match save_history_record() in hrv_daemon.c. Do not count an append
 * observed between writes or replace the last complete measurement with it. */
#define CORE_HRV_LINE_MAX 384u

static void core_hrv_accept_line(char *line, uint32_t len)
{
    int64_t rmssd = 0, bpm = 0;
    if (len < 3u || len > CORE_HRV_LINE_MAX || line[0] != '{' || line[len - 1u] != '}') return;
    line[len] = '\0';
    if (!nb_json_get_i64(line, "rmssd", &rmssd) || rmssd <= 0 || rmssd > UINT32_MAX) return;
    if (!nb_json_get_i64(line, "bpm", &bpm)) (void)nb_json_get_i64(line, "hr", &bpm);
    g_core_hrv.record_count++;
    g_core_hrv.has_record = 1u;
    g_core_hrv.latest_rmssd = (uint32_t)rmssd;
    g_core_hrv.latest_hr = bpm > 0 && bpm <= UINT32_MAX ? (uint32_t)bpm : 0u;
}

static void core_hrv_refresh(const struct canopus_context_v1 *ctx)
{
    static char s_hrv_buf[2048];
    int32_t fd;

    g_core_hrv.disabled_by_flag = 0u;
    g_core_hrv.has_record = 0u;
    g_core_hrv.latest_rmssd = 0u;
    g_core_hrv.latest_hr = 0u;
    g_core_hrv.record_count = 0u;

    if (!ctx || !ctx->fs || !ctx->fs->open || !ctx->fs->close) return;

    fd = ctx->fs->open(ctx, CORE_HRV_NO_FLAG_PATH, CANOPUS_FS_READ);
    if (fd >= 0) {
        (void)ctx->fs->close(ctx, fd);
        g_core_hrv.disabled_by_flag = 1u;
    }

    if (!ctx->fs->read) return;
    fd = ctx->fs->open(ctx, CORE_HRV_HISTORY_PATH, CANOPUS_FS_READ);
    if (fd < 0) fd = ctx->fs->open(ctx, CORE_HRV_LEGACY_HISTORY_PATH, CANOPUS_FS_READ);
    if (fd < 0) return;

    /* Preserve the total count without keeping two line buffers on the UI stack. */
    static char line[CORE_HRV_LINE_MAX + 1u];
    uint32_t len = 0u;
    int32_t n;
    while ((n = ctx->fs->read(ctx, fd, s_hrv_buf, (uint32_t)sizeof(s_hrv_buf))) > 0) {
        int32_t i;
        for (i = 0; i < n; i++) {
            char c = s_hrv_buf[i];
            if (c == '\n' || c == '\r') {
                core_hrv_accept_line(line, len);
                len = 0u;
            } else if (len <= CORE_HRV_LINE_MAX) {
                line[len++] = c;
            }
        }
    }
    if (n == 0) core_hrv_accept_line(line, len);
    (void)ctx->fs->close(ctx, fd);
}
