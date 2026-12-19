/*
 * breath_engine.h — Deterministic breathing pacing state machine.
 *
 * Pure freestanding C (zero libc dependencies) so it compiles identically on
 * Cortex-M55 (o65m) and host ASan+UBSan unit tests.
 */
#ifndef BREATH_ENGINE_H
#define BREATH_ENGINE_H

#include <stdint.h>

enum breath_phase {
    BREATH_PHASE_IDLE = 0,
    BREATH_PHASE_INHALE,
    BREATH_PHASE_HOLD,
    BREATH_PHASE_EXHALE,
    BREATH_PHASE_DONE,
};

enum breath_preset_id {
    BREATH_PRESET_CALM = 0,    /* 4s inhale, 0s hold, 4s exhale */
    BREATH_PRESET_DEEP = 1,    /* 4s inhale, 7s hold, 8s exhale */
    BREATH_PRESET_BALANCE = 2, /* 5s inhale, 0s hold, 5s exhale */
    BREATH_PRESET_COUNT = 3,
};

#define BREATH_TRANS_NONE   0u
#define BREATH_TRANS_INHALE (1u << 0)
#define BREATH_TRANS_HOLD   (1u << 1)
#define BREATH_TRANS_EXHALE (1u << 2)
#define BREATH_TRANS_DONE   (1u << 3)

struct breath_preset_spec {
    uint16_t inhale_ms;
    uint16_t hold_ms;
    uint16_t exhale_ms;
};

struct breath_engine {
    uint8_t  phase;
    uint8_t  preset_idx;
    uint8_t  duration_idx; /* 0:1m, 1:2m, 2:3m, 3:5m */
    uint8_t  haptic_on;
    uint32_t total_ms;
    uint32_t elapsed_ms;
    uint32_t phase_elapsed_ms;
    uint32_t phase_duration_ms;
    uint16_t cycles_completed;
    uint16_t phase_permille;   /* 0..1000 visual lung expansion */
    uint16_t session_permille; /* 0..1000 overall session progress */
};

static inline struct breath_preset_spec breath_preset_spec_get(uint8_t idx)
{
    struct breath_preset_spec s;
    switch (idx) {
    case BREATH_PRESET_DEEP:
        s.inhale_ms = 4000u;
        s.hold_ms   = 7000u;
        s.exhale_ms = 8000u;
        return s;
    case BREATH_PRESET_BALANCE:
        s.inhale_ms = 5000u;
        s.hold_ms   = 0u;
        s.exhale_ms = 5000u;
        return s;
    case BREATH_PRESET_CALM:
    default:
        s.inhale_ms = 4000u;
        s.hold_ms   = 0u;
        s.exhale_ms = 4000u;
        return s;
    }
}

static inline uint32_t breath_duration_minutes(uint8_t idx)
{
    switch (idx) {
    case 0u: return 1u;
    case 1u: return 2u;
    case 2u: return 3u;
    case 3u: return 5u;
    default: return 1u;
    }
}

static inline void breath_engine_init(struct breath_engine *e)
{
    if (e == 0) return;
    e->phase = BREATH_PHASE_IDLE;
    e->preset_idx = BREATH_PRESET_CALM;
    e->duration_idx = 0u; /* 1 min default */
    e->haptic_on = 1u;
    e->total_ms = 60000u;
    e->elapsed_ms = 0u;
    e->phase_elapsed_ms = 0u;
    e->phase_duration_ms = 4000u;
    e->cycles_completed = 0u;
    e->phase_permille = 0u;
    e->session_permille = 0u;
}

static inline void breath_engine_update_visuals(struct breath_engine *e)
{
    uint32_t ratio = 0u;
    if (e->phase_duration_ms > 0u) {
        uint32_t pe = e->phase_elapsed_ms;
        if (pe > e->phase_duration_ms) pe = e->phase_duration_ms;
        ratio = (pe * 1000u) / e->phase_duration_ms;
    }
    if (e->phase == BREATH_PHASE_INHALE) {
        e->phase_permille = (uint16_t)ratio;
    } else if (e->phase == BREATH_PHASE_HOLD) {
        e->phase_permille = 1000u;
    } else if (e->phase == BREATH_PHASE_EXHALE) {
        e->phase_permille = (uint16_t)(1000u - ratio);
    } else if (e->phase == BREATH_PHASE_DONE) {
        e->phase_permille = 1000u;
    } else {
        e->phase_permille = 0u;
    }

    if (e->total_ms > 0u) {
        uint32_t el = e->elapsed_ms;
        if (el > e->total_ms) el = e->total_ms;
        e->session_permille = (uint16_t)((el * 1000u) / e->total_ms);
    } else {
        e->session_permille = 0u;
    }
}

static inline uint32_t breath_engine_start(struct breath_engine *e)
{
    struct breath_preset_spec spec;
    if (e == 0) return BREATH_TRANS_NONE;
    spec = breath_preset_spec_get(e->preset_idx);
    e->total_ms = breath_duration_minutes(e->duration_idx) * 60000u;
    e->elapsed_ms = 0u;
    e->phase = BREATH_PHASE_INHALE;
    e->phase_elapsed_ms = 0u;
    e->phase_duration_ms = spec.inhale_ms;
    e->cycles_completed = 0u;
    breath_engine_update_visuals(e);
    return BREATH_TRANS_INHALE;
}

static inline void breath_engine_stop(struct breath_engine *e)
{
    if (e == 0) return;
    e->phase = BREATH_PHASE_IDLE;
    e->elapsed_ms = 0u;
    e->phase_elapsed_ms = 0u;
    e->phase_permille = 0u;
    e->session_permille = 0u;
}

static inline uint32_t breath_engine_step(struct breath_engine *e, uint32_t dt_ms)
{
    struct breath_preset_spec spec;
    uint32_t trans = BREATH_TRANS_NONE;

    if (e == 0) return BREATH_TRANS_NONE;
    if (e->phase != BREATH_PHASE_INHALE &&
        e->phase != BREATH_PHASE_HOLD &&
        e->phase != BREATH_PHASE_EXHALE) {
        return BREATH_TRANS_NONE;
    }
    if (dt_ms > 5000u) dt_ms = 5000u;

    spec = breath_preset_spec_get(e->preset_idx);
    e->elapsed_ms += dt_ms;
    e->phase_elapsed_ms += dt_ms;

    if (e->elapsed_ms >= e->total_ms) {
        e->elapsed_ms = e->total_ms;
        if (e->phase == BREATH_PHASE_EXHALE && e->phase_elapsed_ms >= e->phase_duration_ms) {
            e->cycles_completed++;
        }
        e->phase = BREATH_PHASE_DONE;
        e->phase_elapsed_ms = 0u;
        e->phase_duration_ms = 0u;
        breath_engine_update_visuals(e);
        return BREATH_TRANS_DONE;
    }

    while (e->phase_duration_ms > 0u && e->phase_elapsed_ms >= e->phase_duration_ms) {
        e->phase_elapsed_ms -= e->phase_duration_ms;
        if (e->phase == BREATH_PHASE_INHALE) {
            if (spec.hold_ms > 0u) {
                e->phase = BREATH_PHASE_HOLD;
                e->phase_duration_ms = spec.hold_ms;
                trans |= BREATH_TRANS_HOLD;
            } else {
                e->phase = BREATH_PHASE_EXHALE;
                e->phase_duration_ms = spec.exhale_ms;
                trans |= BREATH_TRANS_EXHALE;
            }
        } else if (e->phase == BREATH_PHASE_HOLD) {
            e->phase = BREATH_PHASE_EXHALE;
            e->phase_duration_ms = spec.exhale_ms;
            trans |= BREATH_TRANS_EXHALE;
        } else {
            e->cycles_completed++;
            e->phase = BREATH_PHASE_INHALE;
            e->phase_duration_ms = spec.inhale_ms;
            trans |= BREATH_TRANS_INHALE;
        }
    }

    breath_engine_update_visuals(e);
    return trans;
}

static inline uint32_t breath_engine_remaining_sec(const struct breath_engine *e)
{
    if (e == 0 || e->elapsed_ms >= e->total_ms) return 0u;
    return (e->total_ms - e->elapsed_ms + 999u) / 1000u;
}

static inline uint32_t breath_engine_phase_remaining_sec(const struct breath_engine *e)
{
    if (e == 0 || e->phase_elapsed_ms >= e->phase_duration_ms) return 0u;
    return (e->phase_duration_ms - e->phase_elapsed_ms + 999u) / 1000u;
}

#endif /* BREATH_ENGINE_H */
