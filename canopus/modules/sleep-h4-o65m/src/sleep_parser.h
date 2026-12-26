#ifndef SLEEP_H4_PARSER_H
#define SLEEP_H4_PARSER_H

#include <stdint.h>

/*
 * o65m (REDMI Watch 5 eSIM 3.110.078) sleep & HRV binary/JSONL layouts
 * STATIC_RECOVERED from vela_ap.bin & hrv_daemon.c:
 *   - /data/fitness/view/sleep/view_sleep_v1: 28-byte (0x1c) records
 *       +0x00 u32 date_yyyymmdd
 *       +0x04 u32 meta
 *       +0x08 u32 start_ts (UTC seconds)
 *       +0x0c u32 end_ts   (UTC seconds)
 *       +0x10 u16 duration_min
 *       +0x13 i8  tz_15m   (timezone in 15-minute units, e.g. +32 = UTC+8)
 *       +0x14 i8  valid_flag (< 0 means valid main sleep record)
 *   - /data/fitness/view/sleep/<YYYYMMDD>_stage_for_ui: 0x5b8-byte block
 *       +0x000..+0x59f: up to 120 x 12-byte stage entries
 *           +0x00 u8  stage (0=Awake, 1=Light, 2=Deep, 3=REM)
 *           +0x04 u32 start_ts
 *           +0x08 u32 end_ts
 *       +0x5a0 u32 stage_count (<= 120)
 *       +0x5a4 u16 total_slp_dur (minutes)
 *       +0x5a6 u8  wk_cnt
 *       +0x5a7 u8  has_stage
 *       +0x5a8 u64 in_slp
 *       +0x5b0 u64 out_slp
 *   - /data/quickapp/files/com.hrv.o65m/hrv_live.json
 *   - /data/quickapp/files/com.hrv.o65m/hrv_history.jsonl
 */

#define O65M_SLEEP_REC_SIZE       28u
#define O65M_SLEEP_STAGE_MAX      120u
#define O65M_SLEEP_STAGE_STRIDE   12u
#define O65M_SLEEP_STAGE_BLK_SIZE 0x5b8u
#define SLEEP_H4_RECENT_MAX       5u
#define SLEEP_H4_HISTORY_MAX      7u
#define SLEEP_H4_WINDOW_PAD_SEC   900u    /* +/- 15 min tolerance around official sleep window */
#define SLEEP_H4_CLUSTER_GAP_SEC  21600u  /* 6h gap separates distinct overnight sleep clusters */

struct sleep_h4_day_item {
    uint32_t date_yyyymmdd;
    uint32_t total_min;
    uint32_t start_ts_local;
    uint32_t end_ts_local;
    uint8_t  animal;
    uint8_t  segment_count;
};

struct sleep_h4_history {
    uint8_t  count;
    uint32_t avg_min;
    struct sleep_h4_day_item days[SLEEP_H4_HISTORY_MAX]; /* newest first */
};

enum sleep_h4_animal {
    SLEEP_ANIMAL_NONE = 0,
    SLEEP_ANIMAL_KOALA,
    SLEEP_ANIMAL_SHEEP,
    SLEEP_ANIMAL_PENGUIN,
    SLEEP_ANIMAL_SHARK,
    SLEEP_ANIMAL_BEAR,
    SLEEP_ANIMAL_OWL,
};

struct sleep_h4_summary {
    uint8_t  has_data;
    uint8_t  has_stages;
    uint8_t  wake_count;
    uint8_t  animal;
    uint32_t date_yyyymmdd;
    uint32_t total_min;
    uint32_t start_ts_local;
    uint32_t end_ts_local;
    uint32_t start_ts_utc;
    uint32_t end_ts_utc;
    int32_t  tz_sec;
    uint32_t deep_min;
    uint32_t light_min;
    uint32_t rem_min;
    uint32_t awake_min;
    uint8_t  deep_pct;
    uint8_t  light_pct;
    uint8_t  rem_pct;
    uint8_t  efficiency_pct;
    uint8_t  segment_count;
};

struct sleep_h4_hrv {
    uint8_t  valid;
    uint8_t  running;
    uint8_t  is_sleeping;
    uint8_t  sync_ok;
    uint32_t rmssd;
    uint32_t sdnn;
    uint32_t hr;
    uint32_t score;
    uint32_t sec;
    uint32_t beats;
    uint32_t pairs;
    uint32_t mode;
    uint32_t sync_ts;
    uint32_t ts;
    char     status[24];
};

struct sleep_h4_recent_item {
    uint32_t ts;
    uint16_t rmssd;
    uint16_t bpm;
    uint8_t  is_sleep;
    uint8_t  is_manual;
};

struct sleep_h4_night_hrv {
    /* Query parameters */
    uint32_t win_start_utc;
    uint32_t win_end_utc;
    uint32_t sync_cursor_ts;

    /* Primary window accumulators */
    uint32_t win_count;
    uint32_t win_rmssd_sum;
    uint32_t win_sdnn_sum;
    uint32_t win_sdnn_cnt;
    uint32_t win_bpm_sum;
    uint32_t win_bpm_cnt;
    uint32_t win_min_rmssd;
    uint32_t win_max_rmssd;
    uint32_t win_min_bpm;

    /* Fallback overnight slp==1 cluster accumulators */
    uint32_t cl_last_ts;
    uint32_t cl_count;
    uint32_t cl_rmssd_sum;
    uint32_t cl_sdnn_sum;
    uint32_t cl_sdnn_cnt;
    uint32_t cl_bpm_sum;
    uint32_t cl_bpm_cnt;
    uint32_t cl_min_rmssd;
    uint32_t cl_max_rmssd;
    uint32_t cl_min_bpm;

    /* Overall history summary */
    uint32_t total_records;
    uint32_t unsynced_records;
    uint32_t latest_ts;
    uint32_t latest_rmssd;
    uint32_t latest_sdnn;
    uint32_t latest_bpm;

    /* Rolling buffer of most recent records (newest at index 0 after finish) */
    struct sleep_h4_recent_item recent[SLEEP_H4_RECENT_MAX];
    uint32_t recent_count;

    /* Finalized nocturnal HRV outputs */
    uint8_t  has_night;
    uint8_t  used_fallback_cluster;
    uint32_t sample_count;
    uint32_t avg_rmssd;
    uint32_t min_rmssd;
    uint32_t max_rmssd;
    uint32_t avg_sdnn;
    uint32_t avg_bpm;
    uint32_t min_bpm;
    uint32_t recovery_score;
};

static inline uint16_t sleep_rd_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t sleep_rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0]
        | ((uint32_t)p[1] << 8)
        | ((uint32_t)p[2] << 16)
        | ((uint32_t)p[3] << 24);
}

static inline uint32_t sleep_h4_hrv_score(uint32_t rmssd)
{
    if (rmssd == 0u) return 0u;
    if (rmssd <= 15u) return 25u;
    if (rmssd <= 40u) return 25u + ((rmssd - 15u) * 40u) / 25u;
    if (rmssd <= 80u) return 65u + ((rmssd - 40u) * 28u) / 40u;
    {
        uint32_t bonus = (rmssd - 80u) / 8u;
        if (bonus > 7u) bonus = 7u;
        return 93u + bonus;
    }
}

static inline uint8_t sleep_classify_animal(uint32_t total_min, uint32_t start_ts_local)
{
    uint32_t start_hour = (start_ts_local % 86400u) / 3600u;
    if (total_min == 0u) return SLEEP_ANIMAL_NONE;
    if (total_min >= 480u && (start_hour >= 21u && start_hour <= 23u)) return SLEEP_ANIMAL_KOALA;
    if (total_min >= 420u && (start_hour >= 22u || start_hour == 0u)) return SLEEP_ANIMAL_SHEEP;
    if (start_hour >= 1u && start_hour <= 5u) return SLEEP_ANIMAL_OWL;
    if (total_min < 330u) return SLEEP_ANIMAL_SHARK;
    if (total_min >= 540u) return SLEEP_ANIMAL_BEAR;
    return SLEEP_ANIMAL_PENGUIN;
}

static inline int sleep_h4_parse_view_file(const uint8_t *buf, uint32_t len,
                                           struct sleep_h4_summary *out)
{
    uint32_t count;
    uint32_t latest_date = 0u;
    uint32_t i;

    if (buf == 0 || out == 0 || len < O65M_SLEEP_REC_SIZE) {
        return -1;
    }

    out->has_data = 0u;
    out->has_stages = 0u;
    out->wake_count = 0u;
    out->animal = SLEEP_ANIMAL_NONE;
    out->date_yyyymmdd = 0u;
    out->total_min = 0u;
    out->start_ts_local = 0u;
    out->end_ts_local = 0u;
    out->start_ts_utc = 0u;
    out->end_ts_utc = 0u;
    out->tz_sec = 28800; /* default UTC+8 */
    out->deep_min = 0u;
    out->light_min = 0u;
    out->rem_min = 0u;
    out->awake_min = 0u;
    out->deep_pct = 0u;
    out->light_pct = 0u;
    out->rem_pct = 0u;
    out->efficiency_pct = 0u;
    out->segment_count = 0u;

    count = len / O65M_SLEEP_REC_SIZE;
    for (i = 0u; i < count; i++) {
        const uint8_t *rec = buf + i * O65M_SLEEP_REC_SIZE;
        int8_t valid_flag = (int8_t)rec[0x14];
        uint32_t date = sleep_rd_u32(rec + 0x00);
        uint32_t start_ts = sleep_rd_u32(rec + 0x08);
        uint32_t end_ts = sleep_rd_u32(rec + 0x0c);
        if (valid_flag >= 0) continue;
        if (date < 20200101u || date > 20991231u) continue;
        if (end_ts <= start_ts) continue;
        if (date > latest_date) {
            latest_date = date;
        }
    }

    if (latest_date == 0u) {
        return 0;
    }

    for (i = 0u; i < count; i++) {
        const uint8_t *rec = buf + i * O65M_SLEEP_REC_SIZE;
        int8_t valid_flag = (int8_t)rec[0x14];
        uint32_t date = sleep_rd_u32(rec + 0x00);
        uint32_t start_ts = sleep_rd_u32(rec + 0x08);
        uint32_t end_ts = sleep_rd_u32(rec + 0x0c);
        uint16_t dur_field = sleep_rd_u16(rec + 0x10);
        int8_t tz_15m = (int8_t)rec[0x13];
        int32_t tz_sec = (int32_t)tz_15m * 900;
        uint32_t dur_min;
        uint32_t s_loc;
        uint32_t e_loc;

        if (valid_flag >= 0 || date != latest_date || end_ts <= start_ts) continue;

        dur_min = (dur_field > 0u && dur_field <= 1440u)
            ? (uint32_t)dur_field
            : ((end_ts - start_ts) / 60u);
        s_loc = (uint32_t)((int64_t)start_ts + (int64_t)tz_sec);
        e_loc = (uint32_t)((int64_t)end_ts + (int64_t)tz_sec);

        out->total_min += dur_min;
        out->tz_sec = tz_sec;
        if (out->segment_count == 0u || s_loc < out->start_ts_local) {
            out->start_ts_local = s_loc;
        }
        if (out->segment_count == 0u || e_loc > out->end_ts_local) {
            out->end_ts_local = e_loc;
        }
        if (out->segment_count == 0u || start_ts < out->start_ts_utc) {
            out->start_ts_utc = start_ts;
        }
        if (out->segment_count == 0u || end_ts > out->end_ts_utc) {
            out->end_ts_utc = end_ts;
        }
        if (out->segment_count < 255u) {
            out->segment_count++;
        }
    }

    if (out->segment_count > 0u && out->total_min > 0u) {
        out->has_data = 1u;
        out->date_yyyymmdd = latest_date;
        out->animal = sleep_classify_animal(out->total_min, out->start_ts_local);
        return 1;
    }
    return 0;
}

static inline int sleep_h4_parse_stage_file(const uint8_t *buf, uint32_t len,
                                            struct sleep_h4_summary *out)
{
    uint32_t stage_cnt;
    uint32_t deep_sec = 0u;
    uint32_t light_sec = 0u;
    uint32_t rem_sec = 0u;
    uint32_t awake_sec = 0u;
    uint32_t sleep_sec_total;
    uint32_t bed_sec_total;
    uint32_t i;

    if (buf == 0 || out == 0 || len < O65M_SLEEP_STAGE_BLK_SIZE) {
        return -1;
    }

    stage_cnt = sleep_rd_u32(buf + 0x5a0);
    if (stage_cnt > O65M_SLEEP_STAGE_MAX) {
        stage_cnt = O65M_SLEEP_STAGE_MAX;
    }

    for (i = 0u; i < stage_cnt; i++) {
        const uint8_t *ent = buf + i * O65M_SLEEP_STAGE_STRIDE;
        uint8_t st = ent[0];
        uint32_t s_ts = sleep_rd_u32(ent + 4);
        uint32_t e_ts = sleep_rd_u32(ent + 8);
        uint32_t delta;
        if (e_ts <= s_ts) continue;
        delta = e_ts - s_ts;
        if (delta > 86400u) continue;
        switch (st) {
        case 0u: awake_sec += delta; break;
        case 1u: light_sec += delta; break;
        case 2u: deep_sec  += delta; break;
        case 3u: rem_sec   += delta; break;
        default: break;
        }
    }

    out->deep_min  = (deep_sec + 30u) / 60u;
    out->light_min = (light_sec + 30u) / 60u;
    out->rem_min   = (rem_sec + 30u) / 60u;
    out->awake_min = (awake_sec + 30u) / 60u;
    out->wake_count = buf[0x5a6];

    sleep_sec_total = deep_sec + light_sec + rem_sec;
    bed_sec_total = sleep_sec_total + awake_sec;
    if (sleep_sec_total > 0u) {
        out->deep_pct  = (uint8_t)((deep_sec * 100u + sleep_sec_total / 2u) / sleep_sec_total);
        out->rem_pct   = (uint8_t)((rem_sec * 100u + sleep_sec_total / 2u) / sleep_sec_total);
        if ((uint32_t)out->deep_pct + (uint32_t)out->rem_pct <= 100u) {
            out->light_pct = (uint8_t)(100u - out->deep_pct - out->rem_pct);
        } else {
            out->light_pct = 0u;
        }
        if (bed_sec_total > 0u) {
            uint32_t eff = (sleep_sec_total * 100u + bed_sec_total / 2u) / bed_sec_total;
            out->efficiency_pct = (uint8_t)(eff > 100u ? 100u : eff);
        }
        out->has_stages = 1u;
        if (out->total_min == 0u) {
            uint16_t total_dur = sleep_rd_u16(buf + 0x5a4);
            out->total_min = total_dur > 0u ? (uint32_t)total_dur : (sleep_sec_total / 60u);
            out->has_data = 1u;
        }
        return 1;
    }
    return 0;
}

static inline int sleep_h4_json_find_u32(const char *json, uint32_t len,
                                         const char *key, uint32_t *out_val)
{
    uint32_t klen = 0u;
    uint32_t i;
    while (key[klen] != '\0') klen++;
    if (klen == 0u || len <= klen + 2u) return 0;

    for (i = 0u; i + klen + 2u < len; i++) {
        uint32_t j = 0u;
        if (json[i] != '"') continue;
        while (j < klen && json[i + 1u + j] == key[j]) j++;
        if (j == klen && json[i + 1u + klen] == '"') {
            uint32_t p = i + 2u + klen;
            uint32_t val = 0u;
            int found_digit = 0;
            while (p < len && (json[p] == ' ' || json[p] == ':' || json[p] == '\t')) p++;
            if (p < len && json[p] == '-') return 0;
            while (p < len && json[p] >= '0' && json[p] <= '9') {
                val = val * 10u + (uint32_t)(json[p] - '0');
                found_digit = 1;
                p++;
            }
            /* Round nearest if fractional decimal follows (e.g. 48.6 -> 49) */
            if (found_digit && p + 1u < len && json[p] == '.' &&
                json[p + 1u] >= '5' && json[p + 1u] <= '9') {
                val++;
            }
            if (found_digit) {
                *out_val = val;
                return 1;
            }
        }
    }
    return 0;
}

static inline int sleep_h4_json_find_str(const char *json, uint32_t len,
                                         const char *key, char *out_buf, uint32_t out_cap)
{
    uint32_t klen = 0u;
    uint32_t i;
    if (out_buf == 0 || out_cap == 0u) return 0;
    out_buf[0] = '\0';
    while (key[klen] != '\0') klen++;
    if (klen == 0u || len <= klen + 3u) return 0;

    for (i = 0u; i + klen + 3u < len; i++) {
        uint32_t j = 0u;
        if (json[i] != '"') continue;
        while (j < klen && json[i + 1u + j] == key[j]) j++;
        if (j == klen && json[i + 1u + klen] == '"') {
            uint32_t p = i + 2u + klen;
            uint32_t w = 0u;
            while (p < len && (json[p] == ' ' || json[p] == ':' || json[p] == '\t')) p++;
            if (p >= len || json[p] != '"') return 0;
            p++;
            while (p < len && json[p] != '"') {
                if (w + 1u < out_cap) out_buf[w++] = json[p];
                p++;
            }
            out_buf[w] = '\0';
            return 1;
        }
    }
    return 0;
}

static inline int sleep_h4_parse_hrv_json(const char *json, uint32_t len,
                                          struct sleep_h4_hrv *out)
{
    uint32_t rmssd = 0u, sdnn = 0u, hr = 0u, score = 0u;
    uint32_t run = 0u, sec = 0u, beats = 0u, pairs = 0u, slp = 0u;
    uint32_t mode = 1u, sync_ok = 0u, sync_ts = 0u, ts = 0u;
    int got_rmssd;

    if (json == 0 || out == 0 || len < 8u) return 0;
    out->valid = 0u;
    out->running = 0u;
    out->is_sleeping = 0u;
    out->sync_ok = 0u;
    out->rmssd = 0u;
    out->sdnn = 0u;
    out->hr = 0u;
    out->score = 0u;
    out->sec = 0u;
    out->beats = 0u;
    out->pairs = 0u;
    out->mode = 1u;
    out->sync_ts = 0u;
    out->ts = 0u;
    out->status[0] = '\0';

    (void)sleep_h4_json_find_str(json, len, "st", out->status, sizeof(out->status));
    if (sleep_h4_json_find_u32(json, len, "run", &run)) out->running = (uint8_t)(run != 0u);
    (void)sleep_h4_json_find_u32(json, len, "sec", &sec);
    (void)sleep_h4_json_find_u32(json, len, "beats", &beats);
    (void)sleep_h4_json_find_u32(json, len, "pairs", &pairs);
    if (sleep_h4_json_find_u32(json, len, "slp", &slp)) out->is_sleeping = (uint8_t)(slp != 0u);
    (void)sleep_h4_json_find_u32(json, len, "mode", &mode);
    if (sleep_h4_json_find_u32(json, len, "sync_ok", &sync_ok)) out->sync_ok = (uint8_t)(sync_ok != 0u);
    (void)sleep_h4_json_find_u32(json, len, "sync_ts", &sync_ts);
    (void)sleep_h4_json_find_u32(json, len, "ts", &ts);

    out->sec = sec;
    out->beats = beats;
    out->pairs = pairs;
    out->mode = mode;
    out->sync_ts = sync_ts;
    out->ts = ts;

    got_rmssd = sleep_h4_json_find_u32(json, len, "rmssd", &rmssd);
    (void)sleep_h4_json_find_u32(json, len, "sdnn", &sdnn);
    if (!sleep_h4_json_find_u32(json, len, "bpm", &hr)) {
        (void)sleep_h4_json_find_u32(json, len, "hr", &hr);
    }
    if (!sleep_h4_json_find_u32(json, len, "score", &score) && got_rmssd && rmssd > 0u) {
        score = sleep_h4_hrv_score(rmssd);
    }

    if (got_rmssd && rmssd > 0u) {
        out->valid = 1u;
        out->rmssd = rmssd;
        out->sdnn = sdnn;
        out->hr = hr;
        out->score = score;
        return 1;
    }
    return 0;
}

static inline void sleep_h4_night_hrv_init(struct sleep_h4_night_hrv *nh,
                                           uint32_t win_start_utc,
                                           uint32_t win_end_utc,
                                           uint32_t sync_cursor_ts)
{
    uint32_t i;
    if (nh == 0) return;
    nh->win_start_utc = win_start_utc;
    nh->win_end_utc = win_end_utc;
    nh->sync_cursor_ts = sync_cursor_ts;

    nh->win_count = 0u;
    nh->win_rmssd_sum = 0u;
    nh->win_sdnn_sum = 0u;
    nh->win_sdnn_cnt = 0u;
    nh->win_bpm_sum = 0u;
    nh->win_bpm_cnt = 0u;
    nh->win_min_rmssd = 0xFFFFFFFFu;
    nh->win_max_rmssd = 0u;
    nh->win_min_bpm = 0xFFFFFFFFu;

    nh->cl_last_ts = 0u;
    nh->cl_count = 0u;
    nh->cl_rmssd_sum = 0u;
    nh->cl_sdnn_sum = 0u;
    nh->cl_sdnn_cnt = 0u;
    nh->cl_bpm_sum = 0u;
    nh->cl_bpm_cnt = 0u;
    nh->cl_min_rmssd = 0xFFFFFFFFu;
    nh->cl_max_rmssd = 0u;
    nh->cl_min_bpm = 0xFFFFFFFFu;

    nh->total_records = 0u;
    nh->unsynced_records = 0u;
    nh->latest_ts = 0u;
    nh->latest_rmssd = 0u;
    nh->latest_sdnn = 0u;
    nh->latest_bpm = 0u;

    nh->recent_count = 0u;
    for (i = 0u; i < SLEEP_H4_RECENT_MAX; i++) {
        nh->recent[i].ts = 0u;
        nh->recent[i].rmssd = 0u;
        nh->recent[i].bpm = 0u;
        nh->recent[i].is_sleep = 0u;
        nh->recent[i].is_manual = 0u;
    }

    nh->has_night = 0u;
    nh->used_fallback_cluster = 0u;
    nh->sample_count = 0u;
    nh->avg_rmssd = 0u;
    nh->min_rmssd = 0u;
    nh->max_rmssd = 0u;
    nh->avg_sdnn = 0u;
    nh->avg_bpm = 0u;
    nh->min_bpm = 0u;
    nh->recovery_score = 0u;
}

static inline void sleep_h4_night_hrv_feed_line(struct sleep_h4_night_hrv *nh,
                                                const char *line, uint32_t len)
{
    uint32_t ts = 0u, rmssd = 0u, sdnn = 0u, bpm = 0u, slp = 0u, man = 0u;
    int clean;

    if (nh == 0 || line == 0 || len < 10u) return;
    if (line[0] != '{') return;
    if (!sleep_h4_json_find_u32(line, len, "ts", &ts) || ts == 0u) return;
    if (!sleep_h4_json_find_u32(line, len, "rmssd", &rmssd) || rmssd == 0u) return;

    (void)sleep_h4_json_find_u32(line, len, "sdnn", &sdnn);
    if (!sleep_h4_json_find_u32(line, len, "bpm", &bpm)) {
        (void)sleep_h4_json_find_u32(line, len, "hr", &bpm);
    }
    (void)sleep_h4_json_find_u32(line, len, "slp", &slp);
    (void)sleep_h4_json_find_u32(line, len, "man", &man);

    nh->total_records++;
    if (ts > nh->sync_cursor_ts) {
        nh->unsynced_records++;
    }

    clean = (rmssd > 0u && rmssd <= 250u && (bpm == 0u || (bpm >= 35u && bpm <= 130u)));
    if (!clean) return;

    if (ts >= nh->latest_ts) {
        nh->latest_ts = ts;
        nh->latest_rmssd = rmssd;
        nh->latest_sdnn = sdnn;
        nh->latest_bpm = bpm;
    }

    /* Push into rolling recent list (shift right, newest at index 0) */
    {
        uint32_t k;
        uint32_t limit = nh->recent_count < SLEEP_H4_RECENT_MAX
            ? nh->recent_count : (SLEEP_H4_RECENT_MAX - 1u);
        for (k = limit; k > 0u; k--) {
            nh->recent[k] = nh->recent[k - 1u];
        }
        nh->recent[0].ts = ts;
        nh->recent[0].rmssd = (uint16_t)(rmssd > 65535u ? 65535u : rmssd);
        nh->recent[0].bpm = (uint16_t)(bpm > 65535u ? 65535u : bpm);
        nh->recent[0].is_sleep = (uint8_t)(slp != 0u);
        nh->recent[0].is_manual = (uint8_t)(man != 0u);
        if (nh->recent_count < SLEEP_H4_RECENT_MAX) {
            nh->recent_count++;
        }
    }

    /* 1. Primary official sleep window slice */
    if (nh->win_end_utc > nh->win_start_utc && nh->win_start_utc > 0u) {
        uint32_t lo = nh->win_start_utc > SLEEP_H4_WINDOW_PAD_SEC
            ? (nh->win_start_utc - SLEEP_H4_WINDOW_PAD_SEC) : 0u;
        uint32_t hi = nh->win_end_utc + SLEEP_H4_WINDOW_PAD_SEC;
        if (ts >= lo && ts <= hi) {
            nh->win_count++;
            nh->win_rmssd_sum += rmssd;
            if (rmssd < nh->win_min_rmssd) nh->win_min_rmssd = rmssd;
            if (rmssd > nh->win_max_rmssd) nh->win_max_rmssd = rmssd;
            if (sdnn > 0u) {
                nh->win_sdnn_sum += sdnn;
                nh->win_sdnn_cnt++;
            }
            if (bpm > 0u) {
                nh->win_bpm_sum += bpm;
                nh->win_bpm_cnt++;
                if (bpm < nh->win_min_bpm) nh->win_min_bpm = bpm;
            }
        }
    }

    /* 2. Fallback overnight slp==1 cluster (most recent night) */
    if (slp != 0u) {
        if (nh->cl_count > 0u && ts > nh->cl_last_ts &&
            (ts - nh->cl_last_ts) > SLEEP_H4_CLUSTER_GAP_SEC) {
            nh->cl_count = 0u;
            nh->cl_rmssd_sum = 0u;
            nh->cl_sdnn_sum = 0u;
            nh->cl_sdnn_cnt = 0u;
            nh->cl_bpm_sum = 0u;
            nh->cl_bpm_cnt = 0u;
            nh->cl_min_rmssd = 0xFFFFFFFFu;
            nh->cl_max_rmssd = 0u;
            nh->cl_min_bpm = 0xFFFFFFFFu;
        }
        nh->cl_last_ts = ts;
        nh->cl_count++;
        nh->cl_rmssd_sum += rmssd;
        if (rmssd < nh->cl_min_rmssd) nh->cl_min_rmssd = rmssd;
        if (rmssd > nh->cl_max_rmssd) nh->cl_max_rmssd = rmssd;
        if (sdnn > 0u) {
            nh->cl_sdnn_sum += sdnn;
            nh->cl_sdnn_cnt++;
        }
        if (bpm > 0u) {
            nh->cl_bpm_sum += bpm;
            nh->cl_bpm_cnt++;
            if (bpm < nh->cl_min_bpm) nh->cl_min_bpm = bpm;
        }
    }
}

static inline void sleep_h4_night_hrv_finish(struct sleep_h4_night_hrv *nh)
{
    if (nh == 0) return;
    if (nh->win_count > 0u) {
        nh->has_night = 1u;
        nh->used_fallback_cluster = 0u;
        nh->sample_count = nh->win_count;
        nh->avg_rmssd = (nh->win_rmssd_sum + nh->win_count / 2u) / nh->win_count;
        nh->min_rmssd = nh->win_min_rmssd;
        nh->max_rmssd = nh->win_max_rmssd;
        nh->avg_sdnn = nh->win_sdnn_cnt > 0u
            ? (nh->win_sdnn_sum + nh->win_sdnn_cnt / 2u) / nh->win_sdnn_cnt : 0u;
        nh->avg_bpm = nh->win_bpm_cnt > 0u
            ? (nh->win_bpm_sum + nh->win_bpm_cnt / 2u) / nh->win_bpm_cnt : 0u;
        nh->min_bpm = nh->win_bpm_cnt > 0u ? nh->win_min_bpm : 0u;
        nh->recovery_score = sleep_h4_hrv_score(nh->avg_rmssd);
    } else if (nh->cl_count > 0u) {
        nh->has_night = 1u;
        nh->used_fallback_cluster = 1u;
        nh->sample_count = nh->cl_count;
        nh->avg_rmssd = (nh->cl_rmssd_sum + nh->cl_count / 2u) / nh->cl_count;
        nh->min_rmssd = nh->cl_min_rmssd;
        nh->max_rmssd = nh->cl_max_rmssd;
        nh->avg_sdnn = nh->cl_sdnn_cnt > 0u
            ? (nh->cl_sdnn_sum + nh->cl_sdnn_cnt / 2u) / nh->cl_sdnn_cnt : 0u;
        nh->avg_bpm = nh->cl_bpm_cnt > 0u
            ? (nh->cl_bpm_sum + nh->cl_bpm_cnt / 2u) / nh->cl_bpm_cnt : 0u;
        nh->min_bpm = nh->cl_bpm_cnt > 0u ? nh->cl_min_bpm : 0u;
        nh->recovery_score = sleep_h4_hrv_score(nh->avg_rmssd);
    } else {
        nh->has_night = 0u;
        nh->used_fallback_cluster = 0u;
    }
}

static inline int sleep_h4_parse_sync_target(const char *txt, uint32_t len,
                                             uint8_t oct[4], uint16_t *port_out)
{
    uint32_t i = 0u;
    uint32_t part;
    uint32_t port = 8765u;

    if (txt == 0 || oct == 0 || port_out == 0 || len < 7u) return 0;
    while (i < len && (txt[i] == ' ' || txt[i] == '\t' || txt[i] == '\r' || txt[i] == '\n')) i++;

    for (part = 0u; part < 4u; part++) {
        uint32_t val = 0u;
        int digits = 0;
        while (i < len && txt[i] >= '0' && txt[i] <= '9') {
            val = val * 10u + (uint32_t)(txt[i] - '0');
            if (val > 255u) return 0;
            digits++;
            i++;
        }
        if (digits == 0) return 0;
        oct[part] = (uint8_t)val;
        if (part < 3u) {
            if (i >= len || txt[i] != '.') return 0;
            i++;
        }
    }

    if (i < len && txt[i] == ':') {
        uint32_t p = 0u;
        int digits = 0;
        i++;
        while (i < len && txt[i] >= '0' && txt[i] <= '9') {
            p = p * 10u + (uint32_t)(txt[i] - '0');
            if (p > 65535u) return 0;
            digits++;
            i++;
        }
        if (digits > 0 && p > 0u) port = p;
    }

    *port_out = (uint16_t)port;
    return 1;
}

static inline int sleep_h4_parse_view_history(const uint8_t *buf, uint32_t len,
                                              struct sleep_h4_history *out)
{
    uint32_t count;
    uint32_t i;
    uint32_t j;
    uint32_t sum_min = 0u;

    if (buf == 0 || out == 0) {
        return -1;
    }

    out->count = 0u;
    out->avg_min = 0u;
    for (i = 0u; i < SLEEP_H4_HISTORY_MAX; i++) {
        out->days[i].date_yyyymmdd = 0u;
        out->days[i].total_min = 0u;
        out->days[i].start_ts_local = 0u;
        out->days[i].end_ts_local = 0u;
        out->days[i].animal = SLEEP_ANIMAL_NONE;
        out->days[i].segment_count = 0u;
    }

    if (len < O65M_SLEEP_REC_SIZE) {
        return 0;
    }

    count = len / O65M_SLEEP_REC_SIZE;
    for (i = 0u; i < count; i++) {
        const uint8_t *rec = buf + i * O65M_SLEEP_REC_SIZE;
        int8_t valid_flag = (int8_t)rec[0x14];
        uint32_t date = sleep_rd_u32(rec + 0x00);
        uint32_t start_ts = sleep_rd_u32(rec + 0x08);
        uint32_t end_ts = sleep_rd_u32(rec + 0x0c);
        uint16_t dur_field = sleep_rd_u16(rec + 0x10);
        int8_t tz_15m = (int8_t)rec[0x13];
        int32_t tz_sec = (int32_t)tz_15m * 900;
        uint32_t dur_min;
        uint32_t s_loc;
        uint32_t e_loc;
        int found = -1;

        if (valid_flag >= 0) continue;
        if (date < 20200101u || date > 20991231u) continue;
        if (end_ts <= start_ts) continue;

        dur_min = (dur_field > 0u && dur_field <= 1440u)
            ? (uint32_t)dur_field
            : ((end_ts - start_ts) / 60u);
        if (dur_min == 0u) continue;

        s_loc = (uint32_t)((int64_t)start_ts + (int64_t)tz_sec);
        e_loc = (uint32_t)((int64_t)end_ts + (int64_t)tz_sec);

        for (j = 0u; j < out->count; j++) {
            if (out->days[j].date_yyyymmdd == date) {
                found = (int)j;
                break;
            }
        }

        if (found >= 0) {
            struct sleep_h4_day_item *d = &out->days[found];
            d->total_min += dur_min;
            if (s_loc < d->start_ts_local) d->start_ts_local = s_loc;
            if (e_loc > d->end_ts_local) d->end_ts_local = e_loc;
            if (d->segment_count < 255u) d->segment_count++;
            continue;
        }

        /* Find insertion index keeping dates strictly descending (newest first). */
        {
            uint32_t ins = 0u;
            while (ins < out->count && out->days[ins].date_yyyymmdd > date) {
                ins++;
            }
            if (ins >= SLEEP_H4_HISTORY_MAX) {
                continue;
            }
            if (out->count < SLEEP_H4_HISTORY_MAX) {
                out->count++;
            }
            for (j = (uint32_t)out->count - 1u; j > ins; j--) {
                out->days[j] = out->days[j - 1u];
            }
            out->days[ins].date_yyyymmdd = date;
            out->days[ins].total_min = dur_min;
            out->days[ins].start_ts_local = s_loc;
            out->days[ins].end_ts_local = e_loc;
            out->days[ins].animal = SLEEP_ANIMAL_NONE;
            out->days[ins].segment_count = 1u;
        }
    }

    for (i = 0u; i < out->count; i++) {
        out->days[i].animal = sleep_classify_animal(
            out->days[i].total_min, out->days[i].start_ts_local);
        sum_min += out->days[i].total_min;
    }
    if (out->count > 0u) {
        out->avg_min = (sum_min + (uint32_t)out->count / 2u) / (uint32_t)out->count;
    }
    return (int)out->count;
}

static inline uint32_t sleep_fmt_str(char *dst, uint32_t pos, uint32_t cap, const char *s)
{
    uint32_t i = 0u;
    if (dst == 0 || s == 0 || cap == 0u) return pos;
    while (s[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = s[i++];
    }
    dst[pos] = '\0';
    return pos;
}

static inline uint32_t sleep_fmt_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
{
    char tmp[12];
    uint32_t n = 0u;
    if (dst == 0 || cap == 0u) return pos;
    if (val == 0u) {
        if (pos + 1u < cap) dst[pos++] = '0';
        dst[pos] = '\0';
        return pos;
    }
    while (val > 0u && n < sizeof(tmp)) {
        tmp[n++] = (char)('0' + (val % 10u));
        val /= 10u;
    }
    while (n > 0u && pos + 1u < cap) {
        dst[pos++] = tmp[--n];
    }
    dst[pos] = '\0';
    return pos;
}

/*
 * Format a deterministic V6-ready sleep + nocturnal HRV JSONL snapshot line.
 * Pure formatter: no firmware addresses or I/O dependencies.
 */
static inline uint32_t sleep_h4_format_export_jsonl(
    char *dst, uint32_t cap,
    const struct sleep_h4_summary *slp,
    const struct sleep_h4_night_hrv *nh)
{
    uint32_t pos = 0u;
    if (dst == 0 || cap < 32u || slp == 0) return 0u;
    dst[0] = '\0';

    pos = sleep_fmt_str(dst, pos, cap, "{\"v\":6,\"date\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->date_yyyymmdd);
    pos = sleep_fmt_str(dst, pos, cap, ",\"dur\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->total_min);
    pos = sleep_fmt_str(dst, pos, cap, ",\"start\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->start_ts_utc);
    pos = sleep_fmt_str(dst, pos, cap, ",\"end\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->end_ts_utc);
    pos = sleep_fmt_str(dst, pos, cap, ",\"eff\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->efficiency_pct);
    pos = sleep_fmt_str(dst, pos, cap, ",\"deep\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->deep_min);
    pos = sleep_fmt_str(dst, pos, cap, ",\"light\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->light_min);
    pos = sleep_fmt_str(dst, pos, cap, ",\"rem\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->rem_min);
    pos = sleep_fmt_str(dst, pos, cap, ",\"awake\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->awake_min);
    pos = sleep_fmt_str(dst, pos, cap, ",\"wk\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->wake_count);
    pos = sleep_fmt_str(dst, pos, cap, ",\"animal\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->animal);
    if (nh != 0 && nh->has_night) {
        pos = sleep_fmt_str(dst, pos, cap, ",\"hrv_rmssd\":");
        pos = sleep_fmt_u32(dst, pos, cap, nh->avg_rmssd);
        pos = sleep_fmt_str(dst, pos, cap, ",\"hrv_sdnn\":");
        pos = sleep_fmt_u32(dst, pos, cap, nh->avg_sdnn);
        pos = sleep_fmt_str(dst, pos, cap, ",\"hrv_bpm\":");
        pos = sleep_fmt_u32(dst, pos, cap, nh->avg_bpm);
        pos = sleep_fmt_str(dst, pos, cap, ",\"hrv_n\":");
        pos = sleep_fmt_u32(dst, pos, cap, nh->sample_count);
        pos = sleep_fmt_str(dst, pos, cap, ",\"hrv_score\":");
        pos = sleep_fmt_u32(dst, pos, cap, nh->recovery_score);
        pos = sleep_fmt_str(dst, pos, cap, ",\"hrv_fb\":");
        pos = sleep_fmt_u32(dst, pos, cap, nh->used_fallback_cluster);
    } else {
        pos = sleep_fmt_str(dst, pos, cap, ",\"hrv_n\":0");
    }
    pos = sleep_fmt_str(dst, pos, cap, "}\n");
    return pos;
}

#endif /* SLEEP_H4_PARSER_H */
