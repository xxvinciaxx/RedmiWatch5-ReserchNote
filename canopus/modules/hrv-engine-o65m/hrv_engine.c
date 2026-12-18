/*
 * hrv_engine.c — Native Canopus C module for REDMI Watch 5 eSIM (o65m, 3.110.078).
 *
 * Dual-PPG uORB HRV engine (coherent sensor_ppgd1 + sensor_ppgd2 fusion,
 * 0.5-3.5 Hz Butterworth bandpass @ 25 Hz, 3-point parabolic peak interpolation,
 * accelerometer motion gating, dicrotic harmonic & outlier rejection) with:
 *   - Pure fixed-point integer DSP (zero float/double, zero __aeabi_f* imports)
 *   - Non-blocking 200 ms background timer (Canopus Time v2)
 *   - Native LVGL v9 Canopus UI (Main + Diagnostics/History routes)
 *   - Module-scoped persistence (/data/canopus/m.hrv_engine/) + QuickApp mirror
 *   - CanopusConnect live telemetry push & remote command listener
 *
 * Freestanding / zero-import discipline:
 *   - Zero libc, zero libm, zero soft-float helpers, zero 64-bit div helpers.
 *   - All firmware VFS calls route through o65m target veneers / CANOPUS_SUP_NUTTX_OPEN.
 */

#include "canopus_module_entry.h"
#include "canopus_ui.h"

#define HRV_MODULE_ID      "hrv_engine"
#define HRV_MODULE_VERSION "2.1.2"

#ifndef CANOPUS_TARGET_ID
#define CANOPUS_TARGET_ID  "redmi-watch-5-esim-3.110.078"
#endif

/* Verified o65m 3.110.078 NuttX VFS & LVGL v9 Thumb callable addresses */
#ifndef FW_NUTTX_OPEN
#define FW_NUTTX_OPEN      0x60b75ffdu
#endif
#ifndef FW_NUTTX_READ
#define FW_NUTTX_READ      0x60b766cdu
#endif
#ifndef FW_NUTTX_WRITE
#define FW_NUTTX_WRITE     0x60b77a05u
#endif
#ifndef FW_NUTTX_CLOSE
#define FW_NUTTX_CLOSE     0x60b728b5u
#endif
#ifndef FW_NUTTX_UNLINK
#define FW_NUTTX_UNLINK    0x60b778c5u
#endif
#ifndef FW_NUTTX_RENAME
#define FW_NUTTX_RENAME    0x60b7674du
#endif
#ifndef FW_LV_TIMER_CREATE
#define FW_LV_TIMER_CREATE 0x60a616f5u
#endif
#ifndef FW_LV_TIMER_DEL
#define FW_LV_TIMER_DEL    0x60a61769u
#endif

/* Verified NuttX O_* flags on o65m 3.110.078 */
#define NUTTX_O_RDONLY   0x0001
#define NUTTX_O_WRONLY   0x0002
#define NUTTX_O_CREAT    0x0004
#define NUTTX_O_APPEND   0x0010
#define NUTTX_O_TRUNC    0x0020
#define NUTTX_O_NONBLOCK 0x0040
#define NUTTX_O_CLOEXEC  0x0400

/* QuickApp (com.hrv.o65m) drop-in IPC mirror & coexistence guards */
#define QA_HRV_LIVE_PATH   "/data/quickapp/files/com.hrv.o65m/hrv_live.json"
#define QA_HRV_LIVE_TMP    "/data/quickapp/files/com.hrv.o65m/hrv_live.tmp"
#define QA_HRV_HIST_PATH   "/data/quickapp/files/com.hrv.o65m/hrv_history.jsonl"
#define QA_HRV_CMD_PATH    "/data/quickapp/files/com.hrv.o65m/hrv_cmd.txt"
#define HRV_KILL_PATH      "/data/no_hrv"
#define BUILTIN_DAEMON_WASM "/quickapp/hrv_daemon.wasm" 

/* Verified o65m uORB device nodes */
#define DEV_PPG1       "/dev/uorb/sensor_ppgd1"
#define DEV_PPG2       "/dev/uorb/sensor_ppgd2"
#define DEV_ACC        "/dev/uorb/sensor_accel0"
#define DEV_GYRO       "/dev/uorb/sensor_gyro0"
#define DEV_TEMP       "/dev/uorb/sensor_temp1"
#define DEV_BARO       "/dev/uorb/sensor_baro0"
#define DEV_OFFBODY    "/dev/uorb/algo_off_body0"
#define DEV_WEAR_STATE "/dev/uorb/wear_state0"
#define DEV_SLEEP      "/dev/uorb/algo_sleep0"
#define DEV_SLEEP_FLAG "/dev/uorb/app_data_sleep_stage_flag0"
#define DEV_HR         "/dev/uorb/algo_heartrate5"
#define DEV_SCREEN     "/dev/uorb/screen_status0"
#define DEV_BATTERY    "/dev/uorb/battery_state0"

/* Module-scoped filenames (inside /data/canopus/m.hrv_engine/) */
#define FS_LIVE_NAME   "hrv_live.json"
#define FS_HIST_NAME   "hrv_history.jsonl"
#define FS_CFG_NAME    "hrv_config.txt"


/* Wall-clock 10-min DailyHR grid & adaptive early-stop (aligned with hrv_daemon.c) */
#define WALLCLOCK_SLOT_SEC        600u
#define SMART_AWAKE_MIN_GAP_SEC   1680u
#define SMART_SLEEP_MIN_GAP_SEC   1080u
#define HIGH_AWAKE_MIN_GAP_SEC    1080u
#define HIGH_SLEEP_MIN_GAP_SEC    480u
#define ECO_AWAKE_MIN_GAP_SEC     3480u
#define ECO_SLEEP_MIN_GAP_SEC     1680u

#define FAILFAST_MIN_SEC          12
#define FAILFAST_MAX_SEC          20
#define FAILFAST_MIN_BEATS        6
#define FAILFAST_MAX_MOT_REJ      4u
#define FAILFAST_ACC_PEAK_MILLI   650
#define SLEEP_EARLY_STOP_SEC      45
#define SLEEP_EARLY_MIN_BEATS     35
#define SLEEP_EARLY_MIN_PAIRS     30
#define SLEEP_EARLY_MAX_MOT       2u
#define SLEEP_EARLY_MAX_OUT       4u

/* DSP parameters (verified on o65m 25 Hz dual-PPG hardware) */
#define DURATION_SEC      60
#define WARMUP_US         3000000ULL
#define AGC_BLANK_SAMPLES 50
#define REFRACTORY_D10    3500   /* 350.0 ms in 0.1 ms units */
#define MIN_RR_D10        3500   /* 350.0 ms */
#define MAX_RR_D10        15000  /* 1500.0 ms */
#define MAX_RR_LIST       160
#define MIN_VALID_BEATS   15
#define MIN_VALID_PAIRS   8
#define MOTION_STD_MILLI  450    /* 0.45 m/s^2 in milli-m/s^2 */
#define GYRO_MOTION_MRAD  350    /* 0.35 rad/s (~20 deg/s) rotational gate */
#define COLD_SKIN_C100    3000   /* 30.00 C cold vasoconstriction warning */
#define HIGH_ALT_HPA10    8500   /* < 850.0 hPa (~1450 m) high-altitude flag */

/* 2nd-order Butterworth 0.5-3.5 Hz @ 25 Hz in Q16 fixed-point (scale 65536) */
#define HP_B0_Q16   59963LL
#define HP_B1_Q16  -119927LL
#define HP_B2_Q16   59963LL
#define HP_A1_Q16  -119452LL
#define HP_A2_Q16   54865LL

#define LP_B0_Q16   7691LL
#define LP_B1_Q16   15381LL
#define LP_B2_Q16   7691LL
#define LP_A1_Q16  -54082LL
#define LP_A2_Q16   19309LL

#define HIST_RING_CAP 4

/* UI routes & events */
enum {
    ROUTE_MAIN   = 0,
    ROUTE_DETAIL = 1,
};

enum {
    EV_START_STOP   = 1,
    EV_SCHED_TOGGLE = 2,
    EV_CH_CYCLE     = 3,
    EV_DETAIL       = 4,
    EV_BACK         = 5,
    EV_RESET_BASE   = 6,
};

/* --- Verified o65m uORB record layouts (raw IEEE-754 bits for float fields) --- */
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
    uint32_t temp_f32;
    uint32_t x_f32;
    uint32_t y_f32;
    uint32_t z_f32;
};

struct sensor_gyro_s {
    uint64_t timestamp;
    uint32_t temp_f32;
    uint32_t x_f32;
    uint32_t y_f32;
    uint32_t z_f32;
};

struct sensor_temp_s {
    uint64_t timestamp;
    uint32_t temp_f32;
    uint32_t pad;
};

struct sensor_baro_s {
    uint64_t timestamp;
    uint32_t pressure_f32;
    uint32_t temp_f32;
};

struct algo_u64_u32_s {
    uint64_t timestamp;
    uint32_t val;
    uint32_t pad;
};

/* --- Freestanding integer helpers (zero libc / libm / __aeabi_*) --- */
static void zero_mem(void *dst, uint32_t n)
{
    volatile uint8_t *p = (volatile uint8_t *)dst;
    uint32_t i;
    for (i = 0u; i < n; i++) p[i] = 0u;
}

static uint32_t str_len(const char *s)
{
    uint32_t n = 0u;
    if (s == 0) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

static int str_eq_prefix(const char *s, const char *p)
{
    while (*p != '\0') {
        if (*s != *p) return 0;
        s++;
        p++;
    }
    return 1;
}

static int32_t iabs32(int32_t x)
{
    return (x < 0) ? -x : x;
}

/* Pure-integer uint64 / uint32 division (avoids __aeabi_uldivmod) */
static uint64_t u64_div_u32(uint64_t n, uint32_t d)
{
    uint64_t q = 0ULL;
    uint64_t r = 0ULL;
    int i;
    if (d == 0u) return 0ULL;
    for (i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1ULL);
        if (r >= (uint64_t)d) {
            r -= (uint64_t)d;
            q |= (1ULL << i);
        }
    }
    return q;
}

/* Pure-integer floor(sqrt(x)) for 64-bit unsigned input */
static uint32_t isqrt64(uint64_t x)
{
    uint64_t op = x;
    uint64_t res = 0ULL;
    uint64_t one = 1ULL << 62;
    while (one > op) one >>= 2;
    while (one != 0ULL) {
        if (op >= res + one) {
            op -= res + one;
            res = (res >> 1) + one;
        } else {
            res >>= 1;
        }
        one >>= 2;
    }
    return (uint32_t)res;
}

/* Decode raw IEEE-754 binary32 bits to signed integer * scale (no FPU/softfp) */
static int32_t f32_bits_to_scaled(uint32_t bits, uint32_t scale)
{
    uint32_t sign = bits >> 31;
    uint32_t exp_raw = (bits >> 23) & 0xFFu;
    uint32_t frac = bits & 0x7FFFFFu;
    int32_t exp;
    uint64_t val;
    int32_t out;

    if (exp_raw == 0u || exp_raw == 0xFFu) return 0;
    exp = (int32_t)exp_raw - 127;
    if (exp < -20) return 0;
    if (exp > 16) return sign ? -100000000 : 100000000;

    val = (uint64_t)(frac | 0x800000u) * (uint64_t)scale;
    if (exp >= 23) {
        val <<= (uint32_t)(exp - 23);
    } else {
        uint32_t sh = (uint32_t)(23 - exp);
        val = (val + (1ULL << (sh - 1u))) >> sh;
    }
    if (val > 100000000ULL) val = 100000000ULL;
    out = (int32_t)val;
    return sign ? -out : out;
}

/* Safe string builder (no snprintf, no 64-bit division) */
struct sbuf_s {
    char *buf;
    uint32_t pos;
    uint32_t cap;
};

static void sb_init(struct sbuf_s *b, char *buf, uint32_t cap)
{
    b->buf = buf;
    b->pos = 0u;
    b->cap = cap;
    if (cap > 0u) buf[0] = '\0';
}

static void sb_ch(struct sbuf_s *b, char c)
{
    if (b->pos + 1u < b->cap) {
        b->buf[b->pos++] = c;
        b->buf[b->pos] = '\0';
    }
}

static void sb_str(struct sbuf_s *b, const char *s)
{
    if (s == 0) return;
    while (*s != '\0') sb_ch(b, *s++);
}

static void sb_u32(struct sbuf_s *b, uint32_t v)
{
    char tmp[12];
    uint32_t n = 0u;
    if (v == 0u) {
        sb_ch(b, '0');
        return;
    }
    while (v > 0u && n < 11u) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0u) sb_ch(b, tmp[--n]);
}

static void sb_i32(struct sbuf_s *b, int32_t v)
{
    if (v < 0) {
        sb_ch(b, '-');
        sb_u32(b, (uint32_t)(-(v + 1)) + 1u);
    } else {
        sb_u32(b, (uint32_t)v);
    }
}

static void sb_u64(struct sbuf_s *b, uint64_t v)
{
    static const uint64_t k_pow10[20] = {
        10000000000000000000ULL, 1000000000000000000ULL,
        100000000000000000ULL,   10000000000000000ULL,
        1000000000000000ULL,     100000000000000ULL,
        10000000000000ULL,       1000000000000ULL,
        100000000000ULL,         10000000000ULL,
        1000000000ULL,           100000000ULL,
        10000000ULL,             1000000ULL,
        100000ULL,               10000ULL,
        1000ULL,                 100ULL,
        10ULL,                   1ULL
    };
    int started = 0;
    int i;
    if (v == 0ULL) {
        sb_ch(b, '0');
        return;
    }
    for (i = 0; i < 20; i++) {
        uint32_t digit = 0u;
        while (v >= k_pow10[i]) {
            v -= k_pow10[i];
            digit++;
        }
        if (digit > 0u || started) {
            sb_ch(b, (char)('0' + digit));
            started = 1;
        }
    }
}

/* Format fixed-point tenths (e.g. 423 -> "42.3") */
static void sb_d1(struct sbuf_s *b, int32_t x10)
{
    uint32_t u;
    if (x10 < 0) {
        sb_ch(b, '-');
        u = (uint32_t)(-(x10 + 1)) + 1u;
    } else {
        u = (uint32_t)x10;
    }
    sb_u32(b, u / 10u);
    sb_ch(b, '.');
    sb_u32(b, u % 10u);
}

/* Format fixed-point hundredths (e.g. 3345 -> "33.45") */
static void sb_d2(struct sbuf_s *b, int32_t x100)
{
    uint32_t u, frac;
    if (x100 < 0) {
        sb_ch(b, '-');
        u = (uint32_t)(-(x100 + 1)) + 1u;
    } else {
        u = (uint32_t)x100;
    }
    sb_u32(b, u / 100u);
    sb_ch(b, '.');
    frac = u % 100u;
    sb_ch(b, (char)('0' + (frac / 10u)));
    sb_ch(b, (char)('0' + (frac % 10u)));
}

/* Format signed hundredths with explicit '+' for positive values */
static void sb_d2_signed(struct sbuf_s *b, int32_t x100)
{
    if (x100 > 0) sb_ch(b, '+');
    sb_d2(b, x100);
}

static int parse_i32(const char *s, int32_t *out)
{
    int neg = 0;
    uint32_t acc = 0u;
    int digits = 0;
    if (s == 0 || out == 0) return 0;
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    while (*s >= '0' && *s <= '9') {
        if (acc < 200000000u) {
            acc = acc * 10u + (uint32_t)(*s - '0');
        }
        digits++;
        s++;
    }
    if (digits == 0) return 0;
    *out = neg ? -(int32_t)acc : (int32_t)acc;
    return 1;
}

/* --- NuttX VFS wrappers using verified o65m 3.110.078 addresses --- */
static int nuttx_open(const char *path, int oflags, int mode)
{
    typedef int (*open_fn)(const char *, int, ...);
    return ((open_fn)(uintptr_t)FW_NUTTX_OPEN)(path, oflags, mode);
}

static int nuttx_read(int fd, void *buf, uint32_t len)
{
    typedef int (*read_fn)(int, void *, uint32_t);
    return ((read_fn)(uintptr_t)FW_NUTTX_READ)(fd, buf, len);
}

static int nuttx_write(int fd, const void *buf, uint32_t len)
{
    typedef int (*write_fn)(int, const void *, uint32_t);
    return ((write_fn)(uintptr_t)FW_NUTTX_WRITE)(fd, buf, len);
}

static void nuttx_close(int fd)
{
    typedef int (*close_fn)(int);
    if (fd >= 0) (void)((close_fn)(uintptr_t)FW_NUTTX_CLOSE)(fd);
}

static void nuttx_unlink(const char *path)
{
    typedef int (*unlink_fn)(const char *);
    (void)((unlink_fn)(uintptr_t)FW_NUTTX_UNLINK)(path);
}

static int nuttx_rename(const char *oldp, const char *newp)
{
    typedef int (*rename_fn)(const char *, const char *);
    return ((rename_fn)(uintptr_t)FW_NUTTX_RENAME)(oldp, newp);
}

static int nuttx_file_exists(const char *path)
{
    int fd = nuttx_open(path, NUTTX_O_RDONLY, 0);
    if (fd >= 0) {
        nuttx_close(fd);
        return 1;
    }
    return 0;
}

/* Returns 1 if firmware has built-in hrv_daemon.wasm active (and /data/no_hrv not set) */
static int hrv_builtin_daemon_active(void)
{
    return nuttx_file_exists(BUILTIN_DAEMON_WASM) && !nuttx_file_exists(HRV_KILL_PATH);
}

static void *lv_timer_start_ms(void (*cb)(void *), uint32_t period_ms)
{
    typedef void *(*lv_timer_create_fn)(void (*)(void *), uint32_t, void *);
    return ((lv_timer_create_fn)(uintptr_t)FW_LV_TIMER_CREATE)(cb, period_ms, 0);
}

static void *lv_timer_start_200ms(void (*cb)(void *))
{
    return lv_timer_start_ms(cb, 200u);
}

static void lv_timer_stop_and_del(void *t)
{
    typedef void (*lv_timer_del_fn)(void *);
    if (t != 0) ((lv_timer_del_fn)(uintptr_t)FW_LV_TIMER_DEL)(t);
}

/* --- Per-channel Q8/Q16 Butterworth bandpass state (pure integer) --- */
struct bp_chan_s {
    int inited;
    uint32_t last_cur;
    uint16_t last_gain;
    int32_t raw_base;
    int32_t hp_x1, hp_x2, hp_y1, hp_y2;
    int32_t lp_x1, lp_x2, lp_y1, lp_y2;
    int32_t env_q8;
    int32_t last_y_q8;
    uint64_t last_ts;
    uint32_t last_raw;
};

static void bp_reset_filter(struct bp_chan_s *ch, uint32_t raw)
{
    ch->raw_base = (int32_t)raw;
    ch->hp_x1 = ch->hp_x2 = ch->hp_y1 = ch->hp_y2 = 0;
    ch->lp_x1 = ch->lp_x2 = ch->lp_y1 = ch->lp_y2 = 0;
    ch->last_y_q8 = 0;
}

static int bp_feed(struct bp_chan_s *ch, const struct sensor_ppgd_s *s)
{
    int agc = 0;
    int32_t dx, x_q8, hy_q8, ly_q8, ay_q8;
    int64_t acc;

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

    dx = (int32_t)s->ppg1 - ch->raw_base;
    if (dx > 4000000) dx = 4000000;
    if (dx < -4000000) dx = -4000000;
    x_q8 = dx << 8;

    acc = HP_B0_Q16 * (int64_t)x_q8
        + HP_B1_Q16 * (int64_t)ch->hp_x1
        + HP_B2_Q16 * (int64_t)ch->hp_x2
        - HP_A1_Q16 * (int64_t)ch->hp_y1
        - HP_A2_Q16 * (int64_t)ch->hp_y2;
    hy_q8 = (int32_t)(acc >> 16);
    ch->hp_x2 = ch->hp_x1; ch->hp_x1 = x_q8;
    ch->hp_y2 = ch->hp_y1; ch->hp_y1 = hy_q8;

    acc = LP_B0_Q16 * (int64_t)hy_q8
        + LP_B1_Q16 * (int64_t)ch->lp_x1
        + LP_B2_Q16 * (int64_t)ch->lp_x2
        - LP_A1_Q16 * (int64_t)ch->lp_y1
        - LP_A2_Q16 * (int64_t)ch->lp_y2;
    ly_q8 = (int32_t)(acc >> 16);
    ch->lp_x2 = ch->lp_x1; ch->lp_x1 = hy_q8;
    ch->lp_y2 = ch->lp_y1; ch->lp_y1 = ly_q8;

    ch->last_y_q8 = ly_q8;
    ay_q8 = iabs32(ly_q8);
    if (ch->env_q8 == 0) {
        ch->env_q8 = ay_q8;
    } else {
        ch->env_q8 = (int32_t)(((int64_t)ch->env_q8 * 124LL + (int64_t)ay_q8 * 4LL) >> 7);
    }
    return agc;
}

/* --- HRV DSP Engine (pure integer) --- */
struct rr_item_s {
    int32_t rr_d10;      /* 0.1 ms units (e.g. 1000.0 ms = 10000) */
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

    int64_t corr12;
    int ch2_sign;
    int ch2_aligned;

    int32_t y2, y1, y0;
    uint64_t t2, t1, t0;

    int32_t env_q8;
    int32_t pos_skew_q8;
    int32_t neg_skew_q8;
    int polarity;
    int polarity_locked;

    uint64_t last_peak_ts;
    int has_last_peak;
    int gap_before_next;

    struct rr_item_s rr_list[MAX_RR_LIST];
    int rr_count;

    int32_t recent_med[7];
    int recent_med_n;

    int32_t pending_out[4];
    int pending_out_n;

    uint32_t outlier_rejected;
    uint32_t harmonic_rejected;

    /* Motion gate (25-sample trailing |a| in milli-m/s^2) */
    int32_t acc_ring[25];
    int acc_pos;
    int acc_n;
    int32_t acc_std_milli;
    int32_t acc_max_milli;
    int motion_active;
    uint32_t motion_rejected;

    /* Rotational motion gate (gyroscope |w| in mrad/s) */
    int32_t gyro_mag_mrad;
    int32_t gyro_max_mrad;
    int gyro_active;
    uint32_t gyro_rejected;

    /* Metrics snapshot (0.1 ms / 0.1% / 0.1 bpm / 0.1 brpm units) */
    int has_metrics;
    int32_t rmssd_d10;
    int32_t sdnn_d10;
    int32_t pnn50_d10;
    int32_t bpm_d10;
    int has_resp;
    int32_t resp_d10;
    int valid_pairs;
};

static void dsp_reset(struct hrv_dsp_s *d)
{
    zero_mem(d, (uint32_t)sizeof(*d));
    d->polarity = 1;
    d->ch2_sign = 1;
    d->gap_before_next = 1;
}

static int32_t median_small(const int32_t *arr, int n)
{
    int32_t tmp[16];
    int m, i, j;
    if (n <= 0) return 0;
    m = (n < 16) ? n : 16;
    for (i = 0; i < m; i++) tmp[i] = arr[i];
    for (i = 1; i < m; i++) {
        int32_t key = tmp[i];
        j = i - 1;
        while (j >= 0 && tmp[j] > key) {
            tmp[j + 1] = tmp[j];
            j--;
        }
        tmp[j + 1] = key;
    }
    return (m & 1) ? tmp[m >> 1] : ((tmp[(m >> 1) - 1] + tmp[m >> 1]) >> 1);
}

static void dsp_push_rr(struct hrv_dsp_s *d, int32_t rr_d10, uint8_t contig)
{
    if (d->rr_count < MAX_RR_LIST) {
        d->rr_list[d->rr_count].rr_d10 = rr_d10;
        d->rr_list[d->rr_count].contiguous = contig;
        d->rr_count++;
    }
}

static void dsp_push_recent(struct hrv_dsp_s *d, int32_t rr_d10)
{
    int i;
    if (d->recent_med_n < 7) {
        d->recent_med[d->recent_med_n++] = rr_d10;
    } else {
        for (i = 0; i < 6; i++) d->recent_med[i] = d->recent_med[i + 1];
        d->recent_med[6] = rr_d10;
    }
}

static int dsp_try_accept_rr(struct hrv_dsp_s *d, int32_t rr, uint32_t prior_hr_bpm)
{
    uint8_t adj = 0u;
    int i;
    if (rr < MIN_RR_D10 || rr > MAX_RR_D10) {
        d->gap_before_next = 1;
        d->outlier_rejected++;
        return 0;
    }
    if (prior_hr_bpm >= 35u && prior_hr_bpm <= 200u) {
        int32_t prior_rr = (int32_t)(600000u / prior_hr_bpm);
        if (rr * 100 < prior_rr * 55) {
            d->gap_before_next = 1;
            d->harmonic_rejected++;
            return -1;
        }
    }
    if (d->recent_med_n >= 3) {
        int32_t med = median_small(d->recent_med, d->recent_med_n);
        if (med > 0 && iabs32(rr - med) * 100 > med * 20) {
            if (rr * 100 >= med * 38 && rr * 100 <= med * 62) {
                d->gap_before_next = 1;
                d->harmonic_rejected++;
                return -1;
            }
            if (d->pending_out_n > 0) {
                int32_t prev = d->pending_out[d->pending_out_n - 1];
                if (iabs32(rr - prev) * 100 > prev * 18) {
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
            for (i = 0; i < 4; i++) {
                uint8_t item_adj = 0u;
                if (i > 0) {
                    int32_t a = d->pending_out[i];
                    int32_t b = d->pending_out[i - 1];
                    int32_t mx = (a > b) ? a : b;
                    item_adj = (iabs32(a - b) * 100 <= mx * 20) ? 1u : 0u;
                }
                dsp_push_rr(d, d->pending_out[i], item_adj);
                dsp_push_recent(d, d->pending_out[i]);
            }
            d->pending_out_n = 0;
            d->gap_before_next = 0;
            return 1;
        }
    }
    d->pending_out_n = 0;
    if (!d->gap_before_next && d->rr_count > 0) {
        int32_t prev = d->rr_list[d->rr_count - 1].rr_d10;
        int32_t mx = (rr > prev) ? rr : prev;
        if (iabs32(rr - prev) * 100 <= mx * 20) adj = 1u;
    }
    dsp_push_rr(d, rr, adj);
    dsp_push_recent(d, rr);
    d->gap_before_next = 0;
    return 1;
}

static void dsp_feed_accel(struct hrv_dsp_s *d, const struct sensor_accel_s *a)
{
    int32_t xm = f32_bits_to_scaled(a->x_f32, 1000u);
    int32_t ym = f32_bits_to_scaled(a->y_f32, 1000u);
    int32_t zm = f32_bits_to_scaled(a->z_f32, 1000u);
    uint64_t sq = (uint64_t)((int64_t)xm * xm + (int64_t)ym * ym + (int64_t)zm * zm);
    int32_t mag = (int32_t)isqrt64(sq);

    d->acc_ring[d->acc_pos] = mag;
    d->acc_pos = (d->acc_pos + 1) % 25;
    if (d->acc_n < 25) d->acc_n++;
    if (d->acc_n >= 10) {
        int64_t sum = 0LL;
        uint64_t vsum = 0ULL;
        int32_t mean;
        int i;
        for (i = 0; i < d->acc_n; i++) sum += (int64_t)d->acc_ring[i];
        mean = (int32_t)u64_div_u32((uint64_t)(sum > 0LL ? sum : 0LL), (uint32_t)d->acc_n);
        for (i = 0; i < d->acc_n; i++) {
            int64_t diff = (int64_t)d->acc_ring[i] - (int64_t)mean;
            vsum += (uint64_t)(diff * diff);
        }
        d->acc_std_milli = (int32_t)isqrt64(u64_div_u32(vsum, (uint32_t)d->acc_n));
        if (d->acc_std_milli > d->acc_max_milli) d->acc_max_milli = d->acc_std_milli;
        d->motion_active = (d->acc_std_milli > MOTION_STD_MILLI) ? 1 : 0;
        if (d->motion_active) {
            d->gap_before_next = 1;
        }
    }
}

static void dsp_feed_gyro(struct hrv_dsp_s *d, const struct sensor_gyro_s *g)
{
    int32_t xm = f32_bits_to_scaled(g->x_f32, 1000u);
    int32_t ym = f32_bits_to_scaled(g->y_f32, 1000u);
    int32_t zm = f32_bits_to_scaled(g->z_f32, 1000u);
    uint64_t sq = (uint64_t)((int64_t)xm * xm + (int64_t)ym * ym + (int64_t)zm * zm);
    int32_t mag = (int32_t)isqrt64(sq);

    d->gyro_mag_mrad = mag;
    if (mag > d->gyro_max_mrad) d->gyro_max_mrad = mag;
    d->gyro_active = (mag > GYRO_MOTION_MRAD) ? 1 : 0;
    if (d->gyro_active) {
        d->gap_before_next = 1;
    }
}

static void dsp_process_fused(struct hrv_dsp_s *d, int32_t ly_q8, uint64_t ts, uint32_t prior_hr_bpm)
{
    int32_t abs_y, p2, p1, p0;
    if (d->total_samples == 0u) {
        d->first_ts = ts;
    }
    d->last_ts = ts;
    d->total_samples++;

    d->y2 = d->y1; d->t2 = d->t1;
    d->y1 = d->y0; d->t1 = d->t0;
    d->y0 = ly_q8; d->t0 = ts;

    if (d->agc_blank_rem > 0) {
        d->agc_blank_rem--;
        d->gap_before_next = 1;
        return;
    }

    abs_y = iabs32(ly_q8);
    if (d->env_q8 == 0) {
        d->env_q8 = abs_y;
    } else {
        d->env_q8 = (int32_t)(((int64_t)d->env_q8 * 124LL + (int64_t)abs_y * 4LL) >> 7);
    }

    if (!d->polarity_locked && d->total_samples >= 15u) {
        if (ly_q8 > 0) {
            d->pos_skew_q8 = (int32_t)(((int64_t)d->pos_skew_q8 * 120LL + (int64_t)ly_q8 * 8LL) >> 7);
        } else {
            d->neg_skew_q8 = (int32_t)(((int64_t)d->neg_skew_q8 * 120LL + (int64_t)(-ly_q8) * 8LL) >> 7);
        }
        if (d->total_samples >= 50u) {
            d->polarity = (d->pos_skew_q8 >= d->neg_skew_q8) ? 1 : -1;
            d->polarity_locked = 1;
        }
    }

    if (ts < d->first_ts || (ts - d->first_ts) < WARMUP_US || d->total_samples < 5u) {
        return;
    }

    p2 = d->y2 * d->polarity;
    p1 = d->y1 * d->polarity;
    p0 = d->y0 * d->polarity;

    if (p1 > p2 && p1 >= p0 && (int64_t)p1 * 100LL > (int64_t)d->env_q8 * 22LL) {
        int32_t denom, delta_q10, dt_step, delta_us, rr_d10;
        uint64_t peak_ts, rr_us;
        int res;

        if (d->motion_active || d->gyro_active) {
            d->motion_rejected++;
            if (d->gyro_active) d->gyro_rejected++;
            d->gap_before_next = 1;
            return;
        }
        denom = p2 - 2 * p1 + p0;
        delta_q10 = 0;
        if (denom != 0) {
            int32_t num = p2 - p0;
            /* Clamp delta_q10 to [-512, +512] == [-0.5, +0.5] samples */
            int64_t q = ((int64_t)num * 512LL);
            int32_t neg = 0;
            uint64_t aq;
            uint32_t ad;
            if (q < 0) { neg = !neg; aq = (uint64_t)(-q); } else { aq = (uint64_t)q; }
            if (denom < 0) { neg = !neg; ad = (uint32_t)(-denom); } else { ad = (uint32_t)denom; }
            delta_q10 = (int32_t)u64_div_u32(aq, ad);
            if (neg) delta_q10 = -delta_q10;
            if (delta_q10 > 512) delta_q10 = 512;
            if (delta_q10 < -512) delta_q10 = -512;
        }
        if (d->t0 > d->t2 && (d->t0 - d->t2) <= 200000ULL) {
            dt_step = (int32_t)((uint32_t)(d->t0 - d->t2) >> 1);
        } else {
            dt_step = 40000;
        }
        delta_us = (int32_t)(((int64_t)delta_q10 * (int64_t)dt_step) >> 10);
        if (delta_us < 0 && (uint64_t)(-delta_us) > d->t1) {
            peak_ts = d->t1;
        } else {
            peak_ts = (uint64_t)((int64_t)d->t1 + (int64_t)delta_us);
        }

        if (!d->has_last_peak) {
            d->last_peak_ts = peak_ts;
            d->has_last_peak = 1;
            d->gap_before_next = 0;
            return;
        }
        if (peak_ts <= d->last_peak_ts) return;
        rr_us = peak_ts - d->last_peak_ts;
        if (rr_us > 10000000ULL) {
            d->gap_before_next = 1;
            d->outlier_rejected++;
            d->last_peak_ts = peak_ts;
            return;
        }
        rr_d10 = (int32_t)(((uint32_t)rr_us + 50u) / 100u);
        if (rr_d10 < REFRACTORY_D10) return;

        res = dsp_try_accept_rr(d, rr_d10, prior_hr_bpm);
        if (res != -1) {
            d->last_peak_ts = peak_ts;
        }
    }
}

static void dsp_compute_metrics(struct hrv_dsp_s *d)
{
    uint32_t sum = 0u;
    int32_t mean_d10;
    uint64_t var_sum = 0ULL;
    uint64_t diff_sq_sum = 0ULL;
    int nn50 = 0, pairs = 0, i;

    d->has_metrics = 0;
    d->has_resp = 0;
    d->resp_d10 = 0;
    d->valid_pairs = 0;
    if (d->rr_count < 5) return;

    for (i = 0; i < d->rr_count; i++) sum += (uint32_t)d->rr_list[i].rr_d10;
    mean_d10 = (int32_t)(sum / (uint32_t)d->rr_count);
    if (mean_d10 <= 0) return;

    for (i = 0; i < d->rr_count; i++) {
        int64_t dm = (int64_t)d->rr_list[i].rr_d10 - (int64_t)mean_d10;
        var_sum += (uint64_t)(dm * dm);
        if (i > 0 && d->rr_list[i].contiguous) {
            int64_t diff = (int64_t)d->rr_list[i].rr_d10 - (int64_t)d->rr_list[i - 1].rr_d10;
            diff_sq_sum += (uint64_t)(diff * diff);
            if (diff > 500LL || diff < -500LL) nn50++;
            pairs++;
        }
    }

    d->bpm_d10 = (int32_t)(6000000u / (uint32_t)mean_d10);
    d->sdnn_d10 = (int32_t)isqrt64(u64_div_u32(var_sum, (uint32_t)d->rr_count));
    d->valid_pairs = pairs;
    if (pairs >= 5) {
        d->rmssd_d10 = (int32_t)isqrt64(u64_div_u32(diff_sq_sum, (uint32_t)pairs));
        d->pnn50_d10 = (int32_t)((1000u * (uint32_t)nn50) / (uint32_t)pairs);
        d->has_metrics = 1;
    }

    /* RSA respiratory rate from 3-point smoothed RR intervals (0.1 brpm) */
    if (d->rr_count >= 18) {
        static int32_t s_rsa_rr[MAX_RR_LIST];
        int n = d->rr_count;
        int last_peak = -1;
        int cycles = 0;
        uint32_t total_cycle_d10 = 0u;
        int32_t trough_val;

        s_rsa_rr[0] = d->rr_list[0].rr_d10;
        for (i = 1; i < n - 1; i++) {
            s_rsa_rr[i] = (d->rr_list[i - 1].rr_d10 +
                           2 * d->rr_list[i].rr_d10 +
                           d->rr_list[i + 1].rr_d10) >> 2;
        }
        s_rsa_rr[n - 1] = d->rr_list[n - 1].rr_d10;
        trough_val = s_rsa_rr[0];

        for (i = 1; i < n - 1; i++) {
            if (s_rsa_rr[i] < trough_val) trough_val = s_rsa_rr[i];
            if (s_rsa_rr[i] > s_rsa_rr[i - 1] && s_rsa_rr[i] >= s_rsa_rr[i + 1]) {
                if ((s_rsa_rr[i] - trough_val) >= 150 && (last_peak < 0 || (i - last_peak) >= 2)) {
                    if (last_peak >= 0) {
                        uint32_t seg = 0u;
                        int k;
                        for (k = last_peak + 1; k <= i; k++) {
                            seg += (uint32_t)d->rr_list[k].rr_d10;
                        }
                        if (seg >= 18000u && seg <= 100000u) {
                            total_cycle_d10 += seg;
                            cycles++;
                        }
                    }
                    last_peak = i;
                    trough_val = s_rsa_rr[i];
                }
            }
        }
        if (cycles >= 3 && total_cycle_d10 > 0u) {
            int32_t r10 = (int32_t)u64_div_u32((uint64_t)cycles * 6000000ULL, total_cycle_d10);
            if (r10 >= 60 && r10 <= 320) {
                d->resp_d10 = r10;
                d->has_resp = 1;
            }
        }
    }
}

/* --- Recent in-memory history snapshot for UI detail page --- */
struct hist_entry_s {
    uint64_t ts;
    int32_t rmssd_d10;
    int32_t sdnn_d10;
    int32_t bpm_d10;
    int32_t readiness;
    int32_t temp_c100;
    uint8_t has_temp;
    uint8_t is_sleeping;
    uint8_t valid;
};

/* --- Module global state --- */
struct hrv_mod_s {
    const struct canopus_context_v1 *ctx;
    int32_t timer_id;
    void *lv_timer;
    int32_t qa_cmd_timer_id;
    void *qa_cmd_timer;
    uint64_t last_ui_ev_ms;
    int in_lv_timer;
    int in_ui_event;
    int qa_live_synced;
    uint32_t qa_poll_ticks;
    int32_t wake_lock_id;
    int active;

    int fd_offbody;
    int fd_wear_state;
    int fd_sleep;
    int fd_sleep_flag;
    int fd_hr;
    int fd_screen;
    int fd_battery;
    int events_opened;

    int fd_ppg1;
    int fd_ppg2;
    int fd_acc;
    int fd_gyro;
    int fd_temp;
    int fd_baro;

    int is_wrist;
    int is_sleeping;
    int sleep_stage;
    int sleep_flag;
    uint32_t sys_hr_bpm;
    int screen_on;
    int is_charging;

    int32_t temp_c100;       /* 0.01 C units (e.g. 33.45 C = 3345) */
    int64_t temp_sum_c100;
    uint32_t temp_cnt;
    int temp_src;            /* 1 = sensor_temp1, 2 = accel0 die fallback */
    int has_temp;
    int32_t temp_delta_c100; /* signed deviation vs personal baseline */
    int has_temp_delta;
    int cold_perfusion;

    int32_t baro_hpa10;      /* 0.1 hPa units (e.g. 1013.2 hPa = 10132) */
    int32_t alt_m;           /* integer barometric altitude estimate (m) */
    int has_baro;
    int high_alt;

    /* Personal EWMA baselines persisted in hrv_config.txt */
    int32_t base_n;
    int32_t base_rmssd_d10;
    int32_t base_bpm_d10;
    int32_t base_temp_c100;
    int32_t base_resp_d10;

    int32_t readiness;       /* 0..100 multimodal readiness score */
    int has_readiness;
    int32_t confidence;      /* 0..100 signal confidence score */

    int ch_mode;
    int sched_mode;
    uint64_t next_auto_sec;

    int running;
    int is_manual;
    uint64_t start_sec;
    uint64_t last_live_sec;
    char status_tag[20];
    uint32_t completed_runs;

    int has_last_result;
    int32_t last_rmssd_d10;
    int32_t last_sdnn_d10;
    int32_t last_pnn50_d10;
    int32_t last_bpm_d10;
    int32_t last_resp_d10;
    int last_has_resp;
    uint64_t last_result_ts;

    struct hist_entry_s hist[HIST_RING_CAP];
    uint32_t hist_count;

    struct canopus_ui_context_v1 *ui_ctx;
    int ui_open;
    int cfg_loaded;
    uint32_t route;

    struct hrv_dsp_s dsp;
};

static struct hrv_mod_s s_mod;
static char s_json_buf[640];
static char s_hist_buf[576];
static char s_cfg_buf[160];
static struct sensor_ppgd_s s_ppg1_buf[16];
static struct sensor_ppgd_s s_ppg2_buf[16];
static struct sensor_accel_s s_acc_buf[16];
static struct sensor_gyro_s s_gyro_buf[16];
static struct sensor_temp_s s_temp_buf[4];
static struct sensor_baro_s s_baro_buf[4];

static void set_status_tag(const char *tag)
{
    uint32_t i = 0u;
    while (tag[i] != '\0' && i + 1u < (uint32_t)sizeof(s_mod.status_tag)) {
        s_mod.status_tag[i] = tag[i];
        i++;
    }
    s_mod.status_tag[i] = '\0';
}

static uint64_t get_now_sec(const struct canopus_context_v1 *ctx)
{
    if (ctx != 0 && ctx->time != 0 && ctx->time->realtime_ms != 0) {
        return u64_div_u32(ctx->time->realtime_ms(ctx), 1000u);
    }
    return 0ULL;
}

static int is_smart_mode(int mode)
{
    return (mode == 1 || mode == 2 || mode == 3);
}

static uint64_t align_next_slot(uint64_t now, uint32_t slot_sec, uint32_t min_gap_sec)
{
    uint64_t next;
    if (slot_sec == 0u) return 0ULL;
    if (now < 1700000000ULL) {
        return now + (uint64_t)((min_gap_sec > 0u) ? min_gap_sec : slot_sec);
    }
    next = (u64_div_u32(now, slot_sec) + 1ULL) * (uint64_t)slot_sec;
    while (next - now < (uint64_t)min_gap_sec) {
        next += (uint64_t)slot_sec;
    }
    return next;
}

static uint64_t schedule_next_auto(uint64_t now, int is_backoff)
{
    uint32_t slot, min_gap;
    if (s_mod.sched_mode == 0) return 0ULL;
    if (is_smart_mode(s_mod.sched_mode)) {
        if (is_backoff) {
            return align_next_slot(now, WALLCLOCK_SLOT_SEC, 480u);
        }
        if (s_mod.sched_mode == 2) {
            return align_next_slot(now, WALLCLOCK_SLOT_SEC,
                                   s_mod.is_sleeping ? HIGH_SLEEP_MIN_GAP_SEC : HIGH_AWAKE_MIN_GAP_SEC);
        }
        if (s_mod.sched_mode == 3) {
            return align_next_slot(now, WALLCLOCK_SLOT_SEC,
                                   s_mod.is_sleeping ? ECO_SLEEP_MIN_GAP_SEC : ECO_AWAKE_MIN_GAP_SEC);
        }
        return align_next_slot(now, WALLCLOCK_SLOT_SEC,
                               s_mod.is_sleeping ? SMART_SLEEP_MIN_GAP_SEC : SMART_AWAKE_MIN_GAP_SEC);
    }
    slot = (uint32_t)s_mod.sched_mode * 60u;
    if (is_backoff) {
        uint32_t bslot = (slot < WALLCLOCK_SLOT_SEC) ? slot : WALLCLOCK_SLOT_SEC;
        min_gap = (bslot > 120u) ? (bslot - 120u) : 60u;
        return align_next_slot(now, bslot, min_gap);
    }
    min_gap = (slot > 120u) ? (slot - 120u) : 60u;
    return align_next_slot(now, slot, min_gap);
}

/* --- Module config & personal baseline persistence via ctx->fs --- */
static void save_config(const struct canopus_context_v1 *ctx)
{
    struct sbuf_s b;
    if (ctx == 0 || ctx->fs == 0 || ctx->fs->write_all == 0) return;
    sb_init(&b, s_cfg_buf, (uint32_t)sizeof(s_cfg_buf));
    sb_str(&b, "ch="); sb_i32(&b, s_mod.ch_mode);
    sb_str(&b, "\nmode="); sb_i32(&b, s_mod.sched_mode);
    sb_str(&b, "\nbn="); sb_i32(&b, s_mod.base_n);
    sb_str(&b, "\nbrm="); sb_i32(&b, s_mod.base_rmssd_d10);
    sb_str(&b, "\nbhr="); sb_i32(&b, s_mod.base_bpm_d10);
    sb_str(&b, "\nbtp="); sb_i32(&b, s_mod.base_temp_c100);
    sb_str(&b, "\nbrp="); sb_i32(&b, s_mod.base_resp_d10);
    sb_ch(&b, '\n');
    (void)ctx->fs->write_all(ctx, FS_CFG_NAME, s_cfg_buf, b.pos);
}

static void load_config(const struct canopus_context_v1 *ctx)
{
    int32_t n;
    uint32_t i = 0u;
    if (ctx == 0 || ctx->fs == 0 || ctx->fs->read_all == 0) return;
    n = ctx->fs->read_all(ctx, FS_CFG_NAME, s_cfg_buf, (uint32_t)(sizeof(s_cfg_buf) - 1u));
    if (n <= 0) return;
    s_cfg_buf[n] = '\0';
    while (i < (uint32_t)n) {
        const char *line = s_cfg_buf + i;
        int32_t val = 0;
        if (str_eq_prefix(line, "ch=12")) s_mod.ch_mode = 12;
        else if (str_eq_prefix(line, "ch=1")) s_mod.ch_mode = 1;
        else if (str_eq_prefix(line, "ch=2")) s_mod.ch_mode = 2;
        else if (str_eq_prefix(line, "mode=0")) s_mod.sched_mode = 0;
        else if (str_eq_prefix(line, "mode=15")) s_mod.sched_mode = 15;
        else if (str_eq_prefix(line, "mode=30")) s_mod.sched_mode = 30;
        else if (str_eq_prefix(line, "mode=5")) s_mod.sched_mode = 5;
        else if (str_eq_prefix(line, "mode=3")) s_mod.sched_mode = 3;
        else if (str_eq_prefix(line, "mode=2")) s_mod.sched_mode = 2;
        else if (str_eq_prefix(line, "mode=1")) s_mod.sched_mode = 1;
        else if (str_eq_prefix(line, "bn=") && parse_i32(line + 3, &val) && val >= 0 && val <= 9999) {
            s_mod.base_n = val;
        } else if (str_eq_prefix(line, "brm=") && parse_i32(line + 4, &val) && val >= 50 && val <= 3000) {
            s_mod.base_rmssd_d10 = val;
        } else if (str_eq_prefix(line, "bhr=") && parse_i32(line + 4, &val) && val >= 350 && val <= 1600) {
            s_mod.base_bpm_d10 = val;
        } else if (str_eq_prefix(line, "btp=") && parse_i32(line + 4, &val) && val >= 2000 && val <= 4200) {
            s_mod.base_temp_c100 = val;
        } else if (str_eq_prefix(line, "brp=") && parse_i32(line + 4, &val) && val >= 60 && val <= 320) {
            s_mod.base_resp_d10 = val;
        }
        while (i < (uint32_t)n && s_cfg_buf[i] != '\n') i++;
        if (i < (uint32_t)n) i++;
    }
}

static void reset_personal_baseline(const struct canopus_context_v1 *ctx)
{
    s_mod.base_n = 0;
    s_mod.base_rmssd_d10 = 0;
    s_mod.base_bpm_d10 = 0;
    s_mod.base_temp_c100 = 0;
    s_mod.base_resp_d10 = 0;
    s_mod.has_temp_delta = 0;
    s_mod.temp_delta_c100 = 0;
    save_config(ctx);
}

/* --- Multimodal signal confidence, temperature delta & readiness fusion --- */
static void compute_multimodal_readiness(const struct canopus_context_v1 *ctx, int update_baseline)
{
    int32_t conf = 100;
    int32_t pen;

    if (s_mod.dsp.rr_count < MIN_VALID_BEATS) conf -= 45;
    else if (s_mod.dsp.rr_count < 30) conf -= 15;

    if (s_mod.dsp.valid_pairs < MIN_VALID_PAIRS) conf -= 35;
    else if (s_mod.dsp.valid_pairs < 20) conf -= 12;

    pen = (int32_t)(s_mod.dsp.motion_rejected * 2u);
    if (pen > 25) pen = 25;
    conf -= pen;

    pen = (int32_t)(s_mod.dsp.outlier_rejected * 3u);
    if (pen > 15) pen = 15;
    conf -= pen;

    pen = (int32_t)(s_mod.dsp.agc_changes * 4u);
    if (pen > 12) pen = 12;
    conf -= pen;

    s_mod.cold_perfusion = (s_mod.has_temp && s_mod.temp_c100 < COLD_SKIN_C100) ? 1 : 0;
    if (s_mod.cold_perfusion) conf -= 15;

    if (conf < 0) conf = 0;
    if (conf > 100) conf = 100;
    s_mod.confidence = conf;

    if (s_mod.has_temp && s_mod.base_temp_c100 > 0) {
        s_mod.temp_delta_c100 = s_mod.temp_c100 - s_mod.base_temp_c100;
        s_mod.has_temp_delta = 1;
    } else {
        s_mod.temp_delta_c100 = 0;
        s_mod.has_temp_delta = 0;
    }

    if (!s_mod.dsp.has_metrics) {
        return;
    }

    {
        int32_t score = 70;
        if (s_mod.base_n > 0 && s_mod.base_rmssd_d10 > 0 && s_mod.base_bpm_d10 > 0) {
            int32_t r_pct = ((s_mod.dsp.rmssd_d10 - s_mod.base_rmssd_d10) * 100) / s_mod.base_rmssd_d10;
            int32_t hr_diff = (s_mod.base_bpm_d10 - s_mod.dsp.bpm_d10) / 10;
            if (r_pct > 60) r_pct = 60;
            if (r_pct < -60) r_pct = -60;
            score += r_pct / 2;

            hr_diff *= 2;
            if (hr_diff > 15) hr_diff = 15;
            if (hr_diff < -20) hr_diff = -20;
            score += hr_diff;
        } else {
            int32_t r_adj = (s_mod.dsp.rmssd_d10 - 400) / 20;
            int32_t h_adj = (650 - s_mod.dsp.bpm_d10) / 10;
            if (r_adj > 25) r_adj = 25;
            if (r_adj < -25) r_adj = -25;
            if (h_adj > 10) h_adj = 10;
            if (h_adj < -15) h_adj = -15;
            score += r_adj + h_adj;
        }

        if (s_mod.has_temp_delta) {
            if (s_mod.temp_delta_c100 > 50) {
                int32_t tp = (s_mod.temp_delta_c100 - 50) / 5;
                if (tp > 25) tp = 25;
                score -= tp;
            } else if (s_mod.temp_delta_c100 < -100) {
                int32_t tp = (-s_mod.temp_delta_c100 - 100) / 10;
                if (tp > 10) tp = 10;
                score -= tp;
            }
        }

        if (s_mod.dsp.has_resp && s_mod.base_resp_d10 > 0) {
            int32_t r_over = s_mod.dsp.resp_d10 - (s_mod.base_resp_d10 + 15);
            if (r_over > 0) {
                int32_t rp = r_over / 3;
                if (rp > 15) rp = 15;
                score -= rp;
            }
        }

        if (score < 0) score = 0;
        if (score > 100) score = 100;
        s_mod.readiness = score;
        s_mod.has_readiness = 1;
    }

    /* Update personal EWMA baselines only on clean, non-high-altitude, warm-skin runs */
    if (update_baseline && s_mod.confidence >= 60 && !s_mod.high_alt && !s_mod.cold_perfusion) {
        if (s_mod.base_n == 0) {
            s_mod.base_rmssd_d10 = s_mod.dsp.rmssd_d10;
            s_mod.base_bpm_d10 = s_mod.dsp.bpm_d10;
            if (s_mod.has_temp) s_mod.base_temp_c100 = s_mod.temp_c100;
            if (s_mod.dsp.has_resp) s_mod.base_resp_d10 = s_mod.dsp.resp_d10;
            s_mod.base_n = 1;
        } else {
            s_mod.base_rmssd_d10 = (s_mod.base_rmssd_d10 * 7 + s_mod.dsp.rmssd_d10 + 4) / 8;
            s_mod.base_bpm_d10 = (s_mod.base_bpm_d10 * 7 + s_mod.dsp.bpm_d10 + 4) / 8;
            if (s_mod.has_temp) {
                if (s_mod.base_temp_c100 == 0) s_mod.base_temp_c100 = s_mod.temp_c100;
                else s_mod.base_temp_c100 = (s_mod.base_temp_c100 * 7 + s_mod.temp_c100 + 4) / 8;
            }
            if (s_mod.dsp.has_resp) {
                if (s_mod.base_resp_d10 == 0) s_mod.base_resp_d10 = s_mod.dsp.resp_d10;
                else s_mod.base_resp_d10 = (s_mod.base_resp_d10 * 7 + s_mod.dsp.resp_d10 + 4) / 8;
            }
            if (s_mod.base_n < 9999) s_mod.base_n++;
        }
        save_config(ctx);
    }
}

/* --- JSON telemetry builders --- */
static uint32_t build_live_json(char *out, uint32_t cap, uint64_t now, const char *status)
{
    struct sbuf_s b;
    int32_t elapsed = 0;
    uint32_t raw_show;
    if (s_mod.running && now >= s_mod.start_sec) {
        uint64_t d = now - s_mod.start_sec;
        elapsed = (d > (uint64_t)DURATION_SEC) ? DURATION_SEC : (int32_t)d;
    }
    raw_show = (s_mod.ch_mode == 2) ? s_mod.dsp.ch2.last_raw : s_mod.dsp.ch1.last_raw;

    sb_init(&b, out, cap);
    sb_str(&b, "{\"st\":\""); sb_str(&b, status);
    sb_str(&b, "\",\"run\":"); sb_i32(&b, s_mod.running);
    sb_str(&b, ",\"sec\":"); sb_i32(&b, elapsed);
    sb_str(&b, ",\"ch\":"); sb_i32(&b, s_mod.ch_mode);
    sb_str(&b, ",\"wrist\":"); sb_i32(&b, s_mod.is_wrist);
    sb_str(&b, ",\"chg\":"); sb_i32(&b, s_mod.is_charging);
    sb_str(&b, ",\"slp\":"); sb_i32(&b, s_mod.is_sleeping);
    sb_str(&b, ",\"slp_s\":"); sb_i32(&b, s_mod.sleep_stage);
    sb_str(&b, ",\"slp_f\":"); sb_i32(&b, s_mod.sleep_flag);
    sb_str(&b, ",\"mode\":"); sb_i32(&b, s_mod.sched_mode);
    sb_str(&b, ",\"beats\":"); sb_i32(&b, s_mod.dsp.rr_count);
    sb_str(&b, ",\"pairs\":"); sb_i32(&b, s_mod.dsp.valid_pairs);
    sb_str(&b, ",\"raw\":"); sb_u32(&b, raw_show);
    sb_str(&b, ",\"a1\":"); sb_i32(&b, s_mod.dsp.ch1.env_q8 >> 8);
    sb_str(&b, ",\"a2\":"); sb_i32(&b, s_mod.dsp.ch2.env_q8 >> 8);
    sb_str(&b, ",\"c12\":"); sb_i32(&b, s_mod.dsp.ch2_sign);
    sb_str(&b, ",\"agc\":"); sb_u32(&b, s_mod.dsp.agc_changes);
    sb_str(&b, ",\"mot\":"); sb_u32(&b, s_mod.dsp.motion_rejected);
    sb_str(&b, ",\"out\":"); sb_u32(&b, s_mod.dsp.outlier_rejected);
    sb_str(&b, ",\"acc_max\":"); sb_d2(&b, (s_mod.dsp.acc_max_milli + 5) / 10);
    sb_str(&b, ",\"gyro\":"); sb_u32(&b, s_mod.dsp.gyro_rejected);
    sb_str(&b, ",\"gyro_max\":"); sb_i32(&b, s_mod.dsp.gyro_max_mrad);
    sb_str(&b, ",\"conf\":"); sb_i32(&b, s_mod.confidence);
    if (s_mod.has_readiness) {
        sb_str(&b, ",\"rdy\":"); sb_i32(&b, s_mod.readiness);
    }
    if (s_mod.dsp.has_metrics) {
        sb_str(&b, ",\"rmssd\":"); sb_d1(&b, s_mod.dsp.rmssd_d10);
        sb_str(&b, ",\"sdnn\":");  sb_d1(&b, s_mod.dsp.sdnn_d10);
        sb_str(&b, ",\"pnn50\":"); sb_d1(&b, s_mod.dsp.pnn50_d10);
        sb_str(&b, ",\"bpm\":");   sb_d1(&b, s_mod.dsp.bpm_d10);
        if (s_mod.dsp.has_resp) {
            sb_str(&b, ",\"resp\":"); sb_d1(&b, s_mod.dsp.resp_d10);
        }
    } else if (s_mod.has_last_result) {
        sb_str(&b, ",\"rmssd\":"); sb_d1(&b, s_mod.last_rmssd_d10);
        sb_str(&b, ",\"sdnn\":");  sb_d1(&b, s_mod.last_sdnn_d10);
        sb_str(&b, ",\"pnn50\":"); sb_d1(&b, s_mod.last_pnn50_d10);
        sb_str(&b, ",\"bpm\":");   sb_d1(&b, s_mod.last_bpm_d10);
        if (s_mod.last_has_resp) {
            sb_str(&b, ",\"resp\":"); sb_d1(&b, s_mod.last_resp_d10);
        }
    }
    if (s_mod.has_temp) {
        sb_str(&b, ",\"temp\":"); sb_d2(&b, s_mod.temp_c100);
        sb_str(&b, ",\"cold\":"); sb_i32(&b, s_mod.cold_perfusion);
    }
    if (s_mod.has_temp_delta) {
        sb_str(&b, ",\"td\":"); sb_d2(&b, s_mod.temp_delta_c100);
    }
    if (s_mod.has_baro) {
        sb_str(&b, ",\"baro\":"); sb_d1(&b, s_mod.baro_hpa10);
        sb_str(&b, ",\"alt\":"); sb_i32(&b, s_mod.alt_m);
        sb_str(&b, ",\"hi_alt\":"); sb_i32(&b, s_mod.high_alt);
    }
    sb_str(&b, ",\"bn\":"); sb_i32(&b, s_mod.base_n);
    sb_str(&b, ",\"ts\":"); sb_u64(&b, now);
    sb_str(&b, "}\n");
    return b.pos;
}

static void write_live_json(const struct canopus_context_v1 *ctx, uint64_t now, const char *status)
{
    uint32_t len;
    set_status_tag(status);
    len = build_live_json(s_json_buf, (uint32_t)sizeof(s_json_buf), now, status);
    if (ctx != 0 && ctx->fs != 0 && ctx->fs->write_all != 0) {
        (void)ctx->fs->write_all(ctx, FS_LIVE_NAME, s_json_buf, len);
    }
    if (!hrv_builtin_daemon_active()) {
        int qfd = nuttx_open(QA_HRV_LIVE_TMP, NUTTX_O_WRONLY | NUTTX_O_CREAT | NUTTX_O_TRUNC, 0644);
        if (qfd >= 0) {
            (void)nuttx_write(qfd, s_json_buf, len);
            nuttx_close(qfd);
            if (nuttx_rename(QA_HRV_LIVE_TMP, QA_HRV_LIVE_PATH) == 0) {
                s_mod.qa_live_synced = 1;
            }
        }
    }
}

static void push_connect_json(const struct canopus_context_v1 *ctx, const char *buf, uint32_t len)
{
    if (ctx == 0 || ctx->connect == 0 || ctx->connect->send == 0) return;
    if (ctx->connect->remote_listening != 0 && !ctx->connect->remote_listening(ctx)) return;
    if (len > CANOPUS_CONNECT_DATA_MAX) len = CANOPUS_CONNECT_DATA_MAX;
    (void)ctx->connect->send(ctx, CANOPUS_CONNECT_TEXT, buf, len);
}

static void record_history_in_mem(uint64_t now)
{
    int i;
    for (i = HIST_RING_CAP - 1; i > 0; i--) {
        s_mod.hist[i] = s_mod.hist[i - 1];
    }
    s_mod.hist[0].ts = now;
    s_mod.hist[0].rmssd_d10 = s_mod.dsp.rmssd_d10;
    s_mod.hist[0].sdnn_d10 = s_mod.dsp.sdnn_d10;
    s_mod.hist[0].bpm_d10 = s_mod.dsp.bpm_d10;
    s_mod.hist[0].readiness = s_mod.has_readiness ? s_mod.readiness : -1;
    s_mod.hist[0].temp_c100 = s_mod.temp_c100;
    s_mod.hist[0].has_temp = (uint8_t)(s_mod.has_temp ? 1u : 0u);
    s_mod.hist[0].is_sleeping = (uint8_t)(s_mod.is_sleeping ? 1u : 0u);
    s_mod.hist[0].valid = 1u;
    if (s_mod.hist_count < HIST_RING_CAP) s_mod.hist_count++;
}

/* Returns: 1 = saved, 0 = skipped (low quality), -1 = QuickApp file write failed */
static int save_history_record(const struct canopus_context_v1 *ctx, uint64_t now)
{
    struct sbuf_s b;
    int32_t fd;
    int qa_ok = 1;
    if (!s_mod.dsp.has_metrics ||
        s_mod.dsp.rr_count < MIN_VALID_BEATS ||
        s_mod.dsp.valid_pairs < MIN_VALID_PAIRS) {
        return 0;
    }

    s_mod.has_last_result = 1;
    s_mod.last_rmssd_d10 = s_mod.dsp.rmssd_d10;
    s_mod.last_sdnn_d10 = s_mod.dsp.sdnn_d10;
    s_mod.last_pnn50_d10 = s_mod.dsp.pnn50_d10;
    s_mod.last_bpm_d10 = s_mod.dsp.bpm_d10;
    s_mod.last_resp_d10 = s_mod.dsp.resp_d10;
    s_mod.last_has_resp = s_mod.dsp.has_resp;
    s_mod.last_result_ts = now;
    s_mod.completed_runs++;
    record_history_in_mem(now);

    sb_init(&b, s_hist_buf, (uint32_t)sizeof(s_hist_buf));
    sb_str(&b, "{\"ts\":"); sb_u64(&b, now);
    sb_str(&b, ",\"ch\":"); sb_i32(&b, s_mod.ch_mode);
    sb_str(&b, ",\"rmssd\":"); sb_d1(&b, s_mod.dsp.rmssd_d10);
    sb_str(&b, ",\"sdnn\":");  sb_d1(&b, s_mod.dsp.sdnn_d10);
    sb_str(&b, ",\"pnn50\":"); sb_d1(&b, s_mod.dsp.pnn50_d10);
    sb_str(&b, ",\"bpm\":");   sb_d1(&b, s_mod.dsp.bpm_d10);
    sb_str(&b, ",\"beats\":"); sb_i32(&b, s_mod.dsp.rr_count);
    sb_str(&b, ",\"pairs\":"); sb_i32(&b, s_mod.dsp.valid_pairs);
    sb_str(&b, ",\"a1\":");    sb_i32(&b, s_mod.dsp.ch1.env_q8 >> 8);
    sb_str(&b, ",\"a2\":");    sb_i32(&b, s_mod.dsp.ch2.env_q8 >> 8);
    sb_str(&b, ",\"c12\":");   sb_i32(&b, s_mod.dsp.ch2_sign);
    sb_str(&b, ",\"slp\":");   sb_i32(&b, s_mod.is_sleeping);
    sb_str(&b, ",\"slp_s\":"); sb_i32(&b, s_mod.sleep_stage);
    sb_str(&b, ",\"slp_f\":"); sb_i32(&b, s_mod.sleep_flag);
    sb_str(&b, ",\"man\":");   sb_i32(&b, s_mod.is_manual);
    sb_str(&b, ",\"agc\":");   sb_u32(&b, s_mod.dsp.agc_changes);
    sb_str(&b, ",\"mot\":");   sb_u32(&b, s_mod.dsp.motion_rejected);
    sb_str(&b, ",\"out\":");   sb_u32(&b, s_mod.dsp.outlier_rejected);
    sb_str(&b, ",\"acc_max\":"); sb_d2(&b, (s_mod.dsp.acc_max_milli + 5) / 10);
    sb_str(&b, ",\"gyro\":"); sb_u32(&b, s_mod.dsp.gyro_rejected);
    sb_str(&b, ",\"gyro_max\":"); sb_i32(&b, s_mod.dsp.gyro_max_mrad);
    sb_str(&b, ",\"conf\":"); sb_i32(&b, s_mod.confidence);
    if (s_mod.has_readiness) {
        sb_str(&b, ",\"rdy\":"); sb_i32(&b, s_mod.readiness);
    }
    if (s_mod.dsp.has_resp) {
        sb_str(&b, ",\"resp\":"); sb_d1(&b, s_mod.dsp.resp_d10);
    }
    if (s_mod.has_temp) {
        sb_str(&b, ",\"temp\":"); sb_d2(&b, s_mod.temp_c100);
        sb_str(&b, ",\"cold\":"); sb_i32(&b, s_mod.cold_perfusion);
    }
    if (s_mod.has_temp_delta) {
        sb_str(&b, ",\"td\":"); sb_d2(&b, s_mod.temp_delta_c100);
    }
    if (s_mod.has_baro) {
        sb_str(&b, ",\"baro\":"); sb_d1(&b, s_mod.baro_hpa10);
        sb_str(&b, ",\"alt\":"); sb_i32(&b, s_mod.alt_m);
        sb_str(&b, ",\"hi_alt\":"); sb_i32(&b, s_mod.high_alt);
    }
    sb_str(&b, "}\n");

    if (ctx != 0 && ctx->fs != 0 && ctx->fs->open != 0) {
        fd = ctx->fs->open(ctx, FS_HIST_NAME,
                           CANOPUS_FS_WRITE | CANOPUS_FS_APPEND | CANOPUS_FS_CREATE);
        if (fd >= 0) {
            (void)ctx->fs->write(ctx, fd, s_hist_buf, b.pos);
            (void)ctx->fs->close(ctx, fd);
        }
    }
    if (!hrv_builtin_daemon_active()) {
        int qfd = nuttx_open(QA_HRV_HIST_PATH, NUTTX_O_WRONLY | NUTTX_O_CREAT | NUTTX_O_APPEND, 0644);
        if (qfd >= 0) {
            int w = nuttx_write(qfd, s_hist_buf, b.pos);
            nuttx_close(qfd);
            if (w != (int)b.pos) qa_ok = 0;
        } else {
            qa_ok = 0;
        }
    }
    push_connect_json(ctx, s_hist_buf, b.pos);
    return qa_ok ? 1 : -1;
}

/* --- Forward declarations for UI refresh --- */
static int32_t render_ui(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui);

static void ui_refresh_task(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)user_data;
    if (!s_mod.ui_open || s_mod.ui_ctx == 0) return;
    (void)render_ui(ctx, s_mod.ui_ctx);
}

static void request_ui_refresh(const struct canopus_context_v1 *ctx)
{
    if (!s_mod.ui_open || s_mod.ui_ctx == 0 || s_mod.in_ui_event) return;
    if (s_mod.in_lv_timer) {
        (void)render_ui(ctx, s_mod.ui_ctx);
        return;
    }
    if (ctx != 0 && ctx->ui != 0 && ctx->ui->post != 0) {
        (void)ctx->ui->post(ctx, ui_refresh_task, 0);
    }
}

static void hrv_timer_cb(const struct canopus_context_v1 *ctx, int32_t timer_id, void *user_data);

static void hrv_lv_timer_cb(void *timer)
{
    (void)timer;
    if (!s_mod.active || s_mod.ctx == 0) return;
    s_mod.in_lv_timer = 1;
    hrv_timer_cb(s_mod.ctx, 0, 0);
    s_mod.in_lv_timer = 0;
}

/* Lazily open lightweight non-blocking uORB event topics after boot (mirrors hrv_daemon.c) */
static void ensure_event_topics_open(void)
{
    int flags = NUTTX_O_RDONLY | NUTTX_O_NONBLOCK | NUTTX_O_CLOEXEC;
    if (s_mod.events_opened) return;
    s_mod.events_opened = 1;
    s_mod.fd_offbody    = nuttx_open(DEV_OFFBODY,    flags, 0);
    s_mod.fd_wear_state = nuttx_open(DEV_WEAR_STATE, flags, 0);
    s_mod.fd_sleep      = nuttx_open(DEV_SLEEP,      flags, 0);
    s_mod.fd_sleep_flag = nuttx_open(DEV_SLEEP_FLAG, flags, 0);
    s_mod.fd_screen     = nuttx_open(DEV_SCREEN,     flags, 0);
    s_mod.fd_battery    = nuttx_open(DEV_BATTERY,    flags, 0);
}

/* --- Bounded uORB event topic polling (aligned with hrv_daemon.c) ---
 * Returns bitmask: bit 0 = wrist changed, bit 1 = sleep changed, bit 2 = charging changed. */
static int poll_event_topics(void)
{
    struct algo_u64_u32_s ev;
    uint8_t obuf[16];
    uint8_t sbuf[24];
    uint8_t bbuf[32];
    uint8_t sflag;
    int lim;
    int prev_wrist = s_mod.is_wrist;
    int prev_sleep = s_mod.is_sleeping;
    int prev_chg   = s_mod.is_charging;
    int changed = 0;

    if (s_mod.fd_offbody >= 0) {
        for (lim = 0; lim < 8 && nuttx_read(s_mod.fd_offbody, obuf, (uint32_t)sizeof(obuf)) == (int)sizeof(obuf); lim++) {
            s_mod.is_wrist = (obuf[8] != 0u) ? 1 : 0;
        }
    }
    if (s_mod.fd_wear_state >= 0) {
        for (lim = 0; lim < 8 && nuttx_read(s_mod.fd_wear_state, &ev, (uint32_t)sizeof(ev)) == (int)sizeof(ev); lim++) {
            if (ev.val == 1u) {
                s_mod.is_wrist = 1;
            } else if (ev.val == 2u) {
                s_mod.is_wrist = 0;
            }
        }
    }
    if (s_mod.fd_sleep >= 0) {
        for (lim = 0; lim < 8 && nuttx_read(s_mod.fd_sleep, sbuf, (uint32_t)sizeof(sbuf)) == (int)sizeof(sbuf); lim++) {
            uint8_t st = sbuf[0];
            s_mod.sleep_stage = (int)st;
            if (st == 3u || st == 5u) {
                s_mod.is_sleeping = 1;
            } else if (st == 4u) {
                s_mod.is_sleeping = 0;
            }
        }
    }
    if (s_mod.fd_sleep_flag >= 0) {
        for (lim = 0; lim < 8 && nuttx_read(s_mod.fd_sleep_flag, &sflag, 1u) == 1; lim++) {
            s_mod.sleep_flag = (int)sflag;
        }
    }
    if (s_mod.fd_hr >= 0) {
        for (lim = 0; lim < 8 && nuttx_read(s_mod.fd_hr, &ev, (uint32_t)sizeof(ev)) == (int)sizeof(ev); lim++) {
            if (ev.val >= 35u && ev.val <= 220u) s_mod.sys_hr_bpm = ev.val;
        }
    }
    if (s_mod.fd_screen >= 0) {
        for (lim = 0; lim < 8 && nuttx_read(s_mod.fd_screen, &ev, (uint32_t)sizeof(ev)) == (int)sizeof(ev); lim++) {
            s_mod.screen_on = (ev.val != 0u) ? 1 : 0;
        }
    }
    if (s_mod.fd_battery >= 0) {
        for (lim = 0; lim < 8 && nuttx_read(s_mod.fd_battery, bbuf, (uint32_t)sizeof(bbuf)) == (int)sizeof(bbuf); lim++) {
            uint32_t online = (uint32_t)bbuf[12] | ((uint32_t)bbuf[13] << 8) |
                              ((uint32_t)bbuf[14] << 16) | ((uint32_t)bbuf[15] << 24);
            s_mod.is_charging = (online != 0u) ? 1 : 0;
        }
    }

    if (s_mod.is_wrist != prev_wrist) changed |= 1;
    if (s_mod.is_sleeping != prev_sleep) changed |= 2;
    if (s_mod.is_charging != prev_chg) changed |= 4;
    return changed;
}

/* --- Capture lifecycle --- */
static void release_wake_lock(const struct canopus_context_v1 *ctx)
{
    if (s_mod.wake_lock_id >= 0 && ctx != 0 && ctx->display != 0 &&
        ctx->display->release_wake_lock != 0) {
        (void)ctx->display->release_wake_lock(ctx, s_mod.wake_lock_id);
    }
    s_mod.wake_lock_id = -1;
}

static void stop_capture(const struct canopus_context_v1 *ctx, uint64_t now,
                         int save_res, const char *status, int is_backoff)
{
    int was_manual = s_mod.is_manual;

    if (s_mod.lv_timer != 0) {
        lv_timer_stop_and_del(s_mod.lv_timer);
        s_mod.lv_timer = 0;
    }
    if (s_mod.timer_id >= 0 && ctx != 0 && ctx->time != 0) {
        if (ctx->time->timer_stop != 0)    (void)ctx->time->timer_stop(ctx, s_mod.timer_id);
        if (ctx->time->timer_destroy != 0) (void)ctx->time->timer_destroy(ctx, s_mod.timer_id);
        s_mod.timer_id = -1;
    }
    nuttx_close(s_mod.fd_ppg1); s_mod.fd_ppg1 = -1;
    nuttx_close(s_mod.fd_ppg2); s_mod.fd_ppg2 = -1;
    nuttx_close(s_mod.fd_acc);  s_mod.fd_acc  = -1;
    nuttx_close(s_mod.fd_gyro); s_mod.fd_gyro = -1;
    nuttx_close(s_mod.fd_temp); s_mod.fd_temp = -1;
    nuttx_close(s_mod.fd_baro); s_mod.fd_baro = -1;
    nuttx_close(s_mod.fd_hr);   s_mod.fd_hr   = -1;
    s_mod.running = 0;
    release_wake_lock(ctx);

    if (save_res) {
        int save_rc;
        dsp_compute_metrics(&s_mod.dsp);
        compute_multimodal_readiness(ctx, 1);
        save_rc = save_history_record(ctx, now);
        if (save_rc == 0) {
            status = "done_low_quality";
        } else if (save_rc < 0) {
            status = "hist_write_err";
        }
        if (was_manual && ctx != 0) {
            if (ctx->haptics != 0 && ctx->haptics->vibrate != 0) {
                (void)ctx->haptics->vibrate(ctx, 40u);
            }
            if (ctx->notify != 0 && ctx->notify->post != 0 && s_mod.dsp.has_metrics) {
                char msg[112];
                struct sbuf_s b;
                sb_init(&b, msg, (uint32_t)sizeof(msg));
                if (s_mod.has_readiness) {
                    sb_str(&b, "准备度 "); sb_i32(&b, s_mod.readiness); sb_str(&b, " · ");
                }
                sb_str(&b, "RMSSD "); sb_d1(&b, s_mod.dsp.rmssd_d10);
                sb_str(&b, " ms · "); sb_d1(&b, s_mod.dsp.bpm_d10);
                sb_str(&b, " bpm");
                if (s_mod.has_temp) {
                    sb_str(&b, " · "); sb_d1(&b, (s_mod.temp_c100 + 5) / 10); sb_str(&b, "C");
                }
                (void)ctx->notify->post(ctx, "HRV 2.0 测量完成", msg);
            }
        }
    }

    s_mod.next_auto_sec = schedule_next_auto(now, is_backoff);
    write_live_json(ctx, now, status);
    request_ui_refresh(ctx);
}

static void start_capture(const struct canopus_context_v1 *ctx, uint64_t now, int is_manual)
{
    if (s_mod.running) return;
    if (!is_manual) {
        if (s_mod.is_charging) {
            s_mod.next_auto_sec = schedule_next_auto(now, 0);
            write_live_json(ctx, now, "skip_charging");
            request_ui_refresh(ctx);
            return;
        }
        if (!s_mod.is_wrist) {
            s_mod.next_auto_sec = schedule_next_auto(now, 0);
            write_live_json(ctx, now, "skip_off_wrist");
            request_ui_refresh(ctx);
            return;
        }
    }

    if (s_mod.ch_mode == 1 || s_mod.ch_mode == 12) {
        s_mod.fd_ppg1 = nuttx_open(DEV_PPG1, NUTTX_O_RDONLY | NUTTX_O_NONBLOCK | NUTTX_O_CLOEXEC, 0);
    }
    if (s_mod.ch_mode == 2 || s_mod.ch_mode == 12) {
        s_mod.fd_ppg2 = nuttx_open(DEV_PPG2, NUTTX_O_RDONLY | NUTTX_O_NONBLOCK | NUTTX_O_CLOEXEC, 0);
    }
    if (s_mod.fd_ppg1 < 0 && s_mod.fd_ppg2 < 0) {
        write_live_json(ctx, now, "ppg_open_err");
        request_ui_refresh(ctx);
        return;
    }

    /* Open only the verified hrv_daemon sensor set on the LVGL UI thread.
     * Avoid synchronous sensor_gyro0 / sensor_baro0 opens and display wake-lock
     * calls inside LVGL callbacks, which can deadlock the UI thread on non-HRV builds. */
    s_mod.fd_acc  = nuttx_open(DEV_ACC,  NUTTX_O_RDONLY | NUTTX_O_NONBLOCK | NUTTX_O_CLOEXEC, 0);
    s_mod.fd_gyro = -1;
    s_mod.fd_temp = nuttx_open(DEV_TEMP, NUTTX_O_RDONLY | NUTTX_O_NONBLOCK | NUTTX_O_CLOEXEC, 0);
    s_mod.fd_baro = -1;
    s_mod.fd_hr   = nuttx_open(DEV_HR,   NUTTX_O_RDONLY | NUTTX_O_NONBLOCK | NUTTX_O_CLOEXEC, 0);
    s_mod.has_temp = 0;
    s_mod.temp_c100 = 0;
    s_mod.temp_sum_c100 = 0LL;
    s_mod.temp_cnt = 0u;
    s_mod.temp_src = 0;
    s_mod.has_temp_delta = 0;
    s_mod.temp_delta_c100 = 0;
    s_mod.cold_perfusion = 0;
    s_mod.has_baro = 0;
    s_mod.baro_hpa10 = 0;
    s_mod.alt_m = 0;
    s_mod.high_alt = 0;
    s_mod.confidence = 0;
    dsp_reset(&s_mod.dsp);

    s_mod.running = 1;
    s_mod.is_manual = is_manual;
    s_mod.start_sec = now;
    s_mod.last_live_sec = now;
    if (s_mod.lv_timer == 0) {
        s_mod.lv_timer = lv_timer_start_200ms(hrv_lv_timer_cb);
    }
    write_live_json(ctx, now, is_manual ? "manual_run" : "auto_run");
    request_ui_refresh(ctx);
}

static void drain_capture_sensors(void)
{
    struct sensor_ppgd_s *b1 = s_ppg1_buf;
    struct sensor_ppgd_s *b2 = s_ppg2_buf;
    struct sensor_accel_s *acc_batch = s_acc_buf;
    struct sensor_gyro_s *gyro_batch = s_gyro_buf;
    struct sensor_temp_s *tb = s_temp_buf;
    struct sensor_baro_s *bb = s_baro_buf;
    int k1 = 0, k2 = 0;

    if (s_mod.fd_acc >= 0) {
        int na = nuttx_read(s_mod.fd_acc, acc_batch, (uint32_t)sizeof(s_acc_buf));
        if (na >= (int)sizeof(struct sensor_accel_s)) {
            int ka = na / (int)sizeof(struct sensor_accel_s);
            int i;
            for (i = 0; i < ka; i++) {
                dsp_feed_accel(&s_mod.dsp, &acc_batch[i]);
                /* Fallback skin/chassis temp from accel die when sensor_temp1 is absent */
                if (s_mod.temp_src != 1) {
                    int32_t tc = f32_bits_to_scaled(acc_batch[i].temp_f32, 100u);
                    if (tc >= 1500 && tc <= 4500) {
                        s_mod.temp_sum_c100 += (int64_t)tc;
                        s_mod.temp_cnt++;
                        s_mod.temp_c100 = (int32_t)u64_div_u32((uint64_t)s_mod.temp_sum_c100, s_mod.temp_cnt);
                        s_mod.has_temp = 1;
                        s_mod.temp_src = 2;
                    }
                }
            }
        }
    }
    if (s_mod.fd_gyro >= 0) {
        int ng = nuttx_read(s_mod.fd_gyro, gyro_batch, (uint32_t)sizeof(s_gyro_buf));
        if (ng >= (int)sizeof(struct sensor_gyro_s)) {
            int kg = ng / (int)sizeof(struct sensor_gyro_s);
            int i;
            for (i = 0; i < kg; i++) {
                dsp_feed_gyro(&s_mod.dsp, &gyro_batch[i]);
            }
        }
    }
    if (s_mod.fd_temp >= 0) {
        int nt = nuttx_read(s_mod.fd_temp, tb, (uint32_t)sizeof(s_temp_buf));
        if (nt >= (int)sizeof(struct sensor_temp_s)) {
            int kt = nt / (int)sizeof(struct sensor_temp_s);
            int i;
            for (i = 0; i < kt; i++) {
                int32_t tc = f32_bits_to_scaled(tb[i].temp_f32, 100u);
                if (tc >= 1500 && tc <= 4800) {
                    if (s_mod.temp_src != 1) {
                        s_mod.temp_sum_c100 = 0LL;
                        s_mod.temp_cnt = 0u;
                        s_mod.temp_src = 1;
                    }
                    s_mod.temp_sum_c100 += (int64_t)tc;
                    s_mod.temp_cnt++;
                    s_mod.temp_c100 = (int32_t)u64_div_u32((uint64_t)s_mod.temp_sum_c100, s_mod.temp_cnt);
                    s_mod.has_temp = 1;
                }
            }
        }
    }
    if (s_mod.fd_baro >= 0) {
        int nb = nuttx_read(s_mod.fd_baro, bb, (uint32_t)sizeof(s_baro_buf));
        if (nb >= (int)sizeof(struct sensor_baro_s)) {
            int kb = nb / (int)sizeof(struct sensor_baro_s);
            int i;
            for (i = 0; i < kb; i++) {
                int32_t p10 = f32_bits_to_scaled(bb[i].pressure_f32, 10u);
                int32_t hpa10 = 0;
                if (p10 >= 3000 && p10 <= 12000) {
                    hpa10 = p10;
                } else if (p10 >= 300000 && p10 <= 1200000) {
                    hpa10 = p10 / 100;
                }
                if (hpa10 > 0) {
                    int32_t pa = hpa10 * 10;
                    s_mod.baro_hpa10 = hpa10;
                    s_mod.alt_m = ((101325 - pa) * 84) / 1000;
                    s_mod.high_alt = (hpa10 < HIGH_ALT_HPA10) ? 1 : 0;
                    s_mod.has_baro = 1;
                }
            }
        }
    }
    if (s_mod.fd_ppg1 >= 0) {
        int n1 = nuttx_read(s_mod.fd_ppg1, b1, (uint32_t)sizeof(s_ppg1_buf));
        if (n1 >= (int)sizeof(struct sensor_ppgd_s)) {
            k1 = n1 / (int)sizeof(struct sensor_ppgd_s);
        }
    }
    if (s_mod.fd_ppg2 >= 0) {
        int n2 = nuttx_read(s_mod.fd_ppg2, b2, (uint32_t)sizeof(s_ppg2_buf));
        if (n2 >= (int)sizeof(struct sensor_ppgd_s)) {
            k2 = n2 / (int)sizeof(struct sensor_ppgd_s);
        }
    }

    if (s_mod.ch_mode == 2 && k2 > 0) {
        int i;
        for (i = 0; i < k2; i++) {
            if (bp_feed(&s_mod.dsp.ch2, &b2[i])) {
                s_mod.dsp.agc_changes++;
                s_mod.dsp.agc_blank_rem = AGC_BLANK_SAMPLES;
            }
            dsp_process_fused(&s_mod.dsp, s_mod.dsp.ch2.last_y_q8, b2[i].timestamp, s_mod.sys_hr_bpm);
        }
    } else if (k1 > 0) {
        int i, j = 0;
        for (i = 0; i < k1; i++) {
            int32_t fused_q8;
            if (bp_feed(&s_mod.dsp.ch1, &b1[i])) {
                s_mod.dsp.agc_changes++;
                s_mod.dsp.agc_blank_rem = AGC_BLANK_SAMPLES;
            }
            fused_q8 = s_mod.dsp.ch1.last_y_q8;
            if (s_mod.ch_mode == 12 && s_mod.fd_ppg2 >= 0 && j < k2) {
                while (j < k2 && b2[j].timestamp + 25000ULL < b1[i].timestamp) {
                    (void)bp_feed(&s_mod.dsp.ch2, &b2[j]);
                    j++;
                }
                if (j < k2) {
                    uint64_t dt = (b2[j].timestamp >= b1[i].timestamp)
                                ? (b2[j].timestamp - b1[i].timestamp)
                                : (b1[i].timestamp - b2[j].timestamp);
                    if (dt <= 25000ULL) {
                        if (bp_feed(&s_mod.dsp.ch2, &b2[j])) {
                            s_mod.dsp.agc_changes++;
                            s_mod.dsp.agc_blank_rem = AGC_BLANK_SAMPLES;
                        }
                        j++;
                        if (!s_mod.dsp.ch2_aligned && s_mod.dsp.total_samples >= 10u) {
                            s_mod.dsp.corr12 += ((int64_t)(s_mod.dsp.ch1.last_y_q8 >> 4) *
                                                 (int64_t)(s_mod.dsp.ch2.last_y_q8 >> 4));
                            if (s_mod.dsp.total_samples >= 50u) {
                                s_mod.dsp.ch2_sign = (s_mod.dsp.corr12 >= 0LL) ? 1 : -1;
                                s_mod.dsp.ch2_aligned = 1;
                            }
                        }
                        if (s_mod.dsp.ch2_aligned) {
                            fused_q8 = (s_mod.dsp.ch1.last_y_q8 +
                                        s_mod.dsp.ch2_sign * s_mod.dsp.ch2.last_y_q8) >> 1;
                        }
                    }
                }
            }
            dsp_process_fused(&s_mod.dsp, fused_q8, b1[i].timestamp, s_mod.sys_hr_bpm);
        }
        while (j < k2) {
            (void)bp_feed(&s_mod.dsp.ch2, &b2[j]);
            j++;
        }
    }
}

/* --- 200 ms periodic background timer --- */
static void hrv_timer_cb(const struct canopus_context_v1 *ctx, int32_t timer_id, void *user_data)
{
    uint64_t now;
    (void)timer_id;
    (void)user_data;
    if (!s_mod.active) return;

    now = get_now_sec(ctx);
    (void)poll_event_topics();

    if (s_mod.running) {
        if (!s_mod.is_manual && s_mod.is_charging) {
            stop_capture(ctx, now, 0, "skip_charging", 0);
            return;
        }
        if (!s_mod.is_manual && !s_mod.is_wrist) {
            stop_capture(ctx, now, 0, "skip_off_wrist", 0);
            return;
        }
        drain_capture_sensors();
        if (now > s_mod.last_live_sec) {
            dsp_compute_metrics(&s_mod.dsp);
            compute_multimodal_readiness(ctx, 0);
            write_live_json(ctx, now, s_mod.is_manual ? "manual_run" : "auto_run");
            s_mod.last_live_sec = now;
            request_ui_refresh(ctx);
        }
        if (now >= s_mod.start_sec) {
            int32_t elapsed = (int32_t)(now - s_mod.start_sec);
            if (!s_mod.is_manual && elapsed >= FAILFAST_MIN_SEC && elapsed <= FAILFAST_MAX_SEC) {
                int bad_motion = (s_mod.dsp.motion_rejected >= FAILFAST_MAX_MOT_REJ) ||
                                 (s_mod.dsp.acc_max_milli >= FAILFAST_ACC_PEAK_MILLI);
                int bad_signal = (s_mod.dsp.total_samples >= 200u && s_mod.dsp.rr_count < 4);
                if (s_mod.dsp.rr_count < FAILFAST_MIN_BEATS && (bad_motion || bad_signal)) {
                    stop_capture(ctx, now, 0, "abort_motion", 1);
                    return;
                }
            }
            if (s_mod.running && !s_mod.is_manual &&
                (s_mod.is_sleeping || s_mod.sched_mode == 2) &&
                elapsed >= SLEEP_EARLY_STOP_SEC) {
                if (s_mod.dsp.rr_count >= SLEEP_EARLY_MIN_BEATS &&
                    s_mod.dsp.valid_pairs >= SLEEP_EARLY_MIN_PAIRS &&
                    s_mod.dsp.motion_rejected <= SLEEP_EARLY_MAX_MOT &&
                    s_mod.dsp.outlier_rejected <= SLEEP_EARLY_MAX_OUT) {
                    stop_capture(ctx, now, 1, "done_fast", 0);
                    return;
                }
            }
            if (s_mod.running && elapsed >= DURATION_SEC) {
                stop_capture(ctx, now, 1, "done", 0);
            }
        }
    } else {
        if (s_mod.next_auto_sec > 0ULL && now >= s_mod.next_auto_sec) {
            if (!nuttx_file_exists(HRV_KILL_PATH)) {
                start_capture(ctx, now, 0);
            }
        }
    }
}

static const char *current_live_status_tag(void)
{
    if (s_mod.running) return s_mod.is_manual ? "manual_run" : "auto_run";
    return (s_mod.status_tag[0] != '\0') ? s_mod.status_tag : "idle";
}

static void apply_sched_mode(const struct canopus_context_v1 *ctx, uint64_t now, int mode)
{
    s_mod.sched_mode = mode;
    s_mod.next_auto_sec = (mode != 0) ? align_next_slot(now, WALLCLOCK_SLOT_SEC, 60u) : 0ULL;
    save_config(ctx);
    write_live_json(ctx, now,
                    s_mod.running ? (s_mod.is_manual ? "manual_run" : "auto_run")
                                  : (s_mod.is_charging ? "skip_charging" : "idle"));
}

/* --- QuickApp (com.hrv.o65m) IPC poller & 1 Hz idle scheduler (LVGL timer) --- */
static void on_qa_cmd_poll(void *t)
{
    char buf[32];
    int fd, n;
    uint64_t now;
    uint32_t tick;
    (void)t;
    if (!s_mod.active || s_mod.ctx == 0) return;
    if (hrv_builtin_daemon_active()) return;

    s_mod.in_lv_timer = 1;
    now = get_now_sec(s_mod.ctx);
    tick = s_mod.qa_poll_ticks++;

    ensure_event_topics_open();
    {
        int ev_changed = poll_event_topics();
        if (!s_mod.cfg_loaded) {
            s_mod.cfg_loaded = 1;
            load_config(s_mod.ctx);
            if (s_mod.sched_mode != 0 && s_mod.next_auto_sec == 0ULL && now > 0ULL) {
                s_mod.next_auto_sec = align_next_slot(now, WALLCLOCK_SLOT_SEC, 60u);
            }
        }
        if (ev_changed) {
            if (s_mod.running && !s_mod.is_manual && s_mod.is_charging) {
                stop_capture(s_mod.ctx, now, 0, "skip_charging", 0);
            } else if (s_mod.running && !s_mod.is_manual && !s_mod.is_wrist) {
                stop_capture(s_mod.ctx, now, 0, "skip_off_wrist", 0);
            } else if (!s_mod.running) {
                if (is_smart_mode(s_mod.sched_mode) && !s_mod.is_charging) {
                    if ((ev_changed & 2) && s_mod.is_sleeping) {
                        uint64_t sleep_due = align_next_slot(now, WALLCLOCK_SLOT_SEC, 60u);
                        if (s_mod.next_auto_sec == 0ULL || s_mod.next_auto_sec > sleep_due) {
                            s_mod.next_auto_sec = sleep_due;
                        }
                    } else if (ev_changed & 4) {
                        s_mod.next_auto_sec = align_next_slot(now, WALLCLOCK_SLOT_SEC, 60u);
                    }
                }
                write_live_json(s_mod.ctx, now, s_mod.is_charging ? "skip_charging" : "idle");
                request_ui_refresh(s_mod.ctx);
            }
        }
    }

    if (!s_mod.qa_live_synced && (tick == 0u || (tick % 5u) == 0u)) {
        write_live_json(s_mod.ctx, now, s_mod.is_charging ? "skip_charging" : current_live_status_tag());
    }

    fd = nuttx_open(QA_HRV_CMD_PATH, NUTTX_O_RDONLY, 0);
    if (fd >= 0) {
        n = nuttx_read(fd, buf, (uint32_t)(sizeof(buf) - 1u));
        nuttx_close(fd);
        nuttx_unlink(QA_HRV_CMD_PATH);
        if (n > 0) {
            buf[n] = '\0';
            while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ')) {
                buf[--n] = '\0';
            }
            if (n > 0) {
                if (str_eq_prefix(buf, "start")) {
                    if (!s_mod.running) start_capture(s_mod.ctx, now, 1);
                } else if (str_eq_prefix(buf, "stop")) {
                    if (s_mod.running) stop_capture(s_mod.ctx, now, 0, "stopped", 0);
                } else if (str_eq_prefix(buf, "ch:12")) {
                    s_mod.ch_mode = 12; save_config(s_mod.ctx);
                    write_live_json(s_mod.ctx, now, current_live_status_tag());
                } else if (str_eq_prefix(buf, "ch:1")) {
                    s_mod.ch_mode = 1; save_config(s_mod.ctx);
                    write_live_json(s_mod.ctx, now, current_live_status_tag());
                } else if (str_eq_prefix(buf, "ch:2")) {
                    s_mod.ch_mode = 2; save_config(s_mod.ctx);
                    write_live_json(s_mod.ctx, now, current_live_status_tag());
                } else if (str_eq_prefix(buf, "mode:smart") || str_eq_prefix(buf, "mode:std")) {
                    apply_sched_mode(s_mod.ctx, now, 1);
                } else if (str_eq_prefix(buf, "mode:high")) {
                    apply_sched_mode(s_mod.ctx, now, 2);
                } else if (str_eq_prefix(buf, "mode:eco")) {
                    apply_sched_mode(s_mod.ctx, now, 3);
                } else if (str_eq_prefix(buf, "mode:off")) {
                    apply_sched_mode(s_mod.ctx, now, 0);
                } else if (str_eq_prefix(buf, "mode:15")) {
                    apply_sched_mode(s_mod.ctx, now, 15);
                } else if (str_eq_prefix(buf, "mode:30")) {
                    apply_sched_mode(s_mod.ctx, now, 30);
                } else if (str_eq_prefix(buf, "mode:5")) {
                    apply_sched_mode(s_mod.ctx, now, 5);
                }
                request_ui_refresh(s_mod.ctx);
            }
        }
    }

    /* Drive scheduled auto-measurements when idle (200 ms lv_timer is active only during captures) */
    if (!s_mod.running && s_mod.sched_mode != 0 && s_mod.next_auto_sec > 0ULL && now >= s_mod.next_auto_sec) {
        if (!nuttx_file_exists(HRV_KILL_PATH)) {
            start_capture(s_mod.ctx, now, 0);
        }
    }

    s_mod.in_lv_timer = 0;
}

static void on_qa_cmd_canopus_timer(const struct canopus_context_v1 *ctx,
                                    int32_t timer_id, void *user_data)
{
    (void)ctx;
    (void)timer_id;
    (void)user_data;
    on_qa_cmd_poll(0);
}

/* --- CanopusConnect remote command handler --- */
static void on_connect_msg(const struct canopus_context_v1 *ctx, uint32_t kind,
                           const void *data, uint32_t len, void *user_data)
{
    char cmd[32];
    uint32_t i, copy_n;
    uint64_t now;
    (void)user_data;
    if (kind != CANOPUS_CONNECT_TEXT || data == 0 || len == 0u) return;

    copy_n = (len < (uint32_t)(sizeof(cmd) - 1u)) ? len : (uint32_t)(sizeof(cmd) - 1u);
    for (i = 0u; i < copy_n; i++) cmd[i] = ((const char *)data)[i];
    cmd[copy_n] = '\0';

    now = get_now_sec(ctx);
    if (str_eq_prefix(cmd, "start")) {
        start_capture(ctx, now, 1);
    } else if (str_eq_prefix(cmd, "stop")) {
        if (s_mod.running) stop_capture(ctx, now, 0, "stopped", 0);
    } else if (str_eq_prefix(cmd, "ch:12")) {
        s_mod.ch_mode = 12;
        save_config(ctx);
        write_live_json(ctx, now, s_mod.running ? "manual_run" : "idle");
        request_ui_refresh(ctx);
    } else if (str_eq_prefix(cmd, "ch:1")) {
        s_mod.ch_mode = 1;
        save_config(ctx);
        write_live_json(ctx, now, s_mod.running ? "manual_run" : "idle");
        request_ui_refresh(ctx);
    } else if (str_eq_prefix(cmd, "ch:2")) {
        s_mod.ch_mode = 2;
        save_config(ctx);
        write_live_json(ctx, now, s_mod.running ? "manual_run" : "idle");
        request_ui_refresh(ctx);
    } else if (str_eq_prefix(cmd, "mode:smart") || str_eq_prefix(cmd, "mode:std")) {
        apply_sched_mode(ctx, now, 1);
        request_ui_refresh(ctx);
    } else if (str_eq_prefix(cmd, "mode:high")) {
        apply_sched_mode(ctx, now, 2);
        request_ui_refresh(ctx);
    } else if (str_eq_prefix(cmd, "mode:eco")) {
        apply_sched_mode(ctx, now, 3);
        request_ui_refresh(ctx);
    } else if (str_eq_prefix(cmd, "mode:off")) {
        apply_sched_mode(ctx, now, 0);
        request_ui_refresh(ctx);
    } else if (str_eq_prefix(cmd, "mode:15")) {
        apply_sched_mode(ctx, now, 15);
        request_ui_refresh(ctx);
    } else if (str_eq_prefix(cmd, "mode:30")) {
        apply_sched_mode(ctx, now, 30);
        request_ui_refresh(ctx);
    } else if (str_eq_prefix(cmd, "mode:5")) {
        apply_sched_mode(ctx, now, 5);
        request_ui_refresh(ctx);
    } else if (str_eq_prefix(cmd, "reset_base")) {
        reset_personal_baseline(ctx);
        write_live_json(ctx, now, s_mod.running ? "manual_run" : "idle");
        request_ui_refresh(ctx);
    } else if (str_eq_prefix(cmd, "status")) {
        uint32_t jlen = build_live_json(s_json_buf, (uint32_t)sizeof(s_json_buf), now, s_mod.status_tag);
        push_connect_json(ctx, s_json_buf, jlen);
    }
}

/* --- Native LVGL v9 Canopus UI --- */
static int32_t ui_status(const struct canopus_context_v1 *ctx, struct canopus_ui_tree_v1 *tree,
                         uint32_t key, const char *label, const char *value)
{
    struct canopus_ui_status_row_props_v1 props = {
        sizeof(props), label, str_len(label), value, str_len(value)
    };
    return ctx->ui->status_row(tree, key, &props);
}

static int32_t ui_action(const struct canopus_context_v1 *ctx, struct canopus_ui_tree_v1 *tree,
                         uint32_t key, const char *label, const char *detail, uint32_t ev)
{
    struct canopus_ui_action_row_props_v1 props = {
        sizeof(props), label, str_len(label), detail, str_len(detail), ev, 1u
    };
    return ctx->ui->action_row(tree, key, &props);
}

static const char *channel_label(int ch)
{
    if (ch == 1) return "单路 PPG1";
    if (ch == 2) return "单路 PPG2";
    return "双路融合 (1+2)";
}

static const char *sched_mode_detail(int mode)
{
    if (mode == 1) return "标准 · 睡20m/醒30m";
    if (mode == 2) return "激进 · 睡10m/醒20m";
    if (mode == 3) return "温和 · 睡30m/醒60m";
    if (mode == 5) return "定时 · 每5分钟";
    if (mode == 15) return "定时 · 每15分钟";
    if (mode == 30) return "定时 · 每30分钟";
    return "已关闭 (仅手动)";
}

static char s_ui_st_val[40];
static char s_ui_rdy_val[48];
static char s_ui_hrv_val[48];
static char s_ui_hr_val[56];
static char s_ui_env_val[64];

static int32_t render_main_route(const struct canopus_context_v1 *ctx,
                                 struct canopus_ui_tree_v1 *tree)
{
    char *st_val = s_ui_st_val;
    char *rdy_val = s_ui_rdy_val;
    char *hrv_val = s_ui_hrv_val;
    char *hr_val = s_ui_hr_val;
    char *env_val = s_ui_env_val;
    struct sbuf_s b;
    int32_t rc;
    uint64_t now = get_now_sec(ctx);

    sb_init(&b, st_val, (uint32_t)sizeof(s_ui_st_val));
    if (s_mod.running) {
        int32_t el = (now >= s_mod.start_sec) ? (int32_t)(now - s_mod.start_sec) : 0;
        if (el > DURATION_SEC) el = DURATION_SEC;
        sb_str(&b, "采集中 "); sb_i32(&b, el); sb_str(&b, "/60s");
    } else if (s_mod.is_charging || str_eq_prefix(s_mod.status_tag, "skip_charging")) {
        sb_str(&b, "充电中 · 已暂停");
    } else if (str_eq_prefix(s_mod.status_tag, "done_low_quality")) {
        sb_str(&b, "信号不足 · 未入历史");
    } else if (str_eq_prefix(s_mod.status_tag, "hist_write_err")) {
        sb_str(&b, "历史写入失败");
    } else if (str_eq_prefix(s_mod.status_tag, "done")) {
        sb_str(&b, "测量完成");
    } else if (str_eq_prefix(s_mod.status_tag, "skip_off_wrist")) {
        sb_str(&b, "离腕跳过");
    } else if (str_eq_prefix(s_mod.status_tag, "ppg_open_err")) {
        sb_str(&b, "PPG 打开失败");
    } else {
        sb_str(&b, "待机就绪");
    }

    sb_init(&b, rdy_val, (uint32_t)sizeof(s_ui_rdy_val));
    if (s_mod.has_readiness) {
        sb_i32(&b, s_mod.readiness); sb_str(&b, " 分 · 置信 ");
        sb_i32(&b, s_mod.confidence); sb_ch(&b, '%');
    } else if (s_mod.running) {
        sb_str(&b, "计算中 · 置信 "); sb_i32(&b, s_mod.confidence); sb_ch(&b, '%');
    } else {
        sb_str(&b, "-- 分");
    }

    sb_init(&b, hrv_val, (uint32_t)sizeof(s_ui_hrv_val));
    if (s_mod.dsp.has_metrics) {
        sb_d1(&b, s_mod.dsp.rmssd_d10); sb_str(&b, " / "); sb_d1(&b, s_mod.dsp.sdnn_d10); sb_str(&b, " ms");
    } else if (s_mod.has_last_result) {
        sb_d1(&b, s_mod.last_rmssd_d10); sb_str(&b, " / "); sb_d1(&b, s_mod.last_sdnn_d10); sb_str(&b, " ms");
    } else {
        sb_str(&b, "-- / -- ms");
    }

    sb_init(&b, hr_val, (uint32_t)sizeof(s_ui_hr_val));
    if (s_mod.dsp.has_metrics) {
        sb_d1(&b, s_mod.dsp.bpm_d10); sb_str(&b, " bpm");
        if (s_mod.dsp.has_resp) {
            sb_str(&b, " · 呼吸 "); sb_d1(&b, s_mod.dsp.resp_d10);
        } else {
            sb_str(&b, " · "); sb_d1(&b, s_mod.dsp.pnn50_d10); sb_ch(&b, '%');
        }
    } else if (s_mod.has_last_result) {
        sb_d1(&b, s_mod.last_bpm_d10); sb_str(&b, " bpm");
        if (s_mod.last_has_resp) {
            sb_str(&b, " · 呼吸 "); sb_d1(&b, s_mod.last_resp_d10);
        } else {
            sb_str(&b, " · "); sb_d1(&b, s_mod.last_pnn50_d10); sb_ch(&b, '%');
        }
    } else if (s_mod.sys_hr_bpm > 0u) {
        sb_u32(&b, s_mod.sys_hr_bpm); sb_str(&b, " bpm (系统)");
    } else {
        sb_str(&b, "-- bpm");
    }

    sb_init(&b, env_val, (uint32_t)sizeof(s_ui_env_val));
    if (s_mod.has_temp) {
        sb_d2(&b, s_mod.temp_c100); sb_str(&b, "C");
        if (s_mod.has_temp_delta) {
            sb_str(&b, " ("); sb_d2_signed(&b, s_mod.temp_delta_c100); sb_ch(&b, ')');
        }
        if (s_mod.cold_perfusion) sb_str(&b, " 低温");
    } else {
        sb_str(&b, s_mod.is_wrist ? "在腕" : "离腕");
        sb_str(&b, s_mod.is_sleeping ? " · 睡眠" : " · 清醒");
    }
    if (s_mod.has_baro) {
        sb_str(&b, " · "); sb_i32(&b, s_mod.alt_m); sb_str(&b, "m");
        if (s_mod.high_alt) sb_str(&b, " 高原");
    }

    {
        struct canopus_ui_section_props_v1 sec = { sizeof(sec), "实时状态", str_len("实时状态") };
        rc = ctx->ui->section(tree, 10u, &sec);
    }
    if (rc == CANOPUS_UI_OK) rc = ui_status(ctx, tree, 11u, "引擎状态", st_val);
    if (rc == CANOPUS_UI_OK) rc = ui_status(ctx, tree, 15u, "准备度", rdy_val);
    if (rc == CANOPUS_UI_OK) rc = ui_status(ctx, tree, 12u, "RMSSD / SDNN", hrv_val);
    if (rc == CANOPUS_UI_OK) rc = ui_status(ctx, tree, 13u, "心率 / 呼吸", hr_val);
    if (rc == CANOPUS_UI_OK) rc = ui_status(ctx, tree, 14u, "腕温 / 气压", env_val);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = { sizeof(sec), "测量控制", str_len("测量控制") };
        rc = ctx->ui->section(tree, 20u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = ui_action(ctx, tree, 21u,
                       s_mod.running ? "停止测量" : "开始 60s 测量",
                       s_mod.running ? "立即中止本次采集" : "手动触发双路 PPG 采集",
                       EV_START_STOP);
    }
    if (rc == CANOPUS_UI_OK) {
        const char *sd = sched_mode_detail(s_mod.sched_mode);
        struct canopus_ui_switch_row_props_v1 sw = {
            sizeof(sw), "智能定时", str_len("智能定时"),
            sd, str_len(sd),
            EV_SCHED_TOGGLE, (s_mod.sched_mode != 0) ? 1u : 0u, 1u
        };
        rc = ctx->ui->switch_row(tree, 22u, &sw);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = ui_action(ctx, tree, 23u, "PPG 通道", channel_label(s_mod.ch_mode), EV_CH_CYCLE);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = ui_action(ctx, tree, 24u, "诊断与历史", "信号包络 / 伪迹统计 / 最近记录", EV_DETAIL);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    return rc;
}

static char s_ui_det_env[48];
static char s_ui_det_beat[48];
static char s_ui_det_rej[56];
static char s_ui_det_acc[56];
static char s_ui_det_base[64];
static char s_ui_det_lbl[16];
static char s_ui_det_val[48];

static int32_t render_detail_route(const struct canopus_context_v1 *ctx,
                                   struct canopus_ui_tree_v1 *tree)
{
    char *env_str = s_ui_det_env;
    char *beat_str = s_ui_det_beat;
    char *rej_str = s_ui_det_rej;
    char *acc_str = s_ui_det_acc;
    char *base_str = s_ui_det_base;
    struct sbuf_s b;
    int32_t rc;
    uint32_t i;

    sb_init(&b, env_str, (uint32_t)sizeof(s_ui_det_env));
    sb_str(&b, "a1="); sb_i32(&b, s_mod.dsp.ch1.env_q8 >> 8);
    sb_str(&b, " a2="); sb_i32(&b, s_mod.dsp.ch2.env_q8 >> 8);
    sb_str(&b, " s="); sb_i32(&b, s_mod.dsp.ch2_sign);

    sb_init(&b, beat_str, (uint32_t)sizeof(s_ui_det_beat));
    sb_str(&b, "beats="); sb_i32(&b, s_mod.dsp.rr_count);
    sb_str(&b, " pairs="); sb_i32(&b, s_mod.dsp.valid_pairs);

    sb_init(&b, rej_str, (uint32_t)sizeof(s_ui_det_rej));
    sb_str(&b, "mot="); sb_u32(&b, s_mod.dsp.motion_rejected);
    sb_str(&b, " gyr="); sb_u32(&b, s_mod.dsp.gyro_rejected);
    sb_str(&b, " out="); sb_u32(&b, s_mod.dsp.outlier_rejected);

    sb_init(&b, acc_str, (uint32_t)sizeof(s_ui_det_acc));
    sb_d2(&b, (s_mod.dsp.acc_max_milli + 5) / 10);
    sb_str(&b, " m/s2 · "); sb_i32(&b, s_mod.dsp.gyro_max_mrad);
    sb_str(&b, " mrad/s");

    sb_init(&b, base_str, (uint32_t)sizeof(s_ui_det_base));
    if (s_mod.base_n > 0) {
        sb_str(&b, "n="); sb_i32(&b, s_mod.base_n);
        sb_str(&b, " R="); sb_d1(&b, s_mod.base_rmssd_d10);
        if (s_mod.base_temp_c100 > 0) {
            sb_str(&b, " T="); sb_d1(&b, (s_mod.base_temp_c100 + 5) / 10);
        }
    } else {
        sb_str(&b, "尚未建立 (需1次有效测量)");
    }

    {
        struct canopus_ui_section_props_v1 sec = { sizeof(sec), "信号诊断", str_len("信号诊断") };
        rc = ctx->ui->section(tree, 30u, &sec);
    }
    if (rc == CANOPUS_UI_OK) rc = ui_status(ctx, tree, 31u, "PPG 包络", env_str);
    if (rc == CANOPUS_UI_OK) rc = ui_status(ctx, tree, 32u, "节拍统计", beat_str);
    if (rc == CANOPUS_UI_OK) rc = ui_status(ctx, tree, 33u, "伪迹抑制", rej_str);
    if (rc == CANOPUS_UI_OK) rc = ui_status(ctx, tree, 34u, "六轴峰值", acc_str);
    if (rc == CANOPUS_UI_OK) rc = ui_status(ctx, tree, 35u, "个人基线", base_str);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = { sizeof(sec), "最近记录", str_len("最近记录") };
        rc = ctx->ui->section(tree, 40u, &sec);
    }
    if (rc == CANOPUS_UI_OK && s_mod.hist_count == 0u) {
        struct canopus_ui_text_props_v1 empty = {
            sizeof(empty), "暂无本次启动后的有效 HRV 记录。",
            str_len("暂无本次启动后的有效 HRV 记录。"), CANOPUS_UI_TEXT_DESCRIPTION
        };
        rc = ctx->ui->text(tree, 41u, &empty);
    } else {
        for (i = 0u; i < s_mod.hist_count && i < 3u && rc == CANOPUS_UI_OK; i++) {
            char *lbl = s_ui_det_lbl;
            char *val = s_ui_det_val;
            sb_init(&b, lbl, (uint32_t)sizeof(s_ui_det_lbl));
            sb_str(&b, "记录 #"); sb_u32(&b, i + 1u);
            sb_init(&b, val, (uint32_t)sizeof(s_ui_det_val));
            if (s_mod.hist[i].readiness >= 0) {
                sb_i32(&b, s_mod.hist[i].readiness); sb_str(&b, "分 · ");
            }
            sb_str(&b, "R "); sb_d1(&b, s_mod.hist[i].rmssd_d10);
            sb_str(&b, " · "); sb_d1(&b, s_mod.hist[i].bpm_d10);
            rc = ui_status(ctx, tree, 41u + i, lbl, val);
        }
    }
    if (rc == CANOPUS_UI_OK) {
        rc = ui_action(ctx, tree, 48u, "重置个人基线", "清空 EWMA 腕温与 HRV 基线", EV_RESET_BASE);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = ui_action(ctx, tree, 49u, "返回主界面", "回到测量控制页", EV_BACK);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    return rc;
}

static int32_t render_ui(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    int32_t rc;
    if (ctx == 0 || ctx->ui == 0 || ui == 0) return CANOPUS_UI_ERR_STATE;

    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK) return rc;

    {
        const char *title = (s_mod.route == ROUTE_MAIN) ? "HRV 引擎" : "HRV 诊断";
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), title, str_len(title)
        };
        rc = ctx->ui->navigation_page(tree, (s_mod.route == ROUTE_MAIN) ? 1u : 2u, &page);
    }

    if (rc == CANOPUS_UI_OK) {
        if (s_mod.route == ROUTE_MAIN) rc = render_main_route(ctx, tree);
        else                           rc = render_detail_route(ctx, tree);
    }

    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) return ctx->ui->tree_commit(tree);
    ctx->ui->tree_abort(tree);
    return rc;
}

static int32_t ui_on_open(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    s_mod.ui_ctx = ui;
    s_mod.ui_open = 1;
    s_mod.route = ROUTE_MAIN;
    if (!s_mod.cfg_loaded) {
        s_mod.cfg_loaded = 1;
        load_config(ctx);
    }
    return render_ui(ctx, ui);
}

static void hrv_cancel_ui_cooldown(void)
{
    s_mod.last_ui_ev_ms = 0u;
}

static int hrv_ui_debounced(const struct canopus_context_v1 *ctx)
{
    uint64_t now_ms = 0u;
    if (ctx != 0 && ctx->time != 0 && ctx->time->monotonic_ms != 0) {
        now_ms = ctx->time->monotonic_ms(ctx);
    }
    if (now_ms != 0u && s_mod.last_ui_ev_ms != 0u &&
        now_ms >= s_mod.last_ui_ev_ms &&
        (now_ms - s_mod.last_ui_ev_ms) < 250u) {
        return 1;
    }
    s_mod.last_ui_ev_ms = now_ms;
    return 0;
}

static int32_t ui_on_event(const struct canopus_context_v1 *ctx,
                           struct canopus_ui_context_v1 *ui,
                           const struct canopus_ui_event_v1 *event, void *user_data)
{
    uint64_t now;
    (void)user_data;
    if (event->type != CANOPUS_UI_EVENT_ACTIVATE &&
        event->type != CANOPUS_UI_EVENT_VALUE_CHANGED) {
        return CANOPUS_UI_OK;
    }
    if (hrv_ui_debounced(ctx)) {
        return CANOPUS_UI_OK;
    }

    s_mod.ui_ctx = ui;
    now = get_now_sec(ctx);
    s_mod.in_ui_event = 1;

    switch (event->event_id) {
    case EV_START_STOP:
        if (s_mod.running) stop_capture(ctx, now, 0, "stopped", 0);
        else               start_capture(ctx, now, 1);
        break;
    case EV_SCHED_TOGGLE:
        apply_sched_mode(ctx, now, (s_mod.sched_mode == 0) ? 1 : 0);
        break;
    case EV_CH_CYCLE:
        if (s_mod.ch_mode == 12)      s_mod.ch_mode = 1;
        else if (s_mod.ch_mode == 1)  s_mod.ch_mode = 2;
        else                          s_mod.ch_mode = 12;
        save_config(ctx);
        write_live_json(ctx, now, current_live_status_tag());
        break;
    case EV_DETAIL:
        s_mod.route = ROUTE_DETAIL;
        break;
    case EV_BACK:
        s_mod.route = ROUTE_MAIN;
        break;
    case EV_RESET_BASE:
        reset_personal_baseline(ctx);
        write_live_json(ctx, now, current_live_status_tag());
        break;
    default:
        s_mod.in_ui_event = 0;
        return CANOPUS_UI_ERR_ARGUMENT;
    }
    s_mod.in_ui_event = 0;
    return render_ui(ctx, ui);
}

static int32_t ui_on_back(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    if (s_mod.route == ROUTE_MAIN) return 1;
    s_mod.route = ROUTE_MAIN;
    return (render_ui(ctx, ui) == CANOPUS_UI_OK) ? 0 : 1;
}

static void ui_on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)ctx;
    (void)user_data;
    hrv_cancel_ui_cooldown();
    s_mod.ui_open = 0;
    s_mod.ui_ctx = 0;
}

static const struct canopus_ui_entry_v1 s_ui_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "HRV 引擎",
    ui_on_open,
    ui_on_event,
    ui_on_back,
    ui_on_close,
    0,
    0u,
    0,
    0,
};

/* --- Module lifecycle callbacks --- */
static int32_t hrv_prepare(const struct canopus_context_v1 *ctx)
{
    zero_mem(&s_mod, (uint32_t)sizeof(s_mod));
    s_mod.ctx = ctx;
    s_mod.timer_id = -1;
    s_mod.qa_cmd_timer_id = -1;
    s_mod.wake_lock_id = -1;
    s_mod.fd_offbody = -1;
    s_mod.fd_wear_state = -1;
    s_mod.fd_sleep = -1;
    s_mod.fd_sleep_flag = -1;
    s_mod.fd_hr = -1;
    s_mod.fd_screen = -1;
    s_mod.fd_battery = -1;
    s_mod.fd_ppg1 = -1;
    s_mod.fd_ppg2 = -1;
    s_mod.fd_acc = -1;
    s_mod.fd_gyro = -1;
    s_mod.fd_temp = -1;
    s_mod.fd_baro = -1;
    s_mod.is_wrist = 1;
    s_mod.ch_mode = 12;
    s_mod.sched_mode = 0; /* Manual by default: never auto-open uORB on boot */
    set_status_tag("idle");
    dsp_reset(&s_mod.dsp);
    return 0;
}

static int32_t hrv_activate(const struct canopus_context_v1 *ctx)
{
    /* Minimal boot-safe activation (mirrors ui_demo): no uORB opens, no raw VFS,
     * and no background timer until the user explicitly starts a capture. */
    s_mod.ctx = ctx;
    if (ctx != 0 && ctx->ui != 0 && ctx->ui->set_entry != 0) {
        (void)ctx->ui->set_entry(ctx, &s_ui_entry);
    }
    if (ctx != 0 && ctx->connect != 0 && ctx->connect->listen != 0) {
        (void)ctx->connect->listen(ctx, on_connect_msg, 0);
    }
    s_mod.active = 1;
    s_mod.qa_live_synced = 0;
    s_mod.qa_poll_ticks = 0u;
    if (s_mod.qa_cmd_timer_id < 0 && s_mod.qa_cmd_timer == 0) {
        if (ctx != 0 && ctx->time != 0 &&
            ctx->time->timer_create != 0 && ctx->time->timer_start != 0) {
            int32_t tid = ctx->time->timer_create(ctx, 1000u, 1, on_qa_cmd_canopus_timer, 0);
            if (tid >= 0) {
                if (ctx->time->timer_start(ctx, tid) == 0) {
                    s_mod.qa_cmd_timer_id = tid;
                } else if (ctx->time->timer_destroy != 0) {
                    (void)ctx->time->timer_destroy(ctx, tid);
                }
            }
        }
        if (s_mod.qa_cmd_timer_id < 0) {
            s_mod.qa_cmd_timer = lv_timer_start_ms(on_qa_cmd_poll, 1000u);
        }
    }
    return 0;
}

static int32_t hrv_deactivate(const struct canopus_context_v1 *ctx)
{
    uint64_t now = get_now_sec(ctx);
    s_mod.active = 0;

    hrv_cancel_ui_cooldown();
    if (s_mod.qa_cmd_timer_id >= 0 && ctx != 0 && ctx->time != 0) {
        if (ctx->time->timer_stop != 0)    (void)ctx->time->timer_stop(ctx, s_mod.qa_cmd_timer_id);
        if (ctx->time->timer_destroy != 0) (void)ctx->time->timer_destroy(ctx, s_mod.qa_cmd_timer_id);
        s_mod.qa_cmd_timer_id = -1;
    }
    if (s_mod.qa_cmd_timer != 0) {
        lv_timer_stop_and_del(s_mod.qa_cmd_timer);
        s_mod.qa_cmd_timer = 0;
    }
    if (s_mod.lv_timer != 0) {
        lv_timer_stop_and_del(s_mod.lv_timer);
        s_mod.lv_timer = 0;
    }
    if (s_mod.timer_id >= 0 && ctx != 0 && ctx->time != 0) {
        if (ctx->time->timer_stop != 0)    (void)ctx->time->timer_stop(ctx, s_mod.timer_id);
        if (ctx->time->timer_destroy != 0) (void)ctx->time->timer_destroy(ctx, s_mod.timer_id);
        s_mod.timer_id = -1;
    }

    if (s_mod.running) {
        stop_capture(ctx, now, 0, "stopped", 0);
    } else {
        release_wake_lock(ctx);
    }

    nuttx_close(s_mod.fd_offbody);    s_mod.fd_offbody = -1;
    nuttx_close(s_mod.fd_wear_state); s_mod.fd_wear_state = -1;
    nuttx_close(s_mod.fd_sleep);      s_mod.fd_sleep = -1;
    nuttx_close(s_mod.fd_sleep_flag); s_mod.fd_sleep_flag = -1;
    nuttx_close(s_mod.fd_hr);         s_mod.fd_hr = -1;
    nuttx_close(s_mod.fd_screen);     s_mod.fd_screen = -1;
    nuttx_close(s_mod.fd_battery);    s_mod.fd_battery = -1;
    s_mod.events_opened = 0;

    if (ctx != 0 && ctx->connect != 0 && ctx->connect->listen != 0) {
        (void)ctx->connect->listen(ctx, 0, 0);
    }
    if (ctx != 0 && ctx->ui != 0 && ctx->ui->set_entry != 0) {
        (void)ctx->ui->set_entry(ctx, 0);
    }
    s_mod.ui_open = 0;
    s_mod.ui_ctx = 0;
    return 0;
}

static int32_t hrv_stop(const struct canopus_context_v1 *ctx)
{
    return hrv_deactivate(ctx);
}

static int32_t hrv_query(struct canopus_status_writer_v1 *writer)
{
    (void)writer;
    return 0;
}

/*
 * Keep target_id empty in .data and populate it from the SHF_STRINGS literal
 * CANOPUS_TARGET_ID right before registration: the ASCII bytes "i-wa" inside
 * "redmi-watch-5-esim-3.110.078" equal 0x61772d69, which falls inside o65m's
 * flash range (0x605c0000..0x61d00000) if stored in a non-SHF_STRINGS section.
 */
static struct canopus_module_descriptor_v1 s_descriptor = {
    sizeof(struct canopus_module_descriptor_v1),
    CANOPUS_ABI_MAJOR,
    CANOPUS_ABI_MINOR,
    0u,
    HRV_MODULE_ID,
    HRV_MODULE_VERSION,
    "hrv-engine-o65m",
    "",
    hrv_prepare,
    hrv_activate,
    hrv_deactivate,
    hrv_stop,
    hrv_query,
    0,
    0,
};

static int hrv_register_self(const struct canopus_context_v1 *ctx)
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
    (void)hrv_register_self(ctx);
}

#ifdef CANOPUS_SUP_ET_REL_ENTRY
int module_initialize(void *modinfo);
int __attribute__((used)) module_initialize(void *modinfo)
{
    (void)modinfo;
    return hrv_register_self(0);
}
#endif
