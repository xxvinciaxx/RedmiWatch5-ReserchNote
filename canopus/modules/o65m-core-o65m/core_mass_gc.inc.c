/*
 * core_mass_gc.inc.c — Stale Transfer Package Auto-GC for o65m_core
 *
 * Automatically cleans abandoned resumable transfer packages and failed
 * install leftovers older than 6 hours without background polling:
 *   - /data/mass/tmp/<file>                             (abandoned mass resumables)
 *   - /data/mass/<file>.part or .tmp                    (never final packages)
 *   - /data/quickapp/files/com.canopus.store/stage/<id>.canopus (no pending install)
 *
 * Safety guards:
 *   - Kill-switch: /data/no_mass_gc disables all scanning/deletion.
 *   - RTC sanity gate: requires both system clock and file mtime >= 2026-01-01 UTC
 *     (1767225600s) so unsynced boot clocks never delete valid files.
 *   - Two-phase scan: collects expired regular filenames and closes the directory
 *     before calling ctx->fs->remove() to avoid FATFS iterator hazards.
 *   - Zero extra timers / zero malloc / zero firmware-hardcoded addresses.
 */

#define MASS_GC_MIN_VALID_EPOCH_S   1767225600u       /* 2026-01-01 00:00:00 UTC */
#define MASS_GC_TTL_MS              21600000ull       /* 6 hours */
#define MASS_GC_BOOT_DELAY_TICKS    120u              /* 60s @ 500ms tick */
#define MASS_GC_RETRY_TICKS         600u              /* 5m retry if RTC not synced */
#define MASS_GC_COOLDOWN_TICKS      43200u            /* 6h foreground-tick cooldown */
#define MASS_GC_MAX_SCAN_ENTRIES    64u
#define MASS_GC_MAX_BATCH_DELETE    16u
#define MASS_GC_KILL_SWITCH         "/data/no_mass_gc"

typedef struct {
    uint32_t ticks_until_run;
    uint32_t removed_count;
    uint32_t freed_bytes;
    uint32_t runs_completed;
    uint8_t  active;
    uint8_t  next_dir;
} mass_gc_state_t;

static mass_gc_state_t g_mass_gc;

static int mass_gc_build_path(char *dst, uint32_t cap,
                              const char *dir, const char *name)
{
    uint32_t pos = 0u;
    uint32_t i = 0u;
    if (!dst || !dir || !name || cap < 4u) return -1;
    while (dir[i] != '\0') {
        if (pos + 2u >= cap) return -1;
        dst[pos++] = dir[i++];
    }
    if (pos == 0u || dst[pos - 1u] != '/') {
        if (pos + 2u >= cap) return -1;
        dst[pos++] = '/';
    }
    i = 0u;
    while (name[i] != '\0') {
        if (pos + 1u >= cap) return -1;
        dst[pos++] = name[i++];
    }
    dst[pos] = '\0';
    return 0;
}

#define MASS_GC_STAGE "/data/quickapp/files/com.canopus.store/stage"
#define MASS_GC_PENDING "/data/quickapp/files/com.canopus.store/install_cmd.txt"

static int mass_gc_candidate(const char *dir, const char *name)
{
    uint32_t n = 0u;
    if (!name[0] || name[0] == '.') return 0;
    while (n < 64u && name[n]) {
        if (name[n] == '/' || name[n] == '\\' || (uint8_t)name[n] < 32u) return 0;
        n++;
    }
    if (n >= 64u) return 0;
    if (nb_streq(dir, MASS_GC_STAGE)) return n > 8u && nb_streq(name + n - 8u, ".canopus");
    if (nb_streq(dir, "/data/mass/tmp")) return 1;
    return (n > 4u && nb_streq(name + n - 4u, ".tmp")) ||
           (n > 5u && nb_streq(name + n - 5u, ".part"));
}

static uint32_t mass_gc_sweep_dir(const struct canopus_context_v1 *ctx,
                                  const char *dir_path,
                                  uint64_t now_ms,
                                  uint32_t *out_freed_bytes)
{
    static char s_del_names[MASS_GC_MAX_BATCH_DELETE][64];
    static uint32_t s_del_sizes[MASS_GC_MAX_BATCH_DELETE];
    static uint32_t s_del_mtime[MASS_GC_MAX_BATCH_DELETE];
    static char s_path_buf[CANOPUS_FS_PATH_MAX];
    struct canopus_fs_dirent ent;
    struct canopus_fs_stat st;
    void *dir;
    uint32_t del_cnt = 0u;
    uint32_t scanned = 0u;
    uint32_t removed = 0u;
    uint32_t i;

    if (!ctx || !ctx->fs || !ctx->fs->opendir || !ctx->fs->readdir ||
        !ctx->fs->closedir || !ctx->fs->stat || !ctx->fs->remove) {
        return 0u;
    }

    if (!ctx->fs->exists || ctx->fs->exists(ctx, MASS_GC_KILL_SWITCH) != 0) return 0u;
    if (nb_streq(dir_path, MASS_GC_STAGE) && ctx->fs->exists(ctx, MASS_GC_PENDING) != 0) return 0u;
    dir = ctx->fs->opendir(ctx, dir_path);
    if (!dir) return 0u;

    /* Phase 1: collect expired regular files only (skip all subdirectories such as silent_ota/) */
    while (scanned < MASS_GC_MAX_SCAN_ENTRIES && del_cnt < MASS_GC_MAX_BATCH_DELETE) {
        int32_t rc = ctx->fs->readdir(ctx, dir, &ent);
        if (rc != 0) break;
        scanned++;

        if (ent.is_dir || !mass_gc_candidate(dir_path, ent.name)) continue;
        if (mass_gc_build_path(s_path_buf, (uint32_t)sizeof(s_path_buf),
                               dir_path, ent.name) != 0) {
            continue;
        }

        st.size = 0u;
        st.is_dir = 1u;
        st.mtime = 0u;
        if (ctx->fs->stat(ctx, s_path_buf, &st) != CANOPUS_SVC_OK) continue;
        if (st.is_dir != 0u) continue;
        if (st.mtime < MASS_GC_MIN_VALID_EPOCH_S) continue;

        {
            uint64_t mtime_ms = (uint64_t)st.mtime * 1000ull;
            if (now_ms <= mtime_ms) continue;
            if ((now_ms - mtime_ms) < MASS_GC_TTL_MS) continue;
        }

        i = 0u;
        while (ent.name[i] != '\0' && i + 1u < 64u) {
            s_del_names[del_cnt][i] = ent.name[i];
            i++;
        }
        s_del_names[del_cnt][i] = '\0';
        s_del_sizes[del_cnt] = st.size;
        s_del_mtime[del_cnt] = st.mtime;
        del_cnt++;
    }

    if (ctx->fs->closedir(ctx, dir) != CANOPUS_SVC_OK) return 0u;

    /* Phase 2: remove collected files after closing directory handle */
    for (i = 0u; i < del_cnt; i++) {
        if (mass_gc_build_path(s_path_buf, (uint32_t)sizeof(s_path_buf),
                               dir_path, s_del_names[i]) != 0) {
            continue;
        }
        /* A transfer may have resumed, or the name may now be a new file. */
        if (ctx->fs->exists(ctx, MASS_GC_KILL_SWITCH) != 0) break;
        if (nb_streq(dir_path, MASS_GC_STAGE) && ctx->fs->exists(ctx, MASS_GC_PENDING) != 0) break;
        if (ctx->fs->stat(ctx, s_path_buf, &st) != CANOPUS_SVC_OK || st.is_dir ||
            st.mtime != s_del_mtime[i] || st.size != s_del_sizes[i]) continue;
        if (ctx->fs->remove(ctx, s_path_buf) == CANOPUS_SVC_OK) {
            removed++;
            if (out_freed_bytes) {
                *out_freed_bytes += s_del_sizes[i];
            }
        }
    }
    return removed;
}

/* Limit each UI callback to one directory. The next tick resumes the sweep. */
static int mass_gc_run_once(const struct canopus_context_v1 *ctx)
{
    static const char *const k_gc_dirs[] = {
        "/data/mass/tmp",
        "/data/mass",
        MASS_GC_STAGE,
    };
    uint64_t now_ms;
    uint32_t total_removed;
    uint32_t total_freed = 0u;

    if (!ctx || !ctx->fs || !ctx->fs->exists) {
        return 0;
    }
    if (ctx->fs->exists(ctx, MASS_GC_KILL_SWITCH) != 0) {
        g_mass_gc.next_dir = 0u;
        return 1; /* disabled by kill-switch; treat as handled */
    }

    /* Canopus v2 realtime_ms currently returns uptime. Use the same verified
     * CLOCK_REALTIME source as notification scheduling, never uptime for mtime. */
    int64_t now_sec = nb_realtime_sec();
    if (now_sec < MASS_GC_MIN_VALID_EPOCH_S || now_sec > UINT32_MAX) return 0;
    now_ms = (uint64_t)now_sec * 1000u;

    total_removed = mass_gc_sweep_dir(ctx, k_gc_dirs[g_mass_gc.next_dir++], now_ms, &total_freed);
    if (total_removed > 0u) {
        g_mass_gc.removed_count += total_removed;
        g_mass_gc.freed_bytes += total_freed;
        if (ctx->log && ctx->log->write) {
            static char log_buf[96];
            uint32_t p = fg_append_str(log_buf, 0u, sizeof(log_buf), "mass_gc: removed ");
            p = fg_append_u32(log_buf, p, sizeof(log_buf), total_removed);
            p = fg_append_str(log_buf, p, sizeof(log_buf), " stale files (");
            p = fg_append_u32(log_buf, p, sizeof(log_buf), total_freed / 1024u);
            (void)fg_append_str(log_buf, p, sizeof(log_buf), " KB)");
            ctx->log->write(ctx, CANOPUS_LOG_INFO, log_buf);
        }
    }
    if (g_mass_gc.next_dir < sizeof(k_gc_dirs) / sizeof(k_gc_dirs[0])) return 2;
    g_mass_gc.next_dir = 0u;
    g_mass_gc.runs_completed++;
    return 1;
}

static void mass_gc_subsys_activate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    g_mass_gc.next_dir = 0u;
    g_mass_gc.active = 1u;
    g_mass_gc.ticks_until_run = MASS_GC_BOOT_DELAY_TICKS;
}

static void mass_gc_subsys_deactivate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    g_mass_gc.active = 0u;
    g_mass_gc.ticks_until_run = 0u;
}

static void mass_gc_subsys_tick(const struct canopus_context_v1 *ctx)
{
    if (!g_mass_gc.active) return;
    if (g_mass_gc.ticks_until_run > 0u) {
        g_mass_gc.ticks_until_run--;
        return;
    }
    if (g_mvg.pill_timer || g_mvg.anim_timer) return;
    int rc = mass_gc_run_once(ctx);
    if (rc == 2) return;
    if (rc == 1) {
        g_mass_gc.ticks_until_run = MASS_GC_COOLDOWN_TICKS;
    } else {
        g_mass_gc.ticks_until_run = MASS_GC_RETRY_TICKS;
    }
}
