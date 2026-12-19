/*
 * o65m_vg_lite.h — Zero-firmware-patch Vivante VG-Lite 2.5D Hardware Vector GPU
 * API for REDMI Watch 5 eSIM (o65m, FW 3.110.078, XRING T1 Cortex-M55).
 *
 * All 24 Thumb-2 function addresses below are directly recovered and verified
 * from unpacked stock `vela_ap.bin` (base 0x605C0000, ../xr_libs/gpu/drv/VGLite/vg_lite.c)
 * via LVGL v9 `LV_VG_LITE_CHECK_ERROR` literal-pool XREFs and prologue disassembly.
 *
 * ABI NOTE:
 *   `vela_ap.bin` is compiled with ARM Hard-Float EABI (`-mfloat-abi=hard`,
 *   Cortex-M55 FPU): `float` parameters (translate/scale/rotate) are passed in
 *   `s0`/`s1`, while all other VG-Lite APIs take integer/pointer args in `r0..r3`
 *   (identical across hard-float and soft-float). When compiled without hard-float
 *   (`!defined(__ARM_PCS_VFP)`), use the pure-C matrix helpers below instead of
 *   calling `FW_VG_LITE_TRANSLATE` / `SCALE` / `ROTATE`.
 */

#ifndef O65M_VG_LITE_H
#define O65M_VG_LITE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------------
 * Verified o65m 3.110.078 Thumb-2 VG-Lite Driver Addresses (base 0x605C0000)
 * -------------------------------------------------------------------------- */
#define FW_VG_LITE_SET_SCISSOR      0x60faa7e9u
#define FW_VG_LITE_ENABLE_SCISSOR   0x60faa811u
#define FW_VG_LITE_SET_CLUT         0x60faa835u
#define FW_VG_LITE_SET_COLOR_KEY    0x60faa871u
#define FW_VG_LITE_IDENTITY         0x60faa8b1u
#define FW_VG_LITE_TRANSLATE        0x60faa909u
#define FW_VG_LITE_SCALE            0x60faaa55u
#define FW_VG_LITE_ROTATE           0x60faab55u
#define FW_VG_LITE_DRAW             0x60faade1u
#define FW_VG_LITE_DRAW_PATTERN     0x60fab709u
#define FW_VG_LITE_DRAW_GRAD        0x60fac8a1u
#define FW_VG_LITE_ALLOCATE         0x60fae939u
#define FW_VG_LITE_FREE             0x60faec45u
#define FW_VG_LITE_QUERY_FEATURE    0x60faf0a5u
#define FW_VG_LITE_FINISH           0x60faf0c5u
#define FW_VG_LITE_CLEAR            0x60faf7b9u
#define FW_VG_LITE_BLIT_RECT        0x60fafb25u
#define FW_VG_LITE_FLUSH            0x60fb06f9u
#define FW_VG_LITE_INIT_GRAD        0x60fb07f5u
#define FW_VG_LITE_SET_GRAD         0x60fb0825u
#define FW_VG_LITE_UPDATE_GRAD      0x60fb0895u
#define FW_VG_LITE_CLEAR_GRAD       0x60fb0a45u
#define FW_VG_LITE_GET_GRAD_MATRIX  0x60fb0ab5u
#define FW_VG_LITE_GET_PARAMETER    0x60fb0ac5u

#ifndef O65M_CALL_FW
#define O65M_CALL_FW(type, addr) ((type)(uintptr_t)(addr))
#endif

/* --------------------------------------------------------------------------
 * Core VG-Lite Types & Constants (verified from vela_ap.bin disassembly)
 * -------------------------------------------------------------------------- */
typedef uint32_t vg_lite_color_t;   /* 0xAABBGGRR for RGBA8888 / 0xAARRGGBB for BGRA8888 */
typedef int32_t  vg_lite_error_t;

enum {
    VG_LITE_SUCCESS          = 0,
    VG_LITE_INVALID_ARGUMENT = 1,
    VG_LITE_OUT_OF_MEMORY    = 2,
    VG_LITE_NO_CONTEXT       = 3,
    VG_LITE_TIMEOUT          = 4,
    VG_LITE_OUT_OF_RESOURCES = 5,
    VG_LITE_GENERIC_IO       = 6,
    VG_LITE_NOT_SUPPORT      = 7,
};

/* Pixel formats verified against vg_lite_allocate @ 0x60fae94e (>= 0x400) */
enum {
    VG_LITE_RGBA8888 = 0x0400u,
    VG_LITE_BGRA8888 = 0x0401u, /* Matches LVGL v9 LV_COLOR_FORMAT_ARGB8888 (0x10) */
    VG_LITE_RGBX8888 = 0x0402u,
    VG_LITE_BGRX8888 = 0x0403u,
    VG_LITE_RGB565   = 0x0404u,
    VG_LITE_BGR565   = 0x0405u,
};

/* Buffer tiling / memory mode at vg_lite_buffer_t +0xb7 */
enum {
    VG_LITE_LINEAR = 0u,
    VG_LITE_TILED  = 8u,
};

/* Verified from vela_ap.bin LVGL vg_lite_draw caller @ 0x609ca4f4 (mov.w r2, #0x1900) */
typedef enum {
    VG_LITE_FILL_NON_ZERO = 0x1900,
    VG_LITE_FILL_EVEN_ODD = 0x1901,
} vg_lite_fill_t;

typedef enum {
    VG_LITE_BLEND_NONE     = 0,
    VG_LITE_BLEND_SRC_OVER = 1,
    VG_LITE_BLEND_DST_OVER = 2,
    VG_LITE_BLEND_SRC_IN   = 3,
    VG_LITE_BLEND_DST_IN   = 4,
    VG_LITE_BLEND_MULTIPLY = 5,
    VG_LITE_BLEND_SCREEN   = 6,
    VG_LITE_BLEND_DARKEN   = 7,
    VG_LITE_BLEND_LIGHTEN  = 8,
    VG_LITE_BLEND_ADDITIVE = 9,
    VG_LITE_BLEND_SUBTRACT = 10,
} vg_lite_blend_t;

typedef enum {
    VG_LITE_FILTER_POINT     = 0,
    VG_LITE_FILTER_LINEAR    = 0x1000,
    VG_LITE_FILTER_BI_LINEAR = 0x2000,
} vg_lite_filter_t;

typedef enum {
    VG_LITE_S8   = 0,
    VG_LITE_S16  = 1,
    VG_LITE_S32  = 2,
    VG_LITE_FP32 = 3,
} vg_lite_format_t;

/* Verified from vela_ap.bin vg_lite_init_path @ 0x60faacc4 & vg_lite_draw @ 0x60faae1c */
typedef enum {
    VG_LITE_HIGH   = 2,
    VG_LITE_UPPER  = 3,
    VG_LITE_MEDIUM = 2,
    VG_LITE_LOW    = 0,
} vg_lite_quality_t;

enum {
    VG_LITE_DRAW_ZERO       = 0u,
    VG_LITE_DRAW_STROKE     = 1u,
    VG_LITE_DRAW_FILL_PATH  = 2u,
    VG_LITE_DRAW_FILL_STROKE = 3u,
};

/* VLE Path Command Opcodes (for vg_lite_path_t.path buffer) */
enum {
    VLC_OP_END       = 0x00,
    VLC_OP_CLOSE     = 0x01,
    VLC_OP_MOVE      = 0x02,
    VLC_OP_MOVE_REL  = 0x03,
    VLC_OP_LINE      = 0x04,
    VLC_OP_LINE_REL  = 0x05,
    VLC_OP_QUAD      = 0x06,
    VLC_OP_QUAD_REL  = 0x07,
    VLC_OP_CUBIC     = 0x08,
    VLC_OP_CUBIC_REL = 0x09,
};

typedef struct {
    float m[3][3];
} vg_lite_matrix_t;

typedef struct {
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
} vg_lite_rectangle_t;

/*
 * Exact 188-byte (0xbc) `vg_lite_buffer_t` layout verified from `vela_ap.bin`:
 *   +0x00: width    (int32_t)   - vg_lite_init_grad @ 0x60fb0806
 *   +0x04: height   (int32_t)   - vg_lite_init_grad @ 0x60fb0806
 *   +0x08: stride   (int32_t)   - vg_lite_init_grad @ 0x60fb080a
 *   +0x0c: tiled_0c (uint16_t)
 *   +0x0e: format   (uint16_t)  - vg_lite_allocate  @ 0x60fae952
 *   +0x10: handle   (void *)    - vg_lite_free      @ 0x60faec78
 *   +0x14: memory   (void *)    - vg_lite_free      @ 0x60faec78
 *   +0x18: address  (uint32_t)  - vg_lite_free      @ 0x60faec62
 *   +0x1c..+0xb6: driver-managed yuv / compress / image_mode / transparency fields
 *   +0xb7: mem_mode (uint8_t)   - 0=LINEAR, 8=TILED (vg_lite_allocate @ 0x60fae93c)
 *   Total size = 0xbc (188 B, verified by memcmp len #0xbc in vg_lite_free @ 0x60faec54).
 */
typedef struct {
    int32_t  width;
    int32_t  height;
    int32_t  stride;
    uint16_t _rsv_0c;
    uint16_t format;
    void    *handle;
    void    *memory;
    uint32_t address;
    uint8_t  _drv_opaque[0x9bu]; /* +0x1c .. +0xb6 */
    uint8_t  mem_mode;           /* +0xb7 */
    uint8_t  _pad_b8[4];         /* +0xb8 .. +0xbb -> total 0xbc */
} vg_lite_buffer_t;

/*
 * Exact 368-byte (0x170) `vg_lite_linear_gradient_t` layout verified from `vela_ap.bin`:
 *   +0x00: colors[16] (64 B)
 *   +0x40: count      (4 B, checked 1..16 in vg_lite_set_grad @ 0x60fb0824)
 *   +0x44: stops[16]  (64 B)
 *   +0x84: matrix     (36 B, returned by vg_lite_get_grad_matrix @ 0x60fb0ab4)
 *   +0xa8: _pad_a8[3] (12 B)
 *   +0xb4: image      (188 B vg_lite_buffer_t; init_grad @ 0x60fb0818 passes grad+0xb4)
 */
typedef struct {
    uint32_t          colors[16];
    uint32_t          count;
    uint32_t          stops[16];
    vg_lite_matrix_t  matrix;
    uint32_t          _pad_a8[3];
    vg_lite_buffer_t  image;
} vg_lite_linear_gradient_t;

/*
 * Exact 72-byte (0x48) `vg_lite_path_t` layout verified from `vg_lite_init_path` @ 0x60faacc4
 * and `vg_lite_draw` @ 0x60faade0 in unpacked `vela_ap.bin`:
 *   +0x00..+0x0f: bounding_box[4] (16 B)
 *   +0x10: quality        (uint8_t: 2=VG_LITE_HIGH; 1 is rejected!)
 *   +0x11: format         (uint8_t: 3=VG_LITE_FP32)
 *   +0x14..+0x27: uploaded[5] (20 B)
 *   +0x28: path_length    (uint32_t, bytes)
 *   +0x2c: path           (void *, FP32 VLE command buffer)
 *   +0x30: path_changed   (int8_t, 1)
 *   +0x31: pdata_internal (int8_t, 0)
 *   +0x32: path_type      (uint8_t, 2=VG_LITE_DRAW_FILL_PATH)
 *   +0x33: add_end        (uint8_t, 0)
 *   +0x34..+0x47: stroke / tail (20 B) -> total 0x48 bytes
 */
typedef struct {
    float             bounding_box[4]; /* +0x00 */
    uint8_t           quality;         /* +0x10 */
    uint8_t           format;          /* +0x11 */
    uint8_t           _pad_12[2];      /* +0x12 */
    uint32_t          uploaded[5];     /* +0x14 */
    uint32_t          path_length;     /* +0x28 */
    void             *path;            /* +0x2c */
    int8_t            path_changed;    /* +0x30 */
    int8_t            pdata_internal;  /* +0x31 */
    uint8_t           path_type;       /* +0x32 */
    uint8_t           add_end;         /* +0x33 */
    uint8_t           _tail_34[0x14];  /* +0x34 .. +0x47 */
} vg_lite_path_t;

/* --------------------------------------------------------------------------
 * Typed Function Pointers & Inline Wrappers
 * -------------------------------------------------------------------------- */
typedef vg_lite_error_t   (*fn_vg_lite_identity_t)(vg_lite_matrix_t *matrix);
typedef vg_lite_error_t   (*fn_vg_lite_translate_t)(float x, float y, vg_lite_matrix_t *matrix);
typedef vg_lite_error_t   (*fn_vg_lite_scale_t)(float sx, float sy, vg_lite_matrix_t *matrix);
typedef vg_lite_error_t   (*fn_vg_lite_rotate_t)(float degrees, vg_lite_matrix_t *matrix);
typedef vg_lite_error_t   (*fn_vg_lite_draw_t)(
    vg_lite_buffer_t *target, vg_lite_path_t *path, vg_lite_fill_t fill_rule,
    vg_lite_matrix_t *matrix, vg_lite_blend_t blend, vg_lite_color_t color);
typedef vg_lite_error_t   (*fn_vg_lite_draw_grad_t)(
    vg_lite_buffer_t *target, vg_lite_path_t *path, vg_lite_fill_t fill_rule,
    vg_lite_matrix_t *matrix, vg_lite_linear_gradient_t *grad, vg_lite_blend_t blend);
typedef vg_lite_error_t   (*fn_vg_lite_clear_t)(
    vg_lite_buffer_t *target, vg_lite_rectangle_t *rect, vg_lite_color_t color);
typedef vg_lite_error_t   (*fn_vg_lite_blit_rect_t)(
    vg_lite_buffer_t *target, vg_lite_buffer_t *source, uint32_t *rect,
    vg_lite_matrix_t *matrix, vg_lite_blend_t blend, vg_lite_color_t color,
    vg_lite_filter_t filter);
typedef vg_lite_error_t   (*fn_vg_lite_buf_t)(vg_lite_buffer_t *buffer);
typedef vg_lite_error_t   (*fn_vg_lite_set_scissor_t)(int32_t x, int32_t y, int32_t r, int32_t b);
typedef vg_lite_error_t   (*fn_vg_lite_void_t)(void);
typedef uint32_t          (*fn_vg_lite_query_feature_t)(uint32_t feature);
typedef vg_lite_error_t   (*fn_vg_lite_grad_t)(vg_lite_linear_gradient_t *grad);
typedef vg_lite_error_t   (*fn_vg_lite_set_grad_t)(
    vg_lite_linear_gradient_t *grad, uint32_t count, uint32_t *colors, uint32_t *stops);
typedef vg_lite_matrix_t *(*fn_vg_lite_get_grad_matrix_t)(vg_lite_linear_gradient_t *grad);

static inline vg_lite_error_t o65m_vg_lite_allocate(vg_lite_buffer_t *buf) {
    return O65M_CALL_FW(fn_vg_lite_buf_t, FW_VG_LITE_ALLOCATE)(buf);
}
static inline vg_lite_error_t o65m_vg_lite_free(vg_lite_buffer_t *buf) {
    return O65M_CALL_FW(fn_vg_lite_buf_t, FW_VG_LITE_FREE)(buf);
}
static inline vg_lite_error_t o65m_vg_lite_identity(vg_lite_matrix_t *m) {
    return O65M_CALL_FW(fn_vg_lite_identity_t, FW_VG_LITE_IDENTITY)(m);
}
static inline vg_lite_error_t o65m_vg_lite_translate(float x, float y, vg_lite_matrix_t *m) {
    return O65M_CALL_FW(fn_vg_lite_translate_t, FW_VG_LITE_TRANSLATE)(x, y, m);
}
static inline vg_lite_error_t o65m_vg_lite_scale(float sx, float sy, vg_lite_matrix_t *m) {
    return O65M_CALL_FW(fn_vg_lite_scale_t, FW_VG_LITE_SCALE)(sx, sy, m);
}
static inline vg_lite_error_t o65m_vg_lite_rotate(float deg, vg_lite_matrix_t *m) {
    return O65M_CALL_FW(fn_vg_lite_rotate_t, FW_VG_LITE_ROTATE)(deg, m);
}
static inline vg_lite_error_t o65m_vg_lite_draw(
    vg_lite_buffer_t *target, vg_lite_path_t *path, vg_lite_fill_t fill_rule,
    vg_lite_matrix_t *m, vg_lite_blend_t blend, vg_lite_color_t color) {
    return O65M_CALL_FW(fn_vg_lite_draw_t, FW_VG_LITE_DRAW)(target, path, fill_rule, m, blend, color);
}
static inline vg_lite_error_t o65m_vg_lite_draw_grad(
    vg_lite_buffer_t *target, vg_lite_path_t *path, vg_lite_fill_t fill_rule,
    vg_lite_matrix_t *m, vg_lite_linear_gradient_t *grad, vg_lite_blend_t blend) {
    return O65M_CALL_FW(fn_vg_lite_draw_grad_t, FW_VG_LITE_DRAW_GRAD)(target, path, fill_rule, m, grad, blend);
}
static inline vg_lite_error_t o65m_vg_lite_clear(
    vg_lite_buffer_t *target, vg_lite_rectangle_t *rect, vg_lite_color_t color) {
    return O65M_CALL_FW(fn_vg_lite_clear_t, FW_VG_LITE_CLEAR)(target, rect, color);
}
static inline vg_lite_error_t o65m_vg_lite_set_scissor(int32_t x, int32_t y, int32_t r, int32_t b) {
    return O65M_CALL_FW(fn_vg_lite_set_scissor_t, FW_VG_LITE_SET_SCISSOR)(x, y, r, b);
}
static inline vg_lite_error_t o65m_vg_lite_enable_scissor(void) {
    return O65M_CALL_FW(fn_vg_lite_void_t, FW_VG_LITE_ENABLE_SCISSOR)();
}
static inline vg_lite_error_t o65m_vg_lite_flush(void) {
    return O65M_CALL_FW(fn_vg_lite_void_t, FW_VG_LITE_FLUSH)();
}
static inline vg_lite_error_t o65m_vg_lite_finish(void) {
    return O65M_CALL_FW(fn_vg_lite_void_t, FW_VG_LITE_FINISH)();
}
static inline uint32_t o65m_vg_lite_query_feature(uint32_t feat) {
    return O65M_CALL_FW(fn_vg_lite_query_feature_t, FW_VG_LITE_QUERY_FEATURE)(feat);
}
static inline vg_lite_error_t o65m_vg_lite_init_grad(vg_lite_linear_gradient_t *g) {
    return O65M_CALL_FW(fn_vg_lite_grad_t, FW_VG_LITE_INIT_GRAD)(g);
}
static inline vg_lite_error_t o65m_vg_lite_set_grad(
    vg_lite_linear_gradient_t *g, uint32_t count, uint32_t *colors, uint32_t *stops) {
    return O65M_CALL_FW(fn_vg_lite_set_grad_t, FW_VG_LITE_SET_GRAD)(g, count, colors, stops);
}
static inline vg_lite_error_t o65m_vg_lite_update_grad(vg_lite_linear_gradient_t *g) {
    return O65M_CALL_FW(fn_vg_lite_grad_t, FW_VG_LITE_UPDATE_GRAD)(g);
}
static inline vg_lite_error_t o65m_vg_lite_clear_grad(vg_lite_linear_gradient_t *g) {
    return O65M_CALL_FW(fn_vg_lite_grad_t, FW_VG_LITE_CLEAR_GRAD)(g);
}
static inline vg_lite_matrix_t *o65m_vg_lite_get_grad_matrix(vg_lite_linear_gradient_t *g) {
    return O65M_CALL_FW(fn_vg_lite_get_grad_matrix_t, FW_VG_LITE_GET_GRAD_MATRIX)(g);
}

/* ABI-independent pure-C 3x3 matrix helpers (safe under both hard-float and soft-float) */
static inline void o65m_vg_mat_identity(vg_lite_matrix_t *m) {
    m->m[0][0] = 1.0f; m->m[0][1] = 0.0f; m->m[0][2] = 0.0f;
    m->m[1][0] = 0.0f; m->m[1][1] = 1.0f; m->m[1][2] = 0.0f;
    m->m[2][0] = 0.0f; m->m[2][1] = 0.0f; m->m[2][2] = 1.0f;
}

static inline void o65m_vg_mat_set_trs(vg_lite_matrix_t *m,
                                       float tx, float ty,
                                       float cos_a, float sin_a,
                                       float sx, float sy) {
    m->m[0][0] =  cos_a * sx; m->m[0][1] = -sin_a * sy; m->m[0][2] = tx;
    m->m[1][0] =  sin_a * sx; m->m[1][1] =  cos_a * sy; m->m[1][2] = ty;
    m->m[2][0] =  0.0f;       m->m[2][1] =  0.0f;       m->m[2][2] = 1.0f;
}

#ifdef __cplusplus
}
#endif

#endif /* O65M_VG_LITE_H */
