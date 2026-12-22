/*
 * hrv_daemon.c (v2) — Native Low-Power uORB HRV Background Engine for o65m (FW 3.110.078)
 * targeting built-in `iwasm` (WAMR) runtime.
 *
 * Verified on real o65m hardware (2026-12-14):
 *   - /dev/uorb/sensor_ppgd1 : 24 B, exact 25.0 Hz (40,000 us), nbuf=80 (3.2 s FIFO)
 *   - /dev/uorb/sensor_ppgd2 : 24 B, exact 25.0 Hz (40,000 us), nbuf=80 (3.2 s FIFO)
 *   - /dev/uorb/sensor_accel0: 24 B, exact 25.0 Hz (40,000 us), nbuf=60 (2.4 s FIFO)
 *   - Event topics kept open non-blocking: algo_off_body0, algo_sleep0,
 *     algo_heartrate5, screen_status0.
 *
 * v3 Native Sensors & Silent LAN Sync Upgrades:
 *   - Wrist skin temperature via /dev/uorb/sensor_temp1 (16 B: ts + float temp_c),
 *     opened only during active 60 s captures (zero idle drain).
 *   - Exact sleep stage (`slp_s` from algo_sleep0 byte 0, `slp_f` from
 *     app_data_sleep_stage_flag0) & fixed algo_off_body0 byte-8 parsing.
 *   - Silent background HTTP POST sync over bt-net (`POST /hrv-export/daemon-sync`)
 *     to <ip>:<port> from hrv_sync_target.txt (or `sync:<ip>:<port>` command),
 *     with persistent cursor `hrv_sync_ts.txt` and 120 s failure backoff.
 *
 * v2 DSP & Telemetry Upgrades:
 *   - 25 Hz tuned envelope (0.97 decay) + 0.22*env peak gate + 2.0 s polarity lock
 *     (raises 60 s capture yield from ~44 beats to ~65-72 beats).
 *   - Dual-channel sensor_ppgd1 + sensor_ppgd2 coherent fusion with auto-phase alignment
 *     (runtime switchable via `ch:1`, `ch:2`, `ch:12` in hrv_cmd.txt; default `ch:12`).
 *   - Motion gate threshold lowered to 0.45 with peak `acc_max` telemetry for calibration.
 *   - Detailed diagnostics in JSON: `a1`, `a2`, `c12`, `acc_max`, `out` (outlier rejects),
 *     `mot` (motion rejects), `agc` (AGC blanking count).
 *
 * Safety & IPC:
 *   - Kill-switch: create `/data/no_hrv` to immediately close sensors & exit.
 *   - Commands (write to `/data/quickapp/files/com.hrv.o65m/hrv_cmd.txt`):
 *       start | stop | ch:1 | ch:2 | ch:12 | mode:smart | mode:off | mode:5 | mode:15 | mode:30
 *   - Live status JSON  : `/data/quickapp/files/com.hrv.o65m/hrv_live.json`
 *   - History JSONL log : `/data/quickapp/files/com.hrv.o65m/hrv_history.jsonl`
 *
 * Build:
 *   /opt/homebrew/opt/llvm/bin/clang --target=wasm32 -Os -nostdlib -fno-builtin \
 *     -Wl,--no-entry -Wl,--export=main -Wl,--allow-undefined \
 *     -o hrv_daemon.wasm hrv_daemon.c
 *
 * Run:
 *   iwasm --interp --heap-size=65536 /data/quickapp/files/com.hrv.o65m/hrv_daemon.wasm > /dev/null &
 */

#include <stdint.h>
#include <stddef.h>

/* Verified WAMR NativeSymbol imports on o65m FW 3.110.078 */
extern int open(const char *path, int oflag, void *mode_ptr); /* ($i*)i */
extern int read(int fd, void *buf, uint32_t count);           /* (i*i)i */
extern int write(int fd, const void *buf, uint32_t count);    /* (i*i)i */
extern int close(int fd);                                     /* (i)i   */
extern int unlink(const char *pathname);                      /* ($)i   */
extern int poll(void *fds, uint32_t nfds, int timeout_ms);    /* (*ii)i @ 0x607CF1C9 */
extern int usleep(uint32_t usec);                             /* (i)i   */
extern int64_t time(int64_t *tloc);                           /* (*)I   */
extern int socket(int domain, int type, int protocol);                 /* (iii)i */
extern int connect(int sockfd, const void *addr, uint32_t addrlen);    /* (i*i)i */
extern int send(int sockfd, const void *buf, uint32_t len, int flags); /* (i*ii)i */
extern int recv(int sockfd, void *buf, uint32_t len, int flags);       /* (i*ii)i */
extern int setsockopt(int sockfd, int level, int optname,
                      const void *optval, uint32_t optlen);            /* (iii*i)i */
extern uint32_t inet_addr(const char *cp);                             /* ($)i */

/* NuttX O_* flags (verified on o65m FW 3.110.078) */
#define O_RDONLY    0x0001
#define O_WRONLY    0x0002
#define O_CREAT     0x0004
#define O_APPEND    0x0010
#define O_TRUNC     0x0020
#define O_NONBLOCK  0x0040
#define O_CLOEXEC   0x0400

/* Verified against o65m FW 3.110.078 NuttX poll() @ 0x60b7624c (stride = 0x18) */
struct nuttx_pollfd {
    int32_t  fd;       /* +0x00 */
    uint32_t events;   /* +0x04: NUTTX_POLLIN = 0x01 */
    uint32_t revents;  /* +0x08: POLLERR = 0x08 */
    uint32_t arg;      /* +0x0c: kernel sem ptr */
    uint32_t cb;       /* +0x10: kernel poll_default_cb */
    uint32_t priv;     /* +0x14: driver priv */
};
_Static_assert(sizeof(struct nuttx_pollfd) == 24, "NuttX pollfd must be 24 bytes");

#define NUTTX_POLLIN 0x01u

#define KILL_PATH        "/data/no_hrv"
#define HRV_LOADING_PATH "/data/hrv/.hrv_loading"
#define CMD_PATH         "/data/hrv/hrv_cmd.txt"
#define LIVE_PATH        "/data/hrv/hrv_live.json"
#define HIST_PATH        "/data/hrv/hrv_history.jsonl"
#define SYNC_TGT_PATH    "/data/hrv/hrv_sync_target.txt"
#define SYNC_TS_PATH     "/data/hrv/hrv_sync_ts.txt"

#define LEGACY_HIST_PATH     "/data/quickapp/files/com.hrv.o65m/hrv_history.jsonl"
#define LEGACY_SYNC_TGT_PATH "/data/quickapp/files/com.hrv.o65m/hrv_sync_target.txt"
#define LEGACY_SYNC_TS_PATH  "/data/quickapp/files/com.hrv.o65m/hrv_sync_ts.txt"

#define PPG1_DEV        "/dev/uorb/sensor_ppgd1"
#define PPG2_DEV        "/dev/uorb/sensor_ppgd2"
#define ACC_DEV         "/dev/uorb/sensor_accel0"
#define TEMP_DEV        "/dev/uorb/sensor_temp1"
#define OFFBODY_DEV     "/dev/uorb/algo_off_body0"
#define WEAR_STATE_DEV  "/dev/uorb/wear_state0"
#define SLEEP_DEV       "/dev/uorb/algo_sleep0"
#define SLEEP_FLAG_DEV  "/dev/uorb/app_data_sleep_stage_flag0"
#define HR_DEV          "/dev/uorb/algo_heartrate5"
#define SCREEN_DEV      "/dev/uorb/screen_status0"
#define BATTERY_DEV     "/dev/uorb/battery_state0"
#define VIGOR_DIR       "/data/fitness/view/vigor/"

/* Wall-clock piggyback & multi-layer accuracy gating (verified on o65m FW 3.110.078) */
#define WALLCLOCK_SLOT_SEC        600LL   /* official DailyHR 10-min grid (:00/:10/:20/:30/:40/:50) */
#define SMART_AWAKE_MIN_GAP_SEC   1680LL  /* mode 1 (standard): 30-min awake on 10-min grid */
#define SMART_SLEEP_MIN_GAP_SEC   1080LL  /* mode 1 (standard): 20-min sleep on 10-min grid */
#define HIGH_AWAKE_MIN_GAP_SEC    1080LL  /* mode 2 (aggressive): 20-min awake on 10-min grid */
#define HIGH_SLEEP_MIN_GAP_SEC    480LL   /* mode 2 (aggressive): 10-min sleep on 10-min grid */
#define ECO_AWAKE_MIN_GAP_SEC     3480LL  /* mode 3 (gentle/eco): 60-min awake on 10-min grid */
#define ECO_SLEEP_MIN_GAP_SEC     1680LL  /* mode 3 (gentle/eco): 30-min sleep on 10-min grid */
#define WALK_PRESNAP_LEAD_SEC     60LL    /* 1-min step snapshot before awake capture */
#define WALK_STEP_DELTA_THRESH    50u     /* >50 steps/min indicates active walking */
#define RECOVER_STEP_DELTA_THRESH 80u     /* >80 steps in <=3 min (standard/high recovery) */
#define ECO_RECOVER_STEP_THRESH   50u     /* >50 steps in <=3 min (eco strict recovery) */
#define WALK_ACC_STD_THRESH       0.35f   /* m/s^2 arm-swing std threshold (1 s BMI270) */
#define WALK_ACC_STD_STRONG       1.20f   /* m/s^2 brisk walk / running override */
#define STATIC_ACC_STD_THRESH     0.25f   /* m/s^2 standard daytime static threshold */
#define HIGH_ACC_STD_THRESH       0.30f   /* m/s^2 aggressive daytime static threshold */
#define ECO_ACC_STD_THRESH        0.20f   /* m/s^2 eco strict daytime static threshold */
#define SLEEP_TURN_ACC_STD_THRESH 0.40f   /* m/s^2 nighttime bed-rollover arousal threshold */
#define WALK_ACC_HYST             0.15f   /* hysteresis band for rhythmic mean-crossing */
#define WALK_ACC_MIN_CROSS        3       /* >=3 crossings/s (~1.5+ Hz rhythmic arm swing) */

/* In-capture fail-fast & nighttime adaptive early-stop (auto captures only) */
#define FAILFAST_MIN_SEC          12      /* abort early at 12-20 s if motion ruins PPG */
#define FAILFAST_MAX_SEC          20
#define FAILFAST_MIN_BEATS        6
#define FAILFAST_MAX_MOT_REJ      4u
#define FAILFAST_ACC_PEAK         0.65f
#define SLEEP_EARLY_STOP_SEC      45      /* finish clean sleep capture at 45 s (r > 0.97 vs 60 s) */
#define SLEEP_EARLY_MIN_BEATS     35
#define SLEEP_EARLY_MIN_PAIRS     30
#define SLEEP_EARLY_MAX_MOT       2u
#define SLEEP_EARLY_MAX_OUT       4u

/* Verified NuttX socket constants (vela_ap.bin psock_setsockopt @ 0x60B559FA) */
#define AF_INET       2
#define SOCK_STREAM   1
#define SOL_SOCKET    1
#define SO_RCVTIMEO   10
#define SO_SNDTIMEO   14

#define DURATION_SEC      60
#define WARMUP_US         3000000ULL
#define AGC_BLANK_SAMPLES 50   /* 2.0 s @ 25 Hz */
#define REFRACTORY_MS     350.0f
#define MIN_RR_MS         350.0f
#define MAX_RR_MS         1500.0f
#define MAX_RR_LIST       160
#define MIN_VALID_BEATS   15
#define MIN_VALID_PAIRS   8

/* Accelerometer motion gate threshold (1 s trailing |a| std in native units) */
#define MOTION_STD_THRESH 0.45f

/* Exact 2nd-order Butterworth 0.5-3.5 Hz bandpass coefficients @ fs = 25.0 Hz */
#define HP_B0  0.91496914f
#define HP_B1 -1.82993829f
#define HP_B2  0.91496914f
#define HP_A1 -1.82269493f
#define HP_A2  0.83718165f

#define LP_B0  0.11735104f
#define LP_B1  0.23470207f
#define LP_B2  0.11735104f
#define LP_A1 -0.82523238f
#define LP_A2  0.29463653f

/* Verified uORB struct layouts (vela_ap.bin orb_metadata) */
struct sensor_ppgd_s {
    uint64_t timestamp;
    uint32_t ppg1;
    uint32_t ppg2;
    uint32_t current;
    uint16_t gain1;
    uint16_t gain2;
};

struct sensor_accel_s {
    uint64_t timestamp;
    float temperature;
    float x;
    float y;
    float z;
};

struct sensor_temp_s {
    uint64_t timestamp;
    float temperature;
    uint32_t pad;
};

struct algo_u64_u32_s {
    uint64_t timestamp;
    uint32_t val;
    uint32_t pad;
};

struct sockaddr_in_nuttx {
    uint16_t sin_family;
    uint16_t sin_port;
    uint32_t sin_addr;
    uint8_t  sin_zero[8];
};

struct nuttx_timeval_s {
    int64_t tv_sec;
    int64_t tv_usec;
};

/* --- Self-contained helpers (zero libc/libm external dependencies) --- */
static float fast_sqrtf(float x) {
    if (x <= 0.0f) return 0.0f;
    float r = x;
    for (int i = 0; i < 8; i++) {
        r = 0.5f * (r + x / r);
    }
    return r;
}

static float fast_fabsf(float x) {
    return (x < 0.0f) ? -x : x;
}

static int file_exists(const char *path) {
    int fd = open(path, O_RDONLY, NULL);
    if (fd >= 0) {
        close(fd);
        return 1;
    }
    return 0;
}

static int str_eq_prefix(const char *s, const char *p) {
    while (*p) {
        if (*s != *p) return 0;
        s++;
        p++;
    }
    return 1;
}

/* Minimal JSON string builder */
struct sbuf_s {
    char *buf;
    int pos;
    int cap;
};

static void sb_ch(struct sbuf_s *b, char c) {
    if (b->pos < b->cap - 1) b->buf[b->pos++] = c;
}

static void sb_str(struct sbuf_s *b, const char *s) {
    while (*s) sb_ch(b, *s++);
}

static void sb_u64(struct sbuf_s *b, uint64_t v) {
    char tmp[24];
    int n = 0;
    if (v == 0) {
        sb_ch(b, '0');
        return;
    }
    while (v > 0 && n < 23) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0) sb_ch(b, tmp[--n]);
}

static void sb_i32(struct sbuf_s *b, int32_t v) {
    if (v < 0) {
        sb_ch(b, '-');
        sb_u64(b, (uint64_t)(-(int64_t)v));
    } else {
        sb_u64(b, (uint64_t)v);
    }
}

static void sb_f1(struct sbuf_s *b, float v) {
    if (v < 0.0f) {
        sb_ch(b, '-');
        v = -v;
    }
    uint64_t x10 = (uint64_t)(v * 10.0f + 0.5f);
    sb_u64(b, x10 / 10ULL);
    sb_ch(b, '.');
    sb_u64(b, x10 % 10ULL);
}

static void sb_f2(struct sbuf_s *b, float v) {
    if (v < 0.0f) {
        sb_ch(b, '-');
        v = -v;
    }
    uint64_t x100 = (uint64_t)(v * 100.0f + 0.5f);
    sb_u64(b, x100 / 100ULL);
    sb_ch(b, '.');
    uint64_t frac = x100 % 100ULL;
    sb_ch(b, (char)('0' + (frac / 10ULL)));
    sb_ch(b, (char)('0' + (frac % 10ULL)));
}

static int write_file_trunc(const char *path, const char *data, int len) {
    int mode = 0644;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, &mode);
    if (fd < 0) return 0;
    int off = 0;
    while (off < len) {
        int w = write(fd, data + off, (uint32_t)(len - off));
        if (w <= 0) break;
        off += w;
    }
    close(fd);
    return off == len;
}

static int append_file(const char *path, const char *data, int len) {
    int mode = 0644;
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, &mode);
    if (fd < 0) return 0;
    int off = 0;
    while (off < len) {
        int w = write(fd, data + off, (uint32_t)(len - off));
        if (w <= 0) break;
        off += w;
    }
    close(fd);
    return off == len;
}

/* --- Per-channel Butterworth bandpass state --- */
struct bp_chan_s {
    int inited;
    uint32_t last_cur;
    uint16_t last_gain;
    float raw_base;
    float hp_x1, hp_x2, hp_y1, hp_y2;
    float lp_x1, lp_x2, lp_y1, lp_y2;
    float env;
    float last_y;
    uint64_t last_ts;
    uint32_t last_raw;
};

static void bp_reset_filter(struct bp_chan_s *ch, uint32_t raw) {
    ch->raw_base = (float)raw;
    ch->hp_x1 = ch->hp_x2 = ch->hp_y1 = ch->hp_y2 = 0.0f;
    ch->lp_x1 = ch->lp_x2 = ch->lp_y1 = ch->lp_y2 = 0.0f;
    ch->last_y = 0.0f;
}

/* Returns 1 if AGC changed, 0 otherwise */
static int bp_feed(struct bp_chan_s *ch, const struct sensor_ppgd_s *s) {
    int agc = 0;
    if (!ch->inited) {
        ch->inited = 1;
        ch->last_cur = s->current;
        ch->last_gain = s->gain1;
        bp_reset_filter(ch, s->ppg1);
    } else if (s->current != ch->last_cur || s->gain1 != ch->last_gain) {
        agc = 1;
        ch->last_cur = s->current;
        ch->last_gain = s->gain1;
        bp_reset_filter(ch, s->ppg1);
    }
    ch->last_ts = s->timestamp;
    ch->last_raw = s->ppg1;

    float x = (float)s->ppg1 - ch->raw_base;
    float hy = HP_B0 * x + HP_B1 * ch->hp_x1 + HP_B2 * ch->hp_x2
             - HP_A1 * ch->hp_y1 - HP_A2 * ch->hp_y2;
    ch->hp_x2 = ch->hp_x1; ch->hp_x1 = x;
    ch->hp_y2 = ch->hp_y1; ch->hp_y1 = hy;

    float ly = LP_B0 * hy + LP_B1 * ch->lp_x1 + LP_B2 * ch->lp_x2
             - LP_A1 * ch->lp_y1 - LP_A2 * ch->lp_y2;
    ch->lp_x2 = ch->lp_x1; ch->lp_x1 = hy;
    ch->lp_y2 = ch->lp_y1; ch->lp_y1 = ly;

    ch->last_y = ly;
    float ay = fast_fabsf(ly);
    ch->env = (ch->env == 0.0f) ? ay : (0.97f * ch->env + 0.03f * ay);
    return agc;
}

/* --- HRV DSP Engine --- */
struct rr_item_s {
    float rr;
    uint8_t contiguous;
};

struct hrv_dsp_s {
    uint32_t total_samples;
    uint64_t first_ts;
    uint64_t last_ts;
    uint32_t agc_changes;
    int agc_blank_rem;

    struct bp_chan_s ch1;
    struct bp_chan_s ch2;

    /* Dual-channel phase alignment */
    float corr12;
    int ch2_sign;      /* +1 or -1 */
    int ch2_aligned;

    /* 3-point peak history on fused signal */
    float y2, y1, y0;
    uint64_t t2, t1, t0;

    float env;
    float pos_skew, neg_skew;
    int polarity;
    int polarity_locked;

    uint64_t last_peak_ts;
    int has_last_peak;
    int gap_before_next;

    struct rr_item_s rr_list[MAX_RR_LIST];
    int rr_count;

    float recent_med[7];
    int recent_med_n;

    float pending_out[4];
    int pending_out_n;

    /* Diagnostics */
    uint32_t outlier_rejected;
    uint32_t harmonic_rejected;

    /* Motion gate (25-sample trailing |a| ring) */
    float acc_ring[25];
    int acc_pos;
    int acc_n;
    float acc_std;
    float acc_max;
    int motion_active;
    uint32_t motion_rejected;

    /* Metrics snapshot */
    int has_metrics;
    float rmssd;
    float sdnn;
    float pnn50;
    float bpm;
    int valid_pairs;
};

static void dsp_reset(struct hrv_dsp_s *d) {
    uint8_t *p = (uint8_t *)d;
    for (uint32_t i = 0; i < sizeof(*d); i++) p[i] = 0;
    d->polarity = 1;
    d->ch2_sign = 1;
    d->gap_before_next = 1;
}

static float median_small(const float *arr, int n) {
    if (n <= 0) return 0.0f;
    float tmp[16];
    int m = (n < 16) ? n : 16;
    for (int i = 0; i < m; i++) tmp[i] = arr[i];
    for (int i = 1; i < m; i++) {
        float key = tmp[i];
        int j = i - 1;
        while (j >= 0 && tmp[j] > key) {
            tmp[j + 1] = tmp[j];
            j--;
        }
        tmp[j + 1] = key;
    }
    return (m & 1) ? tmp[m >> 1] : 0.5f * (tmp[(m >> 1) - 1] + tmp[m >> 1]);
}

static void dsp_push_rr(struct hrv_dsp_s *d, float rr, uint8_t contig) {
    if (d->rr_count < MAX_RR_LIST) {
        d->rr_list[d->rr_count].rr = rr;
        d->rr_list[d->rr_count].contiguous = contig;
        d->rr_count++;
    }
}

static void dsp_push_recent(struct hrv_dsp_s *d, float rr) {
    if (d->recent_med_n < 7) {
        d->recent_med[d->recent_med_n++] = rr;
    } else {
        for (int i = 0; i < 6; i++) d->recent_med[i] = d->recent_med[i + 1];
        d->recent_med[6] = rr;
    }
}

/* Returns: 1=accepted, 0=outlier/gap, -1=ignore_peak (dicrotic harmonic) */
static int dsp_try_accept_rr(struct hrv_dsp_s *d, float rr, uint32_t prior_hr_bpm) {
    if (rr < MIN_RR_MS || rr > MAX_RR_MS) {
        d->gap_before_next = 1;
        d->outlier_rejected++;
        return 0;
    }
    if (prior_hr_bpm >= 35 && prior_hr_bpm <= 200) {
        float prior_rr = 60000.0f / (float)prior_hr_bpm;
        if (rr < 0.55f * prior_rr) {
            d->gap_before_next = 1;
            d->harmonic_rejected++;
            return -1;
        }
    }
    if (d->recent_med_n >= 3) {
        float med = median_small(d->recent_med, d->recent_med_n);
        if (med > 0.0f && fast_fabsf(rr - med) > 0.20f * med) {
            if (rr >= 0.38f * med && rr <= 0.62f * med) {
                d->gap_before_next = 1;
                d->harmonic_rejected++;
                return -1;
            }
            if (d->pending_out_n > 0) {
                float prev = d->pending_out[d->pending_out_n - 1];
                if (fast_fabsf(rr - prev) > 0.18f * prev) {
                    d->pending_out[0] = rr;
                    d->pending_out_n = 1;
                    d->gap_before_next = 1;
                    d->outlier_rejected++;
                    return 0;
                }
            }
            if (d->pending_out_n < 4) {
                d->pending_out[d->pending_out_n++] = rr;
            }
            if (d->pending_out_n < 4) {
                d->gap_before_next = 1;
                d->outlier_rejected++;
                return 0;
            }
            for (int i = 0; i < 4; i++) {
                uint8_t adj = 0;
                if (i > 0) {
                    float a = d->pending_out[i];
                    float b = d->pending_out[i - 1];
                    float mx = (a > b) ? a : b;
                    adj = (fast_fabsf(a - b) <= 0.20f * mx) ? 1 : 0;
                }
                dsp_push_rr(d, d->pending_out[i], adj);
                dsp_push_recent(d, d->pending_out[i]);
            }
            d->pending_out_n = 0;
            d->gap_before_next = 0;
            return 1;
        }
    }
    d->pending_out_n = 0;
    uint8_t adj = 0;
    if (!d->gap_before_next && d->rr_count > 0) {
        float prev = d->rr_list[d->rr_count - 1].rr;
        float mx = (rr > prev) ? rr : prev;
        if (fast_fabsf(rr - prev) <= 0.20f * mx) adj = 1;
    }
    dsp_push_rr(d, rr, adj);
    dsp_push_recent(d, rr);
    d->gap_before_next = 0;
    return 1;
}

static void dsp_feed_accel(struct hrv_dsp_s *d, const struct sensor_accel_s *a) {
    float mag = fast_sqrtf(a->x * a->x + a->y * a->y + a->z * a->z);
    d->acc_ring[d->acc_pos] = mag;
    d->acc_pos = (d->acc_pos + 1) % 25;
    if (d->acc_n < 25) d->acc_n++;
    if (d->acc_n >= 10) {
        float sum = 0.0f;
        for (int i = 0; i < d->acc_n; i++) sum += d->acc_ring[i];
        float mean = sum / (float)d->acc_n;
        float vsum = 0.0f;
        for (int i = 0; i < d->acc_n; i++) {
            float diff = d->acc_ring[i] - mean;
            vsum += diff * diff;
        }
        d->acc_std = fast_sqrtf(vsum / (float)d->acc_n);
        if (d->acc_std > d->acc_max) d->acc_max = d->acc_std;
        d->motion_active = (d->acc_std > MOTION_STD_THRESH) ? 1 : 0;
        if (d->motion_active) {
            d->gap_before_next = 1;
        }
    }
}

/* Feed one fused sample (ly) at hardware timestamp ts */
static void dsp_process_fused(struct hrv_dsp_s *d, float ly, uint64_t ts, uint32_t prior_hr_bpm) {
    if (d->total_samples == 0) {
        d->first_ts = ts;
    }
    d->last_ts = ts;
    d->total_samples++;

    d->y2 = d->y1; d->t2 = d->t1;
    d->y1 = d->y0; d->t1 = d->t0;
    d->y0 = ly;    d->t0 = ts;

    if (d->agc_blank_rem > 0) {
        d->agc_blank_rem--;
        d->gap_before_next = 1;
        return;
    }

    float abs_y = fast_fabsf(ly);
    /* 25 Hz tuned envelope (0.97 decay ~= 1.3 s time constant) */
    d->env = (d->env == 0.0f) ? abs_y : (0.97f * d->env + 0.03f * abs_y);

    if (!d->polarity_locked && d->total_samples >= 15) {
        if (ly > 0.0f) d->pos_skew = 0.94f * d->pos_skew + 0.06f * ly;
        else           d->neg_skew = 0.94f * d->neg_skew + 0.06f * (-ly);
        if (d->total_samples >= 50) { /* lock at 2.0 s, before 3.0 s warmup ends */
            d->polarity = (d->pos_skew >= d->neg_skew) ? 1 : -1;
            d->polarity_locked = 1;
        }
    }

    if (ts - d->first_ts < WARMUP_US || d->total_samples < 5) {
        return;
    }

    float p2 = d->y2 * (float)d->polarity;
    float p1 = d->y1 * (float)d->polarity;
    float p0 = d->y0 * (float)d->polarity;

    /* 25 Hz tuned peak gate (0.22 * env catches narrow peaks split across 40 ms samples) */
    if (p1 > p2 && p1 >= p0 && p1 > 0.22f * d->env) {
        if (d->motion_active) {
            d->motion_rejected++;
            d->gap_before_next = 1;
            return;
        }
        float denom = (p2 - 2.0f * p1 + p0);
        float delta_samples = 0.0f;
        if (fast_fabsf(denom) > 1e-6f) {
            delta_samples = 0.5f * (p2 - p0) / denom;
            if (delta_samples > 0.5f) delta_samples = 0.5f;
            if (delta_samples < -0.5f) delta_samples = -0.5f;
        }
        int64_t dt_step = (int64_t)(d->t0 - d->t2) / 2;
        if (dt_step <= 0 || dt_step > 100000) dt_step = 40000;
        uint64_t peak_ts = (uint64_t)((int64_t)d->t1 + (int64_t)(delta_samples * (float)dt_step));

        if (!d->has_last_peak) {
            d->last_peak_ts = peak_ts;
            d->has_last_peak = 1;
            d->gap_before_next = 0;
            return;
        }
        if (peak_ts <= d->last_peak_ts) return;
        float rr_ms = (float)(peak_ts - d->last_peak_ts) / 1000.0f;
        if (rr_ms < REFRACTORY_MS) return;

        int res = dsp_try_accept_rr(d, rr_ms, prior_hr_bpm);
        if (res != -1) {
            d->last_peak_ts = peak_ts;
        }
    }
}

static void dsp_compute_metrics(struct hrv_dsp_s *d) {
    d->has_metrics = 0;
    d->valid_pairs = 0;
    if (d->rr_count < 5) return;

    float sum = 0.0f;
    for (int i = 0; i < d->rr_count; i++) sum += d->rr_list[i].rr;
    float mean = sum / (float)d->rr_count;
    if (mean <= 0.0f) return;

    float var_sum = 0.0f;
    float diff_sq_sum = 0.0f;
    int nn50 = 0;
    int pairs = 0;
    for (int i = 0; i < d->rr_count; i++) {
        float dm = d->rr_list[i].rr - mean;
        var_sum += dm * dm;
        if (i > 0 && d->rr_list[i].contiguous) {
            float diff = d->rr_list[i].rr - d->rr_list[i - 1].rr;
            diff_sq_sum += diff * diff;
            if (fast_fabsf(diff) > 50.0f) nn50++;
            pairs++;
        }
    }

    d->bpm = 60000.0f / mean;
    d->sdnn = fast_sqrtf(var_sum / (float)d->rr_count);
    d->valid_pairs = pairs;
    if (pairs >= 5) {
        d->rmssd = fast_sqrtf(diff_sq_sum / (float)pairs);
        d->pnn50 = (100.0f * (float)nn50) / (float)pairs;
        d->has_metrics = 1;
    }
}

/* --- Daemon State --- */
struct daemon_ctx_s {
    int fd_offbody;
    int fd_wear_state;
    int fd_sleep;
    int fd_sleep_flag;
    int fd_hr;
    int fd_screen;
    int fd_battery;
    int fd_ppg1;
    int fd_ppg2;
    int fd_acc;
    int fd_temp;

    int is_wrist;
    int is_sleeping;
    int sleep_stage;
    int sleep_flag;
    uint32_t sys_hr_bpm;
    int screen_on;
    int is_charging;

    float temp_c;
    int has_temp;

    /* Channel mode: 1=ppgd1, 2=ppgd2, 12=coherent dual fusion */
    int ch_mode;

    /* Scheduler: 0=off, 1=smart (8m sleep / 25m awake), >1=fixed minutes */
    int sched_mode;
    int64_t next_auto_sec;

    /* Active capture */
    int running;
    int is_manual;
    int64_t start_sec;
    int64_t last_live_sec;
    int live_dirty;

    /* Pre-capture walking backoff (vigor_v1 steps + 1 s BMI270 arm-swing) */
    int presnap_done;
    int64_t presnap_wall_sec;
    uint32_t presnap_vigor_ts;
    uint32_t presnap_steps;
    uint32_t last_vigor_ts;
    uint32_t last_steps;
    uint32_t last_dstep;
    uint32_t backoff_count;

    /* Silent bt-net HTTP sync */
    char sync_ip[24];
    uint16_t sync_port;
    uint64_t last_sync_ts;
    uint64_t last_hist_ts;
    int64_t last_sync_try_sec;
    int sync_pending;
    int sync_ok;

    struct hrv_dsp_s dsp;
};

/*
 * Poll native Vela uORB event topics (verified against vela_ap.bin):
 *   - algo_off_body0 (16B): byte[8] != 0 -> ON_BODY (1), 0 -> OFF_BODY (0)
 *     (used by DeviceUsageStatus @ 0x60eab3b8)
 *   - wear_state0 (16B): u32 @ offset 8 == 1 -> ON_BODY, == 2 -> OFF_BODY
 *     (used by mi_iot_linkage / Mijia automation @ 0x60901920)
 *   - algo_sleep0 (24B): byte[0] == 3 -> SLEEPING, 5 -> SLEEPING_REAL (Mijia asleep),
 *     4 -> AWAKE (Mijia awake & DND sleep_rule leave); other values keep prior state.
 *     (used by mi_iot_linkage @ 0x60901ad4, DeviceUsageStatus @ 0x60eab2d0, sleep_rule @ 0x60eb01d0)
 * Returns bitmask: bit 0 = wrist state changed, bit 1 = sleep state changed.
 */
static int poll_event_topics(struct daemon_ctx_s *c) {
    struct algo_u64_u32_s ev;
    uint8_t obuf[16];
    uint8_t sbuf[24];
    uint8_t bbuf[32];
    uint8_t sflag;
    int prev_wrist = c->is_wrist;
    int prev_sleep = c->is_sleeping;
    int prev_chg   = c->is_charging;

    if (c->fd_offbody >= 0) {
        for (int n = 0; n < 32 && read(c->fd_offbody, obuf, sizeof(obuf)) == (int)sizeof(obuf); n++) {
            c->is_wrist = (obuf[8] != 0) ? 1 : 0;
        }
    }
    if (c->fd_wear_state >= 0) {
        for (int n = 0; n < 32 && read(c->fd_wear_state, &ev, sizeof(ev)) == (int)sizeof(ev); n++) {
            if (ev.val == 1) {
                c->is_wrist = 1;
            } else if (ev.val == 2) {
                c->is_wrist = 0;
            }
        }
    }
    if (c->fd_sleep >= 0) {
        for (int n = 0; n < 32 && read(c->fd_sleep, sbuf, sizeof(sbuf)) == (int)sizeof(sbuf); n++) {
            uint8_t st = sbuf[0];
            c->sleep_stage = (int)st;
            if (st == 3 || st == 5) {
                c->is_sleeping = 1;
            } else if (st == 4) {
                c->is_sleeping = 0;
            }
        }
    }
    if (c->fd_sleep_flag >= 0) {
        for (int n = 0; n < 32 && read(c->fd_sleep_flag, &sflag, 1) == 1; n++) {
            c->sleep_flag = (int)sflag;
        }
    }
    if (c->fd_hr >= 0) {
        for (int n = 0; n < 32 && read(c->fd_hr, &ev, sizeof(ev)) == (int)sizeof(ev); n++) {
            if (ev.val >= 35 && ev.val <= 220) c->sys_hr_bpm = ev.val;
        }
    }
    if (c->fd_screen >= 0) {
        for (int n = 0; n < 32 && read(c->fd_screen, &ev, sizeof(ev)) == (int)sizeof(ev); n++) {
            c->screen_on = (ev.val != 0) ? 1 : 0;
        }
    }

    if (c->fd_battery >= 0) {
        for (int n = 0; n < 32 && read(c->fd_battery, bbuf, sizeof(bbuf)) == (int)sizeof(bbuf); n++) {
            uint32_t online = (uint32_t)bbuf[12] | ((uint32_t)bbuf[13] << 8) |
                              ((uint32_t)bbuf[14] << 16) | ((uint32_t)bbuf[15] << 24);
            c->is_charging = (online != 0u) ? 1 : 0;
        }
    }

    int changed = 0;
    if (c->is_wrist != prev_wrist) changed |= 1;
    if (c->is_sleeping != prev_sleep) changed |= 2;
    if (c->is_charging != prev_chg) changed |= 4;
    return changed;
}

static int64_t align_next_slot(int64_t now, int64_t slot_sec, int64_t min_gap_sec) {
    if (slot_sec <= 0) return 0;
    if (now < 1700000000LL) {
        return now + ((min_gap_sec > 0) ? min_gap_sec : slot_sec);
    }
    int64_t next = ((now / slot_sec) + 1LL) * slot_sec;
    while (next - now < min_gap_sec) {
        next += slot_sec;
    }
    return next;
}

/* Schedule next automatic capture aligned to official DailyHR wall-clock grid:
 * - Smart mode: every 30 min awake (:00/:30), every 20 min asleep (:00/:20/:40),
 *   and next 10-min mark (:00/:10/...) on motion/walking/recovery backoff.
 * - Fixed modes: aligned to mode interval (backoff retries on next 10-min mark). */
static int is_smart_mode(int mode) {
    return (mode == 1 || mode == 2 || mode == 3);
}

static int64_t schedule_next_auto(const struct daemon_ctx_s *c, int64_t now, int is_backoff) {
    if (c->sched_mode == 0) return 0;
    if (is_smart_mode(c->sched_mode)) {
        if (is_backoff) {
            return align_next_slot(now, WALLCLOCK_SLOT_SEC, 480LL);
        }
        if (c->sched_mode == 2) {
            return align_next_slot(now, WALLCLOCK_SLOT_SEC,
                                   c->is_sleeping ? HIGH_SLEEP_MIN_GAP_SEC : HIGH_AWAKE_MIN_GAP_SEC);
        }
        if (c->sched_mode == 3) {
            return align_next_slot(now, WALLCLOCK_SLOT_SEC,
                                   c->is_sleeping ? ECO_SLEEP_MIN_GAP_SEC : ECO_AWAKE_MIN_GAP_SEC);
        }
        return align_next_slot(now, WALLCLOCK_SLOT_SEC,
                               c->is_sleeping ? SMART_SLEEP_MIN_GAP_SEC : SMART_AWAKE_MIN_GAP_SEC);
    }
    int64_t slot = (int64_t)c->sched_mode * 60LL;
    if (is_backoff) {
        int64_t bslot = (slot < WALLCLOCK_SLOT_SEC) ? slot : WALLCLOCK_SLOT_SEC;
        return align_next_slot(now, bslot, (bslot > 120LL) ? (bslot - 120LL) : 60LL);
    }
    int64_t min_gap = (slot > 120LL) ? (slot - 120LL) : 60LL;
    return align_next_slot(now, slot, min_gap);
}

static uint32_t read_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Howard Hinnant civil-from-days: format /data/fitness/view/vigor/YYYYMMDD_vigor_v1 */
static void format_vigor_path(int64_t day_num, char *out, int cap) {
    int64_t z = day_num + 719468LL;
    int64_t era = (z >= 0 ? z : z - 146096LL) / 146097LL;
    uint32_t doe = (uint32_t)(z - era * 146097LL);
    uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    int64_t y = (int64_t)yoe + era * 400LL;
    uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    uint32_t mp = (5u * doy + 2u) / 153u;
    uint32_t d = doy - (153u * mp + 2u) / 5u + 1u;
    uint32_t m = mp + (mp < 10u ? 3u : (uint32_t)(-9));
    if (m <= 2u) y += 1;

    struct sbuf_s b = { out, 0, cap };
    sb_str(&b, VIGOR_DIR);
    sb_ch(&b, (char)('0' + ((y / 1000) % 10)));
    sb_ch(&b, (char)('0' + ((y / 100) % 10)));
    sb_ch(&b, (char)('0' + ((y / 10) % 10)));
    sb_ch(&b, (char)('0' + (y % 10)));
    sb_ch(&b, (char)('0' + (m / 10u)));
    sb_ch(&b, (char)('0' + (m % 10u)));
    sb_ch(&b, (char)('0' + (d / 10u)));
    sb_ch(&b, (char)('0' + (d % 10u)));
    sb_str(&b, "_vigor_v1");
    b.buf[b.pos] = '\0';
}

/* Zero-power read of daily steps from /data/fitness/view/vigor/YYYYMMDD_vigor_v1
 * Verified on o65m FW 3.110.078: offset 0x08 = u32 vigor_ts, offset 0x18 = u32 steps. */
static int read_daily_steps(int64_t now, uint32_t *steps_out, uint32_t *vigor_ts_out) {
    if (now < 1700000000LL) return 0;
    int64_t local_day = (now + 28800LL) / 86400LL;
    int64_t candidates[3] = { local_day, now / 86400LL, local_day - 1LL };
    char path[64];
    uint8_t hdr[32];

    for (int i = 0; i < 3; i++) {
        if (i > 0 && candidates[i] == candidates[i - 1]) continue;
        format_vigor_path(candidates[i], path, (int)sizeof(path));
        int fd = open(path, O_RDONLY | O_CLOEXEC, NULL);
        if (fd < 0) continue;
        int n = read(fd, hdr, sizeof(hdr));
        close(fd);
        if (n >= 28) {
            uint32_t vts = read_le32(hdr + 8);
            uint32_t stp = read_le32(hdr + 24);
            if (vts >= 1700000000u && stp <= 250000u) {
                *steps_out = stp;
                *vigor_ts_out = vts;
                return 1;
            }
        }
    }
    return 0;
}

static void take_step_presnap(struct daemon_ctx_s *c, int64_t now) {
    uint32_t stp = 0u, vts = 0u;
    if (read_daily_steps(now, &stp, &vts)) {
        c->presnap_steps = stp;
        c->presnap_vigor_ts = vts;
        c->presnap_wall_sec = now;
        c->last_steps = stp;
        c->last_vigor_ts = vts;
    }
    c->presnap_done = 1;
}

/* Analyze 1.0 s of 25 Hz BMI270 accel magnitudes for rhythmic natural arm-swing */
static int analyze_walking_accel(const float *mags, int n, float *std_out, int *cross_out) {
    if (n < 10) {
        if (std_out) *std_out = 0.0f;
        if (cross_out) *cross_out = 0;
        return 0;
    }
    float sum = 0.0f;
    for (int i = 0; i < n; i++) sum += mags[i];
    float mean = sum / (float)n;

    float vsum = 0.0f;
    int cross = 0;
    int state = 0;
    for (int i = 0; i < n; i++) {
        float d = mags[i] - mean;
        vsum += d * d;
        if (d > WALK_ACC_HYST) {
            if (state == -1) cross++;
            state = 1;
        } else if (d < -WALK_ACC_HYST) {
            if (state == 1) cross++;
            state = -1;
        }
    }
    float sd = fast_sqrtf(vsum / (float)n);
    if (std_out) *std_out = sd;
    if (cross_out) *cross_out = cross;
    return ((sd >= WALK_ACC_STD_THRESH && cross >= WALK_ACC_MIN_CROSS) ||
            sd >= WALK_ACC_STD_STRONG) ? 1 : 0;
}

/* Probe 1.0 s of 25 Hz BMI270 accel; returns 1 if walking rhythm detected,
 * and outputs 1 s magnitude std via std_out (keeps PPG LEDs completely OFF). */
static int probe_accel_1s(float *std_out) {
    if (std_out) *std_out = 0.0f;
    int fd = open(ACC_DEV, O_RDONLY | O_NONBLOCK | O_CLOEXEC, NULL);
    if (fd < 0) return 0;

    struct sensor_accel_s tmp[16];
    for (int d = 0; d < 16; d++) {
        if (read(fd, tmp, sizeof(tmp)) <= 0) break;
    }

    float mags[48];
    int n = 0;
    for (int tick = 0; tick < 5; tick++) {
        usleep(200000u);
        int nr = read(fd, tmp, sizeof(tmp));
        if (nr >= (int)sizeof(struct sensor_accel_s)) {
            int k = nr / (int)sizeof(struct sensor_accel_s);
            for (int i = 0; i < k && n < 48; i++) {
                float x = tmp[i].x, y = tmp[i].y, z = tmp[i].z;
                mags[n++] = fast_sqrtf(x * x + y * y + z * z);
            }
        }
    }
    close(fd);
    return analyze_walking_accel(mags, n, std_out, NULL);
}

/* Pre-capture accuracy gate (keeps PPG LEDs OFF on motion/walking/recovery):
 *   0 = clean, proceed to capture
 *   1 = skip_walk    (active walking / rhythmic arm-swing)
 *   2 = skip_recover (post-walk recovery cooldown: >80 steps in <=3 min)
 *   3 = skip_motion  (daytime wrist not stationary or nighttime bed rollover) */
static int check_pre_capture_gate(struct daemon_ctx_s *c, int64_t now) {
    float acc_sd = 0.0f;

    if (c->is_sleeping) {
        /* Nighttime: skip only on active bed-rollover / arousal motion */
        (void)probe_accel_1s(&acc_sd);
        if (acc_sd >= SLEEP_TURN_ACC_STD_THRESH) {
            return 3;
        }
        return 0;
    }

    uint32_t cur_steps = 0u, cur_vts = 0u;
    int have_steps = read_daily_steps(now, &cur_steps, &cur_vts);
    int walking_steps = 0;
    int recover_steps = 0;

    if (have_steps) {
        uint32_t ref_steps = cur_steps;
        uint32_t ref_vts = cur_vts;
        int has_ref = 0;
        if (c->presnap_wall_sec > 0 && now - c->presnap_wall_sec <= 360LL &&
            cur_steps >= c->presnap_steps) {
            ref_steps = c->presnap_steps;
            ref_vts = c->presnap_vigor_ts;
            has_ref = 1;
        } else if (c->last_vigor_ts > 0 && cur_steps >= c->last_steps) {
            ref_steps = c->last_steps;
            ref_vts = c->last_vigor_ts;
            has_ref = 1;
        }

        uint32_t dstep = has_ref ? (cur_steps - ref_steps) : 0u;
        uint32_t dt_v = (has_ref && cur_vts > ref_vts) ? (cur_vts - ref_vts) : 0u;

        c->last_steps = cur_steps;
        c->last_vigor_ts = cur_vts;
        c->last_dstep = dstep;

        uint32_t rec_thresh = (c->sched_mode == 3) ? ECO_RECOVER_STEP_THRESH : RECOVER_STEP_DELTA_THRESH;
        if (has_ref && dstep > rec_thresh && dt_v <= 180u) {
            recover_steps = 1;
        }
        if (has_ref && dstep > WALK_STEP_DELTA_THRESH) {
            if (dt_v <= 360u) {
                walking_steps = 1;
            } else if ((uint64_t)dstep * 60ULL > (uint64_t)WALK_STEP_DELTA_THRESH * (uint64_t)dt_v) {
                walking_steps = 1;
            }
        }
    }

    /* Post-exercise/walk sympathetic recovery cooldown: zero accel probe needed */
    if (recover_steps) {
        return 2;
    }

    /* Unconditional daytime 1 s static BMI270 pre-check (tier-calibrated threshold) */
    float static_thresh = (c->sched_mode == 2) ? HIGH_ACC_STD_THRESH :
                          (c->sched_mode == 3) ? ECO_ACC_STD_THRESH  : STATIC_ACC_STD_THRESH;
    int is_walk_acc = probe_accel_1s(&acc_sd);
    if (is_walk_acc || (walking_steps && acc_sd >= static_thresh)) {
        return 1;
    }
    if (acc_sd >= static_thresh) {
        return 3;
    }
    return 0;
}

static void write_live_json(struct daemon_ctx_s *c, int64_t now, const char *status) {
    char buf[544];
    struct sbuf_s b = { buf, 0, (int)sizeof(buf) };
    int elapsed = c->running ? (int)(now - c->start_sec) : 0;
    if (elapsed < 0) elapsed = 0;
    if (elapsed > DURATION_SEC) elapsed = DURATION_SEC;

    uint32_t raw_show = (c->ch_mode == 2) ? c->dsp.ch2.last_raw : c->dsp.ch1.last_raw;

    sb_str(&b, "{\"st\":\""); sb_str(&b, status);
    sb_str(&b, "\",\"run\":"); sb_i32(&b, c->running);
    sb_str(&b, ",\"sec\":"); sb_i32(&b, elapsed);
    sb_str(&b, ",\"ch\":"); sb_i32(&b, c->ch_mode);
    sb_str(&b, ",\"wrist\":"); sb_i32(&b, c->is_wrist);
    sb_str(&b, ",\"chg\":"); sb_i32(&b, c->is_charging);
    sb_str(&b, ",\"slp\":"); sb_i32(&b, c->is_sleeping);
    sb_str(&b, ",\"slp_s\":"); sb_i32(&b, c->sleep_stage);
    sb_str(&b, ",\"slp_f\":"); sb_i32(&b, c->sleep_flag);
    sb_str(&b, ",\"mode\":"); sb_i32(&b, c->sched_mode);
    sb_str(&b, ",\"beats\":"); sb_i32(&b, c->dsp.rr_count);
    sb_str(&b, ",\"pairs\":"); sb_i32(&b, c->dsp.valid_pairs);
    sb_str(&b, ",\"raw\":"); sb_u64(&b, raw_show);
    sb_str(&b, ",\"a1\":"); sb_i32(&b, (int32_t)c->dsp.ch1.env);
    sb_str(&b, ",\"a2\":"); sb_i32(&b, (int32_t)c->dsp.ch2.env);
    sb_str(&b, ",\"c12\":"); sb_i32(&b, c->dsp.ch2_sign);
    sb_str(&b, ",\"agc\":"); sb_u64(&b, c->dsp.agc_changes);
    sb_str(&b, ",\"mot\":"); sb_u64(&b, c->dsp.motion_rejected);
    sb_str(&b, ",\"out\":"); sb_u64(&b, c->dsp.outlier_rejected);
    sb_str(&b, ",\"acc_max\":"); sb_f2(&b, c->dsp.acc_max);
    if (c->dsp.has_metrics) {
        sb_str(&b, ",\"rmssd\":"); sb_f1(&b, c->dsp.rmssd);
        sb_str(&b, ",\"sdnn\":");  sb_f1(&b, c->dsp.sdnn);
        sb_str(&b, ",\"pnn50\":"); sb_f1(&b, c->dsp.pnn50);
        sb_str(&b, ",\"bpm\":");   sb_f1(&b, c->dsp.bpm);
    }
    if (c->has_temp) {
        sb_str(&b, ",\"temp\":"); sb_f2(&b, c->temp_c);
    }
    sb_str(&b, ",\"steps\":"); sb_u64(&b, c->last_steps);
    sb_str(&b, ",\"dstep\":"); sb_u64(&b, c->last_dstep);
    sb_str(&b, ",\"bo\":"); sb_u64(&b, c->backoff_count);
    sb_str(&b, ",\"next\":"); sb_u64(&b, (c->next_auto_sec > 0) ? (uint64_t)c->next_auto_sec : 0ULL);
    sb_str(&b, ",\"sync_ok\":"); sb_i32(&b, c->sync_ok);
    sb_str(&b, ",\"sync_ts\":"); sb_u64(&b, c->last_sync_ts);
    sb_str(&b, ",\"ts\":"); sb_u64(&b, (uint64_t)now);
    sb_str(&b, "}\n");
    c->live_dirty = write_file_trunc(LIVE_PATH, buf, b.pos) ? 0 : 1;
}

/* Returns: 1 = saved, 0 = skipped (low quality), -1 = file write failed */
static int save_history_record(struct daemon_ctx_s *c, int64_t now) {
    if (!c->dsp.has_metrics || c->dsp.rr_count < MIN_VALID_BEATS || c->dsp.valid_pairs < MIN_VALID_PAIRS) {
        return 0;
    }
    char buf[384];
    struct sbuf_s b = { buf, 0, (int)sizeof(buf) };
    sb_str(&b, "{\"ts\":"); sb_u64(&b, (uint64_t)now);
    sb_str(&b, ",\"ch\":"); sb_i32(&b, c->ch_mode);
    sb_str(&b, ",\"rmssd\":"); sb_f1(&b, c->dsp.rmssd);
    sb_str(&b, ",\"sdnn\":");  sb_f1(&b, c->dsp.sdnn);
    sb_str(&b, ",\"pnn50\":"); sb_f1(&b, c->dsp.pnn50);
    sb_str(&b, ",\"bpm\":");   sb_f1(&b, c->dsp.bpm);
    sb_str(&b, ",\"beats\":"); sb_i32(&b, c->dsp.rr_count);
    sb_str(&b, ",\"pairs\":"); sb_i32(&b, c->dsp.valid_pairs);
    sb_str(&b, ",\"a1\":");    sb_i32(&b, (int32_t)c->dsp.ch1.env);
    sb_str(&b, ",\"a2\":");    sb_i32(&b, (int32_t)c->dsp.ch2.env);
    sb_str(&b, ",\"c12\":");   sb_i32(&b, c->dsp.ch2_sign);
    sb_str(&b, ",\"slp\":");   sb_i32(&b, c->is_sleeping);
    sb_str(&b, ",\"slp_s\":"); sb_i32(&b, c->sleep_stage);
    sb_str(&b, ",\"slp_f\":"); sb_i32(&b, c->sleep_flag);
    sb_str(&b, ",\"man\":");   sb_i32(&b, c->is_manual);
    sb_str(&b, ",\"agc\":");   sb_u64(&b, c->dsp.agc_changes);
    sb_str(&b, ",\"mot\":");   sb_u64(&b, c->dsp.motion_rejected);
    sb_str(&b, ",\"out\":");   sb_u64(&b, c->dsp.outlier_rejected);
    sb_str(&b, ",\"acc_max\":"); sb_f2(&b, c->dsp.acc_max);
    if (c->has_temp) {
        sb_str(&b, ",\"temp\":"); sb_f2(&b, c->temp_c);
    }
    sb_str(&b, "}\n");
    if (!append_file(HIST_PATH, buf, b.pos)) {
        return -1;
    }
    c->last_hist_ts = (uint64_t)now;
    c->sync_pending = 1;
    return 1;
}


/* --- Silent bt-net HTTP Sync Engine --- */
static char g_hist_read_buf[4096];
static char g_post_body[3584];
static char g_http_pkt[4096];

static uint64_t parse_u64_str(const char *s) {
    uint64_t v = 0;
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    while (*s >= '0' && *s <= '9') {
        v = v * 10ULL + (uint64_t)(*s - '0');
        s++;
    }
    return v;
}

static uint64_t extract_json_ts(const char *line, int len) {
    for (int i = 0; i + 5 < len; i++) {
        if (line[i] == '"' && line[i+1] == 't' && line[i+2] == 's' &&
            line[i+3] == '"' && line[i+4] == ':') {
            int j = i + 5;
            uint64_t v = 0;
            while (j < len && line[j] >= '0' && line[j] <= '9') {
                v = v * 10ULL + (uint64_t)(line[j] - '0');
                j++;
            }
            return v;
        }
    }
    return 0;
}

static int parse_host_port(const char *txt, char *ip_out, int ip_cap, uint16_t *port_out) {
    int i = 0;
    while (txt[i] == ' ' || txt[i] == '\r' || txt[i] == '\n') i++;
    int j = 0;
    while (txt[i] && txt[i] != ':' && txt[i] != '\r' && txt[i] != '\n' && txt[i] != ' ') {
        if (j < ip_cap - 1) ip_out[j++] = txt[i];
        i++;
    }
    ip_out[j] = '\0';
    if (j < 7) return 0;
    uint16_t port = 8765;
    if (txt[i] == ':') {
        uint64_t p = parse_u64_str(txt + i + 1);
        if (p > 0 && p <= 65535) port = (uint16_t)p;
    }
    *port_out = port;
    return 1;
}

static void copy_file_if_missing(const char *dst, const char *src) {
    int fd_dst = open(dst, O_RDONLY, NULL);
    if (fd_dst >= 0) {
        close(fd_dst);
        return;
    }
    int fd_src = open(src, O_RDONLY, NULL);
    if (fd_src < 0) return;
    fd_dst = open(dst, O_WRONLY | O_CREAT | O_TRUNC, NULL);
    if (fd_dst < 0) {
        close(fd_src);
        return;
    }
    for (;;) {
        int n = read(fd_src, g_hist_read_buf, sizeof(g_hist_read_buf));
        if (n <= 0) break;
        int off = 0;
        while (off < n) {
            int w = write(fd_dst, g_hist_read_buf + off, (uint32_t)(n - off));
            if (w <= 0) break;
            off += w;
        }
    }
    close(fd_dst);
    close(fd_src);
}

static void migrate_legacy_data(void) {
    copy_file_if_missing(HIST_PATH, LEGACY_HIST_PATH);
    copy_file_if_missing(SYNC_TGT_PATH, LEGACY_SYNC_TGT_PATH);
    copy_file_if_missing(SYNC_TS_PATH, LEGACY_SYNC_TS_PATH);
}

static void load_sync_config(struct daemon_ctx_s *c) {
    char buf[64];
    int fd = open(SYNC_TGT_PATH, O_RDONLY, NULL);
    if (fd >= 0) {
        int n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n > 0) {
            buf[n] = '\0';
            if (!parse_host_port(buf, c->sync_ip, sizeof(c->sync_ip), &c->sync_port)) {
                c->sync_ip[0] = '\0';
            }
        }
    }
    fd = open(SYNC_TS_PATH, O_RDONLY, NULL);
    if (fd >= 0) {
        int n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n > 0) {
            buf[n] = '\0';
            c->last_sync_ts = parse_u64_str(buf);
        }
    }
}

static void save_sync_cursor(uint64_t ts) {
    char buf[32];
    struct sbuf_s b = { buf, 0, (int)sizeof(buf) };
    sb_u64(&b, ts);
    sb_ch(&b, '\n');
    write_file_trunc(SYNC_TS_PATH, buf, b.pos);
}

static int http_post_daemon_sync(const char *ip, uint16_t port, const char *body, int body_len) {
    uint32_t addr = inet_addr(ip);
    if (addr == 0xffffffffU) return -1;

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) return -1;

    struct nuttx_timeval_s tv;
    tv.tv_sec = 3;
    tv.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct sockaddr_in_nuttx sa;
    uint8_t *z = (uint8_t *)&sa;
    for (uint32_t i = 0; i < sizeof(sa); i++) z[i] = 0;
    sa.sin_family = AF_INET;
    sa.sin_port = (uint16_t)((port >> 8) | (port << 8));
    sa.sin_addr = addr;

    if (connect(sock, &sa, sizeof(sa)) < 0) {
        close(sock);
        return -1;
    }

    struct sbuf_s hdr = { g_http_pkt, 0, (int)sizeof(g_http_pkt) };
    sb_str(&hdr, "POST /hrv-export/daemon-sync HTTP/1.1\r\nHost: ");
    sb_str(&hdr, ip);
    sb_str(&hdr, ":"); sb_u64(&hdr, port);
    sb_str(&hdr, "\r\nContent-Type: application/json\r\nContent-Length: ");
    sb_i32(&hdr, body_len);
    sb_str(&hdr, "\r\nConnection: close\r\n\r\n");

    int off = 0;
    while (off < hdr.pos) {
        int s = send(sock, g_http_pkt + off, (uint32_t)(hdr.pos - off), 0);
        if (s <= 0) { close(sock); return -1; }
        off += s;
    }
    off = 0;
    while (off < body_len) {
        int s = send(sock, body + off, (uint32_t)(body_len - off), 0);
        if (s <= 0) { close(sock); return -1; }
        off += s;
    }

    char resp[128];
    int rn = recv(sock, resp, sizeof(resp) - 1, 0);
    close(sock);
    if (rn <= 12) return -1;
    resp[rn] = '\0';
    for (int i = 0; i + 11 < rn; i++) {
        if (resp[i] == 'H' && resp[i+1] == 'T' && resp[i+2] == 'T' && resp[i+3] == 'P') {
            if (resp[i+9] == '2' && resp[i+10] == '0' && resp[i+11] == '0') {
                return 0;
            }
            return -1;
        }
    }
    return -1;
}

static void try_sync_history(struct daemon_ctx_s *c, int64_t now) {
    if (c->sync_ip[0] == '\0' || c->running) return;
    c->last_sync_try_sec = now;

    for (int batch = 0; batch < 4; batch++) {
        int fd = open(HIST_PATH, O_RDONLY, NULL);
        if (fd < 0) {
            c->sync_pending = 0;
            return;
        }
        struct sbuf_s body = { g_post_body, 0, (int)sizeof(g_post_body) };
        sb_str(&body, "{\"device\":\"o65m\",\"records\":[");

        int count = 0;
        uint64_t max_ts = c->last_sync_ts;
        char line[512];
        int lpos = 0;
        int carry = 0;
        int done = 0;

        while (!done) {
            int n = read(fd, g_hist_read_buf, sizeof(g_hist_read_buf));
            if (n <= 0) break;
            for (int i = 0; i < n; i++) {
                char ch = g_hist_read_buf[i];
                if (ch == '\n') {
                    if (lpos > 2 && line[0] == '{') {
                        uint64_t ts = extract_json_ts(line, lpos);
                        if (ts > c->last_sync_ts) {
                            if (body.pos + lpos + 8 >= body.cap) {
                                done = 1;
                                break;
                            }
                            if (count > 0) sb_ch(&body, ',');
                            for (int k = 0; k < lpos; k++) sb_ch(&body, line[k]);
                            count++;
                            if (ts > max_ts) max_ts = ts;
                            if (count >= 10) {
                                done = 1;
                                break;
                            }
                        }
                    }
                    lpos = 0;
                    carry = 0;
                } else if (ch != '\r') {
                    if (lpos < (int)sizeof(line) - 1) line[lpos++] = ch;
                    carry = 1;
                }
            }
        }
        if (!done && carry && lpos > 2 && line[0] == '{') {
            uint64_t ts = extract_json_ts(line, lpos);
            if (ts > c->last_sync_ts && body.pos + lpos + 8 < body.cap) {
                if (count > 0) sb_ch(&body, ',');
                for (int k = 0; k < lpos; k++) sb_ch(&body, line[k]);
                count++;
                if (ts > max_ts) max_ts = ts;
            }
        }
        close(fd);

        if (count == 0) {
            c->sync_pending = 0;
            return;
        }
        sb_str(&body, "]}");

        if (http_post_daemon_sync(c->sync_ip, c->sync_port, g_post_body, body.pos) == 0) {
            c->last_sync_ts = max_ts;
            c->sync_ok = 1;
            save_sync_cursor(max_ts);
            if (count < 10) {
                c->sync_pending = 0;
                break;
            }
        } else {
            c->sync_ok = 0;
            break;
        }
    }
    write_live_json(c, now, "idle");
}

static void stop_capture(struct daemon_ctx_s *c, int64_t now, int save_res, const char *status, int is_backoff) {
    if (c->fd_ppg1 >= 0) { close(c->fd_ppg1); c->fd_ppg1 = -1; }
    if (c->fd_ppg2 >= 0) { close(c->fd_ppg2); c->fd_ppg2 = -1; }
    if (c->fd_acc  >= 0) { close(c->fd_acc);  c->fd_acc  = -1; }
    if (c->fd_temp >= 0) { close(c->fd_temp); c->fd_temp = -1; }
    if (c->fd_hr   >= 0) { close(c->fd_hr);   c->fd_hr   = -1; }
    c->running = 0;
    if (save_res) {
        dsp_compute_metrics(&c->dsp);
        int save_rc = save_history_record(c, now);
        if (save_rc == 0) {
            status = "done_low_quality";
        } else if (save_rc < 0) {
            status = "hist_write_err";
        }
    }
    c->presnap_done = 0;
    c->next_auto_sec = schedule_next_auto(c, now, is_backoff);
    write_live_json(c, now, status);
}

static void start_capture(struct daemon_ctx_s *c, int64_t now, int is_manual) {
    if (c->running) return;
    if (!is_manual) {
        c->presnap_done = 0;
        if (c->is_charging) {
            c->next_auto_sec = schedule_next_auto(c, now, 0);
            write_live_json(c, now, "skip_charging");
            return;
        }
        if (!c->is_wrist) {
            c->next_auto_sec = schedule_next_auto(c, now, 0);
            write_live_json(c, now, "skip_off_wrist");
            return;
        }
        int gate = check_pre_capture_gate(c, now);
        if (gate != 0) {
            const char *st = (gate == 1) ? "skip_walk" :
                             (gate == 2) ? "skip_recover" : "skip_motion";
            c->backoff_count++;
            c->next_auto_sec = schedule_next_auto(c, now, 1);
            write_live_json(c, now, st);
            return;
        }
    }
    if (c->ch_mode == 1 || c->ch_mode == 12) {
        c->fd_ppg1 = open(PPG1_DEV, O_RDONLY | O_NONBLOCK | O_CLOEXEC, NULL);
    }
    if (c->ch_mode == 2 || c->ch_mode == 12) {
        c->fd_ppg2 = open(PPG2_DEV, O_RDONLY | O_NONBLOCK | O_CLOEXEC, NULL);
    }
    if (c->fd_ppg1 < 0 && c->fd_ppg2 < 0) {
        if (!is_manual) {
            c->next_auto_sec = now + 600LL;
        }
        write_live_json(c, now, "ppg_open_err");
        return;
    }
    c->fd_acc = open(ACC_DEV, O_RDONLY | O_NONBLOCK | O_CLOEXEC, NULL);
    c->fd_temp = open(TEMP_DEV, O_RDONLY | O_NONBLOCK | O_CLOEXEC, NULL);
    c->fd_hr = open(HR_DEV, O_RDONLY | O_NONBLOCK | O_CLOEXEC, NULL);
    c->has_temp = 0;
    c->temp_c = 0.0f;
    dsp_reset(&c->dsp);
    c->running = 1;
    c->is_manual = is_manual;
    c->start_sec = now;
    c->last_live_sec = now;
    write_live_json(c, now, is_manual ? "manual_run" : "auto_run");
}

static void check_commands(struct daemon_ctx_s *c, int64_t now) {
    int fd = open(CMD_PATH, O_RDONLY, NULL);
    if (fd < 0) return;
    char cmd[64];
    int n = read(fd, cmd, sizeof(cmd) - 1);
    close(fd);
    unlink(CMD_PATH);
    if (n <= 0) return;
    cmd[n] = '\0';

    if (str_eq_prefix(cmd, "start")) {
        start_capture(c, now, 1);
    } else if (str_eq_prefix(cmd, "stop")) {
        if (c->running) stop_capture(c, now, 0, "stopped", 0);
    } else if (str_eq_prefix(cmd, "ch:12")) {
        c->ch_mode = 12;
        write_live_json(c, now, c->running ? "manual_run" : "idle");
    } else if (str_eq_prefix(cmd, "ch:1")) {
        c->ch_mode = 1;
        write_live_json(c, now, c->running ? "manual_run" : "idle");
    } else if (str_eq_prefix(cmd, "ch:2")) {
        c->ch_mode = 2;
        write_live_json(c, now, c->running ? "manual_run" : "idle");
    } else if (str_eq_prefix(cmd, "mode:smart")) {
        c->sched_mode = 1;
        c->presnap_done = 0;
        c->next_auto_sec = align_next_slot(now, WALLCLOCK_SLOT_SEC, 60LL);
        write_live_json(c, now, "idle");
    } else if (str_eq_prefix(cmd, "mode:high")) {
        c->sched_mode = 2;
        c->presnap_done = 0;
        c->next_auto_sec = align_next_slot(now, WALLCLOCK_SLOT_SEC, 60LL);
        write_live_json(c, now, "idle");
    } else if (str_eq_prefix(cmd, "mode:eco")) {
        c->sched_mode = 3;
        c->presnap_done = 0;
        c->next_auto_sec = align_next_slot(now, WALLCLOCK_SLOT_SEC, 60LL);
        write_live_json(c, now, "idle");
    } else if (str_eq_prefix(cmd, "mode:off")) {
        c->sched_mode = 0;
        c->presnap_done = 0;
        c->next_auto_sec = 0;
        write_live_json(c, now, "idle");
    } else if (str_eq_prefix(cmd, "mode:5")) {
        c->sched_mode = 5;
        c->presnap_done = 0;
        c->next_auto_sec = align_next_slot(now, 300LL, 60LL);
        write_live_json(c, now, "idle");
    } else if (str_eq_prefix(cmd, "mode:10")) {
        c->sched_mode = 10;
        c->presnap_done = 0;
        c->next_auto_sec = align_next_slot(now, 600LL, 60LL);
        write_live_json(c, now, "idle");
    } else if (str_eq_prefix(cmd, "mode:15")) {
        c->sched_mode = 15;
        c->presnap_done = 0;
        c->next_auto_sec = align_next_slot(now, 900LL, 60LL);
        write_live_json(c, now, "idle");
    } else if (str_eq_prefix(cmd, "mode:30")) {
        c->sched_mode = 30;
        c->presnap_done = 0;
        c->next_auto_sec = align_next_slot(now, 1800LL, 60LL);
        write_live_json(c, now, "idle");
    } else if (str_eq_prefix(cmd, "sync:off")) {
        c->sync_ip[0] = '\0';
        unlink(SYNC_TGT_PATH);
        write_live_json(c, now, c->running ? "manual_run" : "idle");
    } else if (str_eq_prefix(cmd, "sync:now")) {
        c->sync_pending = 1;
        c->last_sync_try_sec = 0;
        if (!c->running) try_sync_history(c, now);
    } else if (str_eq_prefix(cmd, "sync:resend")) {
        c->last_sync_ts = 0;
        c->sync_ok = 0;
        write_file_trunc(SYNC_TS_PATH, "0\n", 2);
        if (cmd[11] == ':' && parse_host_port(cmd + 12, c->sync_ip, sizeof(c->sync_ip), &c->sync_port)) {
            char tbuf[36];
            struct sbuf_s tb = { tbuf, 0, (int)sizeof(tbuf) };
            sb_str(&tb, c->sync_ip); sb_ch(&tb, ':'); sb_u64(&tb, c->sync_port); sb_ch(&tb, '\n');
            write_file_trunc(SYNC_TGT_PATH, tbuf, tb.pos);
        }
        c->sync_pending = 1;
        c->last_sync_try_sec = 0;
        write_live_json(c, now, c->running ? "manual_run" : "idle");
        if (!c->running) try_sync_history(c, now);
    } else if (str_eq_prefix(cmd, "sync:")) {
        if (parse_host_port(cmd + 5, c->sync_ip, sizeof(c->sync_ip), &c->sync_port)) {
            char tbuf[36];
            struct sbuf_s tb = { tbuf, 0, (int)sizeof(tbuf) };
            sb_str(&tb, c->sync_ip); sb_ch(&tb, ':'); sb_u64(&tb, c->sync_port); sb_ch(&tb, '\n');
            write_file_trunc(SYNC_TGT_PATH, tbuf, tb.pos);
            c->sync_pending = 1;
            c->last_sync_try_sec = 0;
            if (!c->running) try_sync_history(c, now);
        }
    }
}

static void idle_wait_events(const struct daemon_ctx_s *c, int64_t now) {
    /*
     * When screen is OFF, sleep with ZERO periodic AP wakeups via single-fd
     * NuttX poll() on /dev/uorb/screen_status0 (same verified pattern as
     * canopus_store_bridge.c, debug_agent.c, and ui_boost.c), waking only on
     * screen-on or the next aligned DailyHR piggyback capture slot.
     * Multi-fd poll() on sensor latched uORB nodes remains intentionally unused.
     */
    int64_t wake_target = c->next_auto_sec;
    if (wake_target > 0 && !c->presnap_done && !c->is_sleeping && c->is_wrist && !c->is_charging) {
        int64_t presnap_at = wake_target - WALK_PRESNAP_LEAD_SEC;
        if (presnap_at > now) {
            wake_target = presnap_at;
        } else {
            return; /* take 1-min step snapshot immediately */
        }
    }

    if (!c->screen_on && c->fd_screen >= 0) {
        int timeout_ms = -1;
        if (wake_target > 0) {
            int64_t rem_s = wake_target - now;
            if (rem_s <= 0) return;
            if (rem_s > 3600LL) rem_s = 3600LL;
            timeout_ms = (int)(rem_s * 1000LL);
        }
        struct nuttx_pollfd pfd;
        pfd.fd = c->fd_screen;
        pfd.events = NUTTX_POLLIN;
        pfd.revents = 0u;
        pfd.arg = 0u;
        pfd.cb = 0u;
        pfd.priv = 0u;
        int rc = poll(&pfd, 1u, timeout_ms);
        if (rc < 0) {
            usleep(15000u * 1000u);
        }
        return;
    }

    uint32_t sleep_ms;
    if (c->screen_on) {
        sleep_ms = 500u;
    } else if (!c->is_wrist || c->is_charging || c->is_sleeping) {
        sleep_ms = 15000u;
    } else {
        sleep_ms = 5000u;
    }
    if (wake_target > 0) {
        int64_t rem_s = wake_target - now;
        if (rem_s <= 0) return;
        if (rem_s * 1000LL < (int64_t)sleep_ms) {
            sleep_ms = (uint32_t)(rem_s * 1000LL);
        }
    }
    usleep(sleep_ms * 1000u);
}

static struct daemon_ctx_s g_ctx;
static struct sensor_ppgd_s g_b1[16];
static struct sensor_ppgd_s g_b2[16];
static struct sensor_accel_s g_acc_batch[16];

int main(void) {
    #define ctx g_ctx
    uint8_t *z = (uint8_t *)&ctx;
    for (uint32_t i = 0; i < sizeof(ctx); i++) z[i] = 0;

    ctx.fd_offbody    = open(OFFBODY_DEV,    O_RDONLY | O_NONBLOCK | O_CLOEXEC, NULL);
    ctx.fd_wear_state = open(WEAR_STATE_DEV, O_RDONLY | O_NONBLOCK | O_CLOEXEC, NULL);
    ctx.fd_sleep      = open(SLEEP_DEV,      O_RDONLY | O_NONBLOCK | O_CLOEXEC, NULL);
    ctx.fd_sleep_flag = open(SLEEP_FLAG_DEV, O_RDONLY | O_NONBLOCK | O_CLOEXEC, NULL);
    ctx.fd_hr         = -1; /* opened on-demand during 60s capture only to keep Sensor Hub asleep */
    ctx.fd_screen     = open(SCREEN_DEV,     O_RDONLY | O_NONBLOCK | O_CLOEXEC, NULL);
    ctx.fd_battery    = open(BATTERY_DEV,    O_RDONLY | O_NONBLOCK | O_CLOEXEC, NULL);
    ctx.fd_ppg1       = -1;
    ctx.fd_ppg2       = -1;
    ctx.fd_acc        = -1;
    ctx.fd_temp       = -1;

    ctx.is_wrist = 1;
    ctx.ch_mode = 1;     /* default: single-channel PPG (low power; ch:12 enables dual fusion) */
    ctx.sched_mode = 3;  /* default: eco (30m sleep / 60m awake, 10-min DailyHR grid piggyback) */
    migrate_legacy_data();
    load_sync_config(&ctx);
    ctx.sync_pending = 1; /* check unsynced backlog once after boot */
    poll_event_topics(&ctx); /* hydrate cached native wrist/sleep state on startup */
    int64_t now = time(NULL);
    read_daily_steps(now, &ctx.last_steps, &ctx.last_vigor_ts);
    ctx.next_auto_sec = (ctx.sched_mode > 0) ? align_next_slot(now, WALLCLOCK_SLOT_SEC, 60LL) : 0;
    write_live_json(&ctx, now, "idle");
    unlink(HRV_LOADING_PATH); /* clear u.sh anti-bootloop guard after clean startup */

    struct sensor_ppgd_s *b1 = g_b1;
    struct sensor_ppgd_s *b2 = g_b2;
    struct sensor_accel_s *acc_batch = g_acc_batch;

    while (1) {
        if (file_exists(KILL_PATH)) {
            if (ctx.running) stop_capture(&ctx, time(NULL), 0, "killed", 0);
            break;
        }

        now = time(NULL);
        int ev_changed = poll_event_topics(&ctx);
        if (ev_changed) {
            if (ctx.running && !ctx.is_manual && ctx.is_charging) {
                stop_capture(&ctx, now, 0, "skip_charging", 0);
            } else if (ctx.running && !ctx.is_manual && !ctx.is_wrist) {
                stop_capture(&ctx, now, 0, "skip_off_wrist", 0);
            } else {
                if (!ctx.running && is_smart_mode(ctx.sched_mode) && !ctx.is_charging) {
                    if ((ev_changed & 2) && ctx.is_sleeping) {
                        int64_t sleep_due = align_next_slot(now, WALLCLOCK_SLOT_SEC, 60LL);
                        if (ctx.next_auto_sec == 0 || ctx.next_auto_sec > sleep_due) {
                            ctx.next_auto_sec = sleep_due;
                        }
                    } else if (ev_changed & 4) {
                        ctx.next_auto_sec = align_next_slot(now, WALLCLOCK_SLOT_SEC, 60LL);
                    }
                }
                if (!ctx.running) {
                    write_live_json(&ctx, now, ctx.is_charging ? "skip_charging" : "idle");
                }
            }
        }
        check_commands(&ctx, now);

        if (ctx.running) {
            if (ctx.fd_acc >= 0) {
                int na = read(ctx.fd_acc, acc_batch, sizeof(g_acc_batch));
                if (na >= (int)sizeof(struct sensor_accel_s)) {
                    int ka = na / (int)sizeof(struct sensor_accel_s);
                    for (int i = 0; i < ka; i++) {
                        dsp_feed_accel(&ctx.dsp, &acc_batch[i]);
                    }
                }
            }
            if (ctx.fd_temp >= 0) {
                struct sensor_temp_s tb[4];
                int nt = read(ctx.fd_temp, tb, sizeof(tb));
                if (nt >= (int)sizeof(struct sensor_temp_s)) {
                    int kt = nt / (int)sizeof(struct sensor_temp_s);
                    for (int i = 0; i < kt; i++) {
                        if (tb[i].temperature >= 10.0f && tb[i].temperature <= 48.0f) {
                            ctx.temp_c = tb[i].temperature;
                            ctx.has_temp = 1;
                        }
                    }
                }
            }

            int k1 = 0, k2 = 0;
            if (ctx.fd_ppg1 >= 0) {
                int n1 = read(ctx.fd_ppg1, b1, sizeof(g_b1));
                if (n1 >= (int)sizeof(struct sensor_ppgd_s)) {
                    k1 = n1 / (int)sizeof(struct sensor_ppgd_s);
                }
            }
            if (ctx.fd_ppg2 >= 0) {
                int n2 = read(ctx.fd_ppg2, b2, sizeof(g_b2));
                if (n2 >= (int)sizeof(struct sensor_ppgd_s)) {
                    k2 = n2 / (int)sizeof(struct sensor_ppgd_s);
                }
            }

            if (ctx.ch_mode == 2 && k2 > 0) {
                for (int i = 0; i < k2; i++) {
                    if (bp_feed(&ctx.dsp.ch2, &b2[i])) {
                        ctx.dsp.agc_changes++;
                        ctx.dsp.agc_blank_rem = AGC_BLANK_SAMPLES;
                    }
                    dsp_process_fused(&ctx.dsp, ctx.dsp.ch2.last_y, b2[i].timestamp, ctx.sys_hr_bpm);
                }
            } else if (k1 > 0) {
                /* Process ch2 samples in lockstep if available */
                int j = 0;
                for (int i = 0; i < k1; i++) {
                    if (bp_feed(&ctx.dsp.ch1, &b1[i])) {
                        ctx.dsp.agc_changes++;
                        ctx.dsp.agc_blank_rem = AGC_BLANK_SAMPLES;
                    }
                    float fused = ctx.dsp.ch1.last_y;
                    if (ctx.ch_mode == 12 && ctx.fd_ppg2 >= 0 && j < k2) {
                        while (j < k2 && b2[j].timestamp + 25000ULL < b1[i].timestamp) {
                            bp_feed(&ctx.dsp.ch2, &b2[j]);
                            j++;
                        }
                        if (j < k2) {
                            int64_t dt = (int64_t)b2[j].timestamp - (int64_t)b1[i].timestamp;
                            if (dt < 0) dt = -dt;
                            if (dt <= 25000LL) {
                                if (bp_feed(&ctx.dsp.ch2, &b2[j])) {
                                    ctx.dsp.agc_changes++;
                                    ctx.dsp.agc_blank_rem = AGC_BLANK_SAMPLES;
                                }
                                j++;
                                /* Accumulate cross-correlation during first 50 samples to lock phase */
                                if (!ctx.dsp.ch2_aligned && ctx.dsp.total_samples >= 10) {
                                    ctx.dsp.corr12 += ctx.dsp.ch1.last_y * ctx.dsp.ch2.last_y;
                                    if (ctx.dsp.total_samples >= 50) {
                                        ctx.dsp.ch2_sign = (ctx.dsp.corr12 >= 0.0f) ? 1 : -1;
                                        ctx.dsp.ch2_aligned = 1;
                                    }
                                }
                                /* Coherent weighted sum (normalized by channel env if valid) */
                                if (ctx.dsp.ch2_aligned) {
                                    fused = 0.5f * (ctx.dsp.ch1.last_y + (float)ctx.dsp.ch2_sign * ctx.dsp.ch2.last_y);
                                }
                            }
                        }
                    }
                    dsp_process_fused(&ctx.dsp, fused, b1[i].timestamp, ctx.sys_hr_bpm);
                }
                while (j < k2) {
                    bp_feed(&ctx.dsp.ch2, &b2[j]);
                    j++;
                }
            } else if (ctx.ch_mode == 12 && k2 > 0) {
                for (int j = 0; j < k2; j++) {
                    bp_feed(&ctx.dsp.ch2, &b2[j]);
                }
            }

            if (ctx.screen_on && now > ctx.last_live_sec) {
                dsp_compute_metrics(&ctx.dsp);
                write_live_json(&ctx, now, ctx.is_manual ? "manual_run" : "auto_run");
                ctx.last_live_sec = now;
            }
            int64_t elapsed_sec = now - ctx.start_sec;
            if (!ctx.is_manual && elapsed_sec >= FAILFAST_MIN_SEC && elapsed_sec <= FAILFAST_MAX_SEC) {
                int bad_motion = (ctx.dsp.motion_rejected >= FAILFAST_MAX_MOT_REJ) ||
                                 (ctx.dsp.acc_max >= FAILFAST_ACC_PEAK);
                int bad_signal = (ctx.dsp.total_samples >= 200u && ctx.dsp.rr_count < 4);
                if (ctx.dsp.rr_count < FAILFAST_MIN_BEATS && (bad_motion || bad_signal)) {
                    ctx.backoff_count++;
                    stop_capture(&ctx, now, 0, "abort_motion", 1);
                }
            }
            if (ctx.running && !ctx.is_manual && (ctx.is_sleeping || ctx.sched_mode == 2) &&
                elapsed_sec >= SLEEP_EARLY_STOP_SEC) {
                if (ctx.dsp.rr_count >= SLEEP_EARLY_MIN_BEATS &&
                    ctx.dsp.valid_pairs >= SLEEP_EARLY_MIN_PAIRS &&
                    ctx.dsp.motion_rejected <= SLEEP_EARLY_MAX_MOT &&
                    ctx.dsp.outlier_rejected <= SLEEP_EARLY_MAX_OUT) {
                    stop_capture(&ctx, now, 1, "done_fast", 0);
                }
            }
            if (ctx.running && elapsed_sec >= DURATION_SEC) {
                stop_capture(&ctx, now, 1, "done", 0);
            }
            usleep(ctx.screen_on ? 200000u : 400000u);
        } else {
            if (ctx.screen_on && ctx.sync_pending && ctx.sync_ip[0] != '\0' &&
                (ctx.last_sync_try_sec == 0 || now - ctx.last_sync_try_sec >= 600LL)) {
                try_sync_history(&ctx, now);
            }
            if (ctx.next_auto_sec > 0 && !ctx.presnap_done && !ctx.is_sleeping &&
                ctx.is_wrist && !ctx.is_charging && now >= ctx.next_auto_sec - WALK_PRESNAP_LEAD_SEC &&
                now < ctx.next_auto_sec) {
                take_step_presnap(&ctx, now);
            }
            if (ctx.next_auto_sec > 0 && now >= ctx.next_auto_sec) {
                start_capture(&ctx, now, 0);
            }
            if (!ctx.running) {
                if (ctx.screen_on && (ctx.live_dirty || !file_exists(LIVE_PATH))) {
                    write_live_json(&ctx, now, "idle");
                }
                idle_wait_events(&ctx, now);
            }
        }
    }

    if (ctx.fd_offbody >= 0)    close(ctx.fd_offbody);
    if (ctx.fd_wear_state >= 0) close(ctx.fd_wear_state);
    if (ctx.fd_sleep >= 0)      close(ctx.fd_sleep);
    if (ctx.fd_sleep_flag >= 0) close(ctx.fd_sleep_flag);
    if (ctx.fd_hr >= 0)      close(ctx.fd_hr);
    if (ctx.fd_screen >= 0)  close(ctx.fd_screen);
    if (ctx.fd_battery >= 0) close(ctx.fd_battery);
    #undef ctx
    return 0;
}
