#ifndef SLEEP_H4_PARSER_H
#define SLEEP_H4_PARSER_H

#include <stdint.h>

/*
 * o65m (REDMI Watch 5 eSIM 3.110.078) sleep binary layouts
 * STATIC_RECOVERED from vela_ap.bin:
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
 */

#define O65M_SLEEP_REC_SIZE       28u
#define O65M_SLEEP_STAGE_MAX      120u
#define O65M_SLEEP_STAGE_STRIDE   12u
#define O65M_SLEEP_STAGE_BLK_SIZE 0x5b8u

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
    uint32_t deep_min;
    uint32_t light_min;
    uint32_t rem_min;
    uint32_t awake_min;
    uint8_t  deep_pct;
    uint8_t  light_pct;
    uint8_t  rem_pct;
    uint8_t  segment_count;
};

struct sleep_h4_hrv {
    uint8_t  valid;
    uint32_t rmssd;
    uint32_t sdnn;
    uint32_t hr;
    uint32_t score;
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
    out->deep_min = 0u;
    out->light_min = 0u;
    out->rem_min = 0u;
    out->awake_min = 0u;
    out->deep_pct = 0u;
    out->light_pct = 0u;
    out->rem_pct = 0u;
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
        if (out->segment_count == 0u || s_loc < out->start_ts_local) {
            out->start_ts_local = s_loc;
        }
        if (out->segment_count == 0u || e_loc > out->end_ts_local) {
            out->end_ts_local = e_loc;
        }
        if (out->segment_count < 255u) {
            out->segment_count++;
        }
    }

    if (out->segment_count > 0u) {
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
    uint32_t i;
    uint32_t deep_sec = 0u;
    uint32_t light_sec = 0u;
    uint32_t rem_sec = 0u;
    uint32_t awake_sec = 0u;
    uint32_t sleep_sec_total;

    if (buf == 0 || out == 0 || len < O65M_SLEEP_STAGE_BLK_SIZE) {
        return -1;
    }

    if (buf[0x5a7] == 0u) {
        return 0;
    }

    stage_cnt = sleep_rd_u32(buf + 0x5a0);
    if (stage_cnt == 0u) {
        return 0;
    }
    if (stage_cnt > O65M_SLEEP_STAGE_MAX) {
        stage_cnt = O65M_SLEEP_STAGE_MAX;
    }

    for (i = 0u; i < stage_cnt; i++) {
        const uint8_t *ent = buf + i * O65M_SLEEP_STAGE_STRIDE;
        uint8_t st = ent[0];
        uint32_t s_ts = sleep_rd_u32(ent + 4u);
        uint32_t e_ts = sleep_rd_u32(ent + 8u);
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
    if (sleep_sec_total > 0u) {
        out->deep_pct  = (uint8_t)((deep_sec * 100u + sleep_sec_total / 2u) / sleep_sec_total);
        out->rem_pct   = (uint8_t)((rem_sec * 100u + sleep_sec_total / 2u) / sleep_sec_total);
        if ((uint32_t)out->deep_pct + (uint32_t)out->rem_pct <= 100u) {
            out->light_pct = (uint8_t)(100u - out->deep_pct - out->rem_pct);
        } else {
            out->light_pct = 0u;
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
            while (p < len && json[p] >= '0' && json[p] <= '9') {
                val = val * 10u + (uint32_t)(json[p] - '0');
                found_digit = 1;
                p++;
            }
            if (found_digit) {
                *out_val = val;
                return 1;
            }
        }
    }
    return 0;
}

static inline int sleep_h4_parse_hrv_json(const char *json, uint32_t len,
                                          struct sleep_h4_hrv *out)
{
    uint32_t rmssd = 0u, sdnn = 0u, hr = 0u, score = 0u;
    int got_rmssd;

    if (json == 0 || out == 0 || len < 8u) return 0;
    out->valid = 0u;
    out->rmssd = 0u;
    out->sdnn = 0u;
    out->hr = 0u;
    out->score = 0u;

    got_rmssd = sleep_h4_json_find_u32(json, len, "rmssd", &rmssd);
    (void)sleep_h4_json_find_u32(json, len, "sdnn", &sdnn);
    (void)sleep_h4_json_find_u32(json, len, "hr", &hr);
    (void)sleep_h4_json_find_u32(json, len, "score", &score);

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

#endif /* SLEEP_H4_PARSER_H */
