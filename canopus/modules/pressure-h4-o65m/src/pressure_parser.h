#ifndef PRESSURE_H4_PARSER_H
#define PRESSURE_H4_PARSER_H

#include <stdint.h>

/*
 * o65m (REDMI Watch 5 eSIM 3.110.078) pressure/stress binary layouts
 * STATIC_RECOVERED from vela_ap.bin:
 *   - /data/fitness/view/stress/pr_today_detail_v1.algo: 808-byte (0x328) records
 *       +0x00 u32 day_ts
 *       +0x04 i8  tz
 *       +0x0c u32 latest_ts
 *       +0x10 u8  latest_stress (1..99)
 *       +0x11 u8  max_stress    (1..99)
 *       +0x12 u8  min_stress    (1..99)
 *       +0x14 u32 sample_count
 *   - /data/fitness/view/stress/pr_today_distribute_v1.algo: 28-byte (0x1c) records
 *       +0x00 u32 birth_ts
 *       +0x04 u32 ts
 *       +0x08 i8  tz
 *       +0x0a u16 total_cnt
 *       +0x0c u16 severe_cnt   (80..99)
 *       +0x0e u16 moderate_cnt (60..79)
 *       +0x10 u16 mild_cnt     (30..59)
 *       +0x12 u16 relax_cnt    (1..29)
 */

#define O65M_PRESSURE_DETAIL_SIZE 0x328u
#define O65M_PRESSURE_DIST_SIZE   0x1cu

enum pressure_h4_tier {
    PRESSURE_TIER_NONE = 0,
    PRESSURE_TIER_RELAX,    /* 1..29 */
    PRESSURE_TIER_MILD,     /* 30..59 */
    PRESSURE_TIER_MODERATE, /* 60..79 */
    PRESSURE_TIER_SEVERE,   /* 80..99 */
};

struct pressure_h4_summary {
    uint8_t  has_detail;
    uint8_t  has_dist;
    uint8_t  tier;
    uint8_t  latest;
    uint8_t  max_val;
    uint8_t  min_val;
    uint32_t latest_ts;
    uint32_t sample_count;

    uint16_t dist_total;
    uint16_t relax_cnt;
    uint16_t mild_cnt;
    uint16_t moderate_cnt;
    uint16_t severe_cnt;
    uint8_t  relax_pct;
    uint8_t  mild_pct;
    uint8_t  moderate_pct;
    uint8_t  severe_pct;
};

static inline uint16_t pr_rd_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t pr_rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0]
        | ((uint32_t)p[1] << 8)
        | ((uint32_t)p[2] << 16)
        | ((uint32_t)p[3] << 24);
}

static inline uint8_t pressure_classify_tier(uint8_t val)
{
    if (val == 0u) return PRESSURE_TIER_NONE;
    if (val < 30u) return PRESSURE_TIER_RELAX;
    if (val < 60u) return PRESSURE_TIER_MILD;
    if (val < 80u) return PRESSURE_TIER_MODERATE;
    return PRESSURE_TIER_SEVERE;
}

static inline int pressure_h4_parse_detail_file(const uint8_t *buf, uint32_t len,
                                                struct pressure_h4_summary *out)
{
    uint32_t count;
    uint32_t i;
    uint32_t best_ts = 0u;
    int found = 0;

    if (buf == 0 || out == 0 || len < O65M_PRESSURE_DETAIL_SIZE) {
        return -1;
    }

    out->has_detail = 0u;
    out->tier = PRESSURE_TIER_NONE;
    out->latest = 0u;
    out->max_val = 0u;
    out->min_val = 0u;
    out->latest_ts = 0u;
    out->sample_count = 0u;

    count = len / O65M_PRESSURE_DETAIL_SIZE;
    for (i = 0u; i < count; i++) {
        const uint8_t *rec = buf + i * O65M_PRESSURE_DETAIL_SIZE;
        uint32_t day_ts = pr_rd_u32(rec + 0x00);
        uint32_t l_ts   = pr_rd_u32(rec + 0x0c);
        uint8_t  latest = rec[0x10];
        uint8_t  max_v  = rec[0x11];
        uint8_t  min_v  = rec[0x12];
        uint32_t scnt   = pr_rd_u32(rec + 0x14);
        uint32_t key_ts = l_ts > 0u ? l_ts : day_ts;

        if (scnt == 0u || latest == 0u || latest > 99u) continue;
        if (!found || key_ts >= best_ts) {
            best_ts = key_ts;
            out->has_detail = 1u;
            out->latest = latest;
            out->max_val = (max_v > 0u && max_v <= 99u) ? max_v : latest;
            out->min_val = (min_v > 0u && min_v <= 99u) ? min_v : latest;
            out->latest_ts = key_ts;
            out->sample_count = scnt;
            out->tier = pressure_classify_tier(latest);
            found = 1;
        }
    }
    return found;
}

static inline int pressure_h4_parse_dist_file(const uint8_t *buf, uint32_t len,
                                              struct pressure_h4_summary *out)
{
    uint32_t count;
    uint32_t i;
    uint32_t best_ts = 0u;
    int found = 0;

    if (buf == 0 || out == 0 || len < O65M_PRESSURE_DIST_SIZE) {
        return -1;
    }

    out->has_dist = 0u;
    out->dist_total = 0u;
    out->relax_cnt = 0u;
    out->mild_cnt = 0u;
    out->moderate_cnt = 0u;
    out->severe_cnt = 0u;
    out->relax_pct = 0u;
    out->mild_pct = 0u;
    out->moderate_pct = 0u;
    out->severe_pct = 0u;

    count = len / O65M_PRESSURE_DIST_SIZE;
    for (i = 0u; i < count; i++) {
        const uint8_t *rec = buf + i * O65M_PRESSURE_DIST_SIZE;
        uint32_t ts    = pr_rd_u32(rec + 0x04);
        uint16_t tot   = pr_rd_u16(rec + 0x0a);
        uint16_t sev   = pr_rd_u16(rec + 0x0c);
        uint16_t mod   = pr_rd_u16(rec + 0x0e);
        uint16_t mild  = pr_rd_u16(rec + 0x10);
        uint16_t relax = pr_rd_u16(rec + 0x12);
        uint32_t sum_c = (uint32_t)sev + (uint32_t)mod + (uint32_t)mild + (uint32_t)relax;
        uint32_t denom = (tot > 0u) ? (uint32_t)tot : sum_c;

        if (denom == 0u) continue;
        if (!found || ts >= best_ts) {
            best_ts = ts;
            out->has_dist = 1u;
            out->dist_total = (uint16_t)(denom > 65535u ? 65535u : denom);
            out->severe_cnt = sev;
            out->moderate_cnt = mod;
            out->mild_cnt = mild;
            out->relax_cnt = relax;
            out->relax_pct    = (uint8_t)(((uint32_t)relax * 100u + denom / 2u) / denom);
            out->mild_pct     = (uint8_t)(((uint32_t)mild  * 100u + denom / 2u) / denom);
            out->moderate_pct = (uint8_t)(((uint32_t)mod   * 100u + denom / 2u) / denom);
            out->severe_pct   = (uint8_t)(((uint32_t)sev   * 100u + denom / 2u) / denom);
            found = 1;
        }
    }
    return found;
}

#endif /* PRESSURE_H4_PARSER_H */
