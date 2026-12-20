/*
 * core_hrv_reader.inc.c — Zero-Polling Read-Only Built-In HRV Summary Reader
 * Target: REDMI Watch 5 eSIM (o65m, FW 3.110.078)
 *
 * Background PPG sampling stays isolated in the low-power firmware-builtin
 * `hrv_daemon.wasm` sandbox. This helper NEVER runs a timer or wakes sensors:
 * it only reads `/data/no_hrv` and the tail of
 * `/data/quickapp/files/com.hrv.o65m/hrv_history.jsonl` on demand when the
 * user opens the `o65m_core` panel, and provides a clean status string +
 * latest RMSSD snapshot for `o65m_core` and downstream `sleep_h4` diagnostics.
 */

#define CORE_HRV_NO_FLAG_PATH   "/data/no_hrv"
#define CORE_HRV_HISTORY_PATH   "/data/quickapp/files/com.hrv.o65m/hrv_history.jsonl"

typedef struct {
    uint8_t  disabled_by_flag;
    uint8_t  has_record;
    uint32_t latest_rmssd;
    uint32_t latest_hr;
    uint32_t record_count;
} core_hrv_summary_t;

static core_hrv_summary_t g_core_hrv;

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
    if (fd < 0) return;

    /* Stream in chunks keeping the last valid JSONL line in s_hrv_buf */
    {
        char last_line[256];
        char cur_line[256];
        uint32_t cur_len = 0u;
        uint32_t last_len = 0u;
        int32_t n;

        last_line[0] = '\0';
        for (;;) {
            uint32_t i;
            n = ctx->fs->read(ctx, fd, s_hrv_buf, (uint32_t)sizeof(s_hrv_buf));
            if (n <= 0) break;
            for (i = 0u; i < (uint32_t)n; i++) {
                char c = s_hrv_buf[i];
                if (c == '\n' || c == '\r') {
                    if (cur_len > 2u && cur_line[0] == '{') {
                        uint32_t k;
                        cur_line[cur_len] = '\0';
                        for (k = 0u; k <= cur_len; k++) last_line[k] = cur_line[k];
                        last_len = cur_len;
                        g_core_hrv.record_count++;
                    }
                    cur_len = 0u;
                } else if (cur_len + 1u < (uint32_t)sizeof(cur_line)) {
                    cur_line[cur_len++] = c;
                }
            }
        }
        if (cur_len > 2u && cur_line[0] == '{') {
            uint32_t k;
            cur_line[cur_len] = '\0';
            for (k = 0u; k <= cur_len; k++) last_line[k] = cur_line[k];
            last_len = cur_len;
            g_core_hrv.record_count++;
        }
        (void)ctx->fs->close(ctx, fd);

        if (last_len > 2u) {
            int64_t rmssd = 0;
            int64_t hr = 0;
            if (nb_json_get_i64(last_line, "rmssd", &rmssd) && rmssd > 0) {
                g_core_hrv.has_record = 1u;
                g_core_hrv.latest_rmssd = (uint32_t)rmssd;
                if (nb_json_get_i64(last_line, "hr", &hr) && hr > 0) {
                    g_core_hrv.latest_hr = (uint32_t)hr;
                }
            }
        }
    }
}
