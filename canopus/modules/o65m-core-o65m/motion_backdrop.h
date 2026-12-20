#ifndef MOTION_BACKDROP_H
#define MOTION_BACKDROP_H

#include "o65m_frosted_glass.h"

#define MVG_SCREEN_W     432
#define MVG_SCREEN_H     514
#define MVG_CANVAS_W     288
#define MVG_CANVAS_H     288
#define MVG_CANVAS_DY    (-24)

/* The Q12 capture covers the display. Map the overlay's actual screen rect
 * into this texture once, keeping the crop in sync with LV_ALIGN_CENTER.
 * Pixel centers in Q8. The current inset leaves room for both bilinear taps. */
static inline uint32_t mvg_sample_q8(uint32_t pos, uint32_t screen, uint32_t tex)
{
    return ((2u * pos + 1u) * tex * 128u) / screen - 128u;
}

static inline int mvg_prepare_crop(uint8_t *dst, int32_t stride, const uint8_t *src)
{
    const uint32_t left = (MVG_SCREEN_W - MVG_CANVAS_W) / 2;
    const uint32_t top = (MVG_SCREEN_H - MVG_CANVAS_H) / 2 + MVG_CANVAS_DY;
    const uint32_t pitch = O65M_FG_DEFAULT_W * 4u;
    uint32_t x, y;
    if (!src || !dst || stride < MVG_CANVAS_W * 4 || stride > 65535) return -1;
    for (y = 0; y < MVG_CANVAS_H; ++y) {
        uint32_t v = mvg_sample_q8(top + y, MVG_SCREEN_H, O65M_FG_DEFAULT_H);
        uint32_t fy = v & 255u;
        uint8_t *out = dst + y * (uint32_t)stride;
        const uint8_t *row = src + (v >> 8) * pitch;
        for (x = 0; x < MVG_CANVAS_W; ++x, out += 4) {
            uint32_t u = mvg_sample_q8(left + x, MVG_SCREEN_W, O65M_FG_DEFAULT_W);
            uint32_t fx = u & 255u;
            const uint8_t *a = row + (u >> 8) * 4u;
            const uint8_t *b = a + pitch;
            for (uint32_t c = 0; c < 3; ++c) {
                uint32_t hi = a[c] * (256u - fx) + a[c + 4] * fx;
                uint32_t lo = b[c] * (256u - fx) + b[c + 4] * fx;
                out[c] = (uint8_t)((hi * (256u - fy) + lo * fy + 32768u) >> 16);
            }
            out[3] = 255u;
        }
    }
    return 0;
}

static inline uint32_t mvg_sample_q8_clamped(uint32_t pos, uint32_t screen, uint32_t tex)
{
    int32_t v = (int32_t)(((2u * pos + 1u) * tex * 128u) / screen) - 128;
    int32_t max_v = (int32_t)((tex - 2u) * 256u + 255u);
    if (v < 0) v = 0;
    if (v > max_v) v = max_v;
    return (uint32_t)v;
}

static inline int mvg_prepare_fullscreen(uint8_t *dst, int32_t stride, const uint8_t *src)
{
    const uint32_t pitch = O65M_FG_DEFAULT_W * 4u;
    uint32_t x, y;
    if (!src || !dst || stride < MVG_SCREEN_W * 4 || stride > 65535) return -1;
    for (y = 0; y < MVG_SCREEN_H; ++y) {
        uint32_t v = mvg_sample_q8_clamped(y, MVG_SCREEN_H, O65M_FG_DEFAULT_H);
        uint32_t fy = v & 255u;
        uint8_t *out = dst + y * (uint32_t)stride;
        const uint8_t *row = src + (v >> 8) * pitch;
        for (x = 0; x < MVG_SCREEN_W; ++x, out += 4) {
            uint32_t u = mvg_sample_q8_clamped(x, MVG_SCREEN_W, O65M_FG_DEFAULT_W);
            uint32_t fx = u & 255u;
            const uint8_t *a = row + (u >> 8) * 4u;
            const uint8_t *b = a + pitch;
            for (uint32_t c = 0; c < 3; ++c) {
                uint32_t hi = a[c] * (256u - fx) + a[c + 4] * fx;
                uint32_t lo = b[c] * (256u - fx) + b[c + 4] * fx;
                uint32_t px = (hi * (256u - fy) + lo * fy + 32768u) >> 16;
                /* Subtle cool frosted-glass darkening so foreground cards pop */
                px = (px * 196u) >> 8;
                out[c] = (uint8_t)(px > 255u ? 255u : px);
            }
            out[3] = 255u;
        }
    }
    return 0;
}
#endif
