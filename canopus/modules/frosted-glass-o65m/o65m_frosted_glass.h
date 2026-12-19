/*
 * o65m_frosted_glass.h — REDMI Watch 5 eSIM (o65m, FW 3.110.078)
 * Real-Time Q12 Linear-Space Frosted Gaussian Blur & Liquid Glass SDK
 *
 * Ported from HyperOS 4 (Redmi Watch 7 / q65, 4.100.125) `lvx_image_gaussian`
 * Q12 sRGB<->Linear frosted LUTs for zero-flash execution on o65m.
 *
 * Three ways to use this header:
 *   1. Canopus Client Module (recommended, zero LUT/code duplication):
 *        #include "o65m_frosted_glass.h"
 *        const o65m_fg_api_v1_t *fg = o65m_fg_discover_api(ctx);
 *        if (fg) fg->capture_and_blur(dst, 108, 128, &params);
 *
 *   2. Native App / Any LVGL Image Consumer (via S: virtual filesystem):
 *        lv_image_set_src(img, "S:/frosted/screen.bin");  // standard blur
 *        lv_image_set_src(img, "S:/frosted/card.bin");    // blur + specular rim
 *        lv_image_set_src(img, "S:/frosted/light.bin");   // light blur (r=3)
 *        lv_image_set_src(img, "S:/frosted/heavy.bin");   // heavy blur (r=10)
 *
 *   3. Standalone / Resident Provider (embeds exact q65 Q12 LUTs + pure-C blur):
 *        #define O65M_FG_IMPLEMENTATION
 *        #include "o65m_frosted_glass.h"
 *
 * Zero libc, zero libm, zero malloc. Pure integer Q12 arithmetic.
 */

#ifndef O65M_FROSTED_GLASS_H
#define O65M_FROSTED_GLASS_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Shared runtime ABI discovery descriptor written by frosted-glass-o65m */
#define O65M_FG_ABI_PATH          "/tmp/frosted_glass.abi"
#define O65M_FG_ABI_MAGIC         0x3147464Fu /* "OFG1" */
#define O65M_FG_ABI_VERSION       1u

/* QuickApp file-based IPC bridge paths */
#define O65M_FG_REQ_PATH          "/tmp/frosted_req.txt"
#define O65M_FG_STATUS_PATH       "/tmp/frosted_status.json"
#define O65M_FG_DEFAULT_PNG_PATH  "/tmp/frosted_out.png"
#define O65M_FG_DEFAULT_BIN_PATH  "/tmp/frosted_out.bin"

/* Default 1/4-resolution frosted canvas for 432x514 AMOLED (108x128 BGRA8888 = 55,296 B) */
#define O65M_FG_DEFAULT_W         108u
#define O65M_FG_DEFAULT_H         128u
#define O65M_FG_MAX_W             160u
#define O65M_FG_MAX_H             192u

/* LVGL v9 image binary header magic & color formats */
#define O65M_FG_LV_MAGIC          0x19u
#define O65M_FG_LV_CF_RGB888      0x0Fu
#define O65M_FG_LV_CF_ARGB8888    0x10u
#define O65M_FG_LV_CF_XRGB8888    0x11u
#define O65M_FG_LV_CF_RGB565      0x12u

/* Blur & liquid-glass styling parameters */
typedef struct {
    uint8_t  radius;         /* Separable box blur radius in output px (1..24, default 6) */
    uint8_t  passes;         /* Number of box-blur passes (1..3, default 3 ~= Gaussian) */
    uint8_t  dark_lift;      /* 1 = use q65 dark-floor lift LUT (min 4), 0 = pure linear->sRGB */
    uint8_t  rim_highlight;  /* 1 = draw subtle liquid-glass top/bottom specular rim */
    uint32_t tint_argb;      /* Optional glass tint color 0xAARRGGBB (0 = none) */
    uint8_t  tint_alpha;     /* Tint blend strength 0..255 (0 = disabled) */
    uint8_t  reserved[3];
} o65m_fg_params_t;

static inline void o65m_fg_params_default(o65m_fg_params_t *p)
{
    if (!p) return;
    p->radius        = 6u;
    p->passes        = 3u;
    p->dark_lift     = 1u;
    p->rim_highlight = 0u;
    p->tint_argb     = 0xFFFFFFFFu;
    p->tint_alpha    = 20u; /* subtle ~8% frosted white veil */
    p->reserved[0]   = 0u;
    p->reserved[1]   = 0u;
    p->reserved[2]   = 0u;
}

/* LVGL v9 12-byte image header for S:/ virtual .bin files */
typedef struct __attribute__((packed)) {
    uint8_t  magic;       /* 0x19 */
    uint8_t  cf;          /* 0x10 (ARGB8888 = BGRA byte order on little-endian ARM) */
    uint16_t flags;       /* 0 */
    uint16_t w;
    uint16_t h;
    uint16_t stride;      /* w * 4 */
    uint16_t reserved_2;  /* 0 */
} o65m_fg_lv_bin_hdr_t;

/* Shared resident runtime ABI v1 exported by frosted-glass-o65m */
typedef struct {
    uint32_t magic;       /* O65M_FG_ABI_MAGIC */
    uint32_t version;     /* O65M_FG_ABI_VERSION */
    uint32_t struct_size; /* sizeof(o65m_fg_api_v1_t) */

    /* Capture live active screen framebuffer, downsample & Q12 blur into BGRA8888 dst.
     * Returns 0 on success, negative error code on failure. */
    int32_t (*capture_and_blur)(uint8_t *dst_bgra, uint16_t dst_w, uint16_t dst_h,
                                const o65m_fg_params_t *params);

    /* Downsample & Q12 blur an arbitrary source buffer (cf: 0x10 ARGB8888, 0x11 XRGB8888,
     * 0x12 RGB565, 0x0F RGB888) into BGRA8888 dst. */
    int32_t (*blur_buffer)(const uint8_t *src, uint16_t src_w, uint16_t src_h,
                           uint16_t src_stride, uint8_t src_cf,
                           uint8_t *dst_bgra, uint16_t dst_w, uint16_t dst_h,
                           const o65m_fg_params_t *params);

    /* Capture live screen, blur, and write a standard uncompressed PNG file for QuickApp/UI. */
    int32_t (*capture_to_png)(const char *out_path, uint16_t dst_w, uint16_t dst_h,
                              const o65m_fg_params_t *params);

    /* Capture live screen, blur, and write an LVGL v9 .bin file. */
    int32_t (*capture_to_lvbin)(const char *out_path, uint16_t dst_w, uint16_t dst_h,
                                const o65m_fg_params_t *params);

    /* Telemetry & runtime control */
    uint32_t (*get_last_cost_ms)(void);
    uint32_t (*get_capture_count)(void);
    int32_t  (*set_system_hook)(uint32_t enabled);
    uint32_t (*get_system_hook)(void);
} o65m_fg_api_v1_t;

/* On-disk 16-byte descriptor written at /tmp/frosted_glass.abi */
typedef struct {
    uint32_t magic;       /* O65M_FG_ABI_MAGIC */
    uint32_t version;     /* O65M_FG_ABI_VERSION */
    uint32_t api_ptr;     /* (uint32_t)(uintptr_t)&g_fg_api_v1 */
    uint32_t checksum;    /* magic ^ version ^ api_ptr */
} o65m_fg_abi_desc_t;

/* Discover resident frosted-glass-o65m API from another Canopus module (requires canopus_context_v1).
 * Only compiled when CANOPUS_ABI_MAJOR is defined (i.e. inside a Canopus module). */
#ifdef CANOPUS_ABI_MAJOR
static inline const o65m_fg_api_v1_t *o65m_fg_discover_api(const struct canopus_context_v1 *ctx)
{
    int32_t fd;
    o65m_fg_abi_desc_t desc;
    int32_t n;
    const o65m_fg_api_v1_t *api;

    if (!ctx || !ctx->fs || !ctx->fs->open || !ctx->fs->read || !ctx->fs->close) {
        return (const o65m_fg_api_v1_t *)0;
    }
    fd = ctx->fs->open(ctx, O65M_FG_ABI_PATH, CANOPUS_FS_READ);
    if (fd < 0) return (const o65m_fg_api_v1_t *)0;
    n = ctx->fs->read(ctx, fd, &desc, (uint32_t)sizeof(desc));
    (void)ctx->fs->close(ctx, fd);
    if (n != (int32_t)sizeof(desc)) return (const o65m_fg_api_v1_t *)0;
    if (desc.magic != O65M_FG_ABI_MAGIC || desc.version != O65M_FG_ABI_VERSION) {
        return (const o65m_fg_api_v1_t *)0;
    }
    if ((desc.magic ^ desc.version ^ desc.api_ptr) != desc.checksum || desc.api_ptr == 0u) {
        return (const o65m_fg_api_v1_t *)0;
    }
    api = (const o65m_fg_api_v1_t *)(uintptr_t)desc.api_ptr;
    if (api->magic != O65M_FG_ABI_MAGIC || api->version != O65M_FG_ABI_VERSION) {
        return (const o65m_fg_api_v1_t *)0;
    }
    return api;
}
#endif /* CANOPUS_ABI_MAJOR */

/* ==========================================================================
 * Implementation Section (define O65M_FG_IMPLEMENTATION in ONE translation unit)
 * ========================================================================== */
#ifdef O65M_FG_IMPLEMENTATION

/* Exact Redmi Watch 7 (q65, HyperOS 4.100.125) sRGB -> Linear Q12 LUT (256 x u16)
 * Extracted verbatim from vela_resource.bin: misc/gaussian/frosted_srgb_to_linear_q12.bin */
static const uint16_t s_o65m_fg_srgb_to_q12[256] = {
       0u,    0u,    0u,    0u,    0u,    1u,    1u,    2u,    2u,    3u,    3u,    4u,
       5u,    6u,    7u,    8u,    9u,   11u,   12u,   14u,   15u,   17u,   19u,   21u,
      23u,   25u,   27u,   29u,   32u,   34u,   37u,   40u,   43u,   46u,   49u,   52u,
      55u,   59u,   62u,   66u,   70u,   73u,   77u,   82u,   86u,   90u,   95u,   99u,
     104u,  109u,  114u,  119u,  124u,  129u,  135u,  140u,  146u,  152u,  158u,  164u,
     170u,  176u,  182u,  189u,  196u,  202u,  209u,  216u,  224u,  231u,  238u,  246u,
     254u,  261u,  269u,  277u,  286u,  294u,  302u,  311u,  320u,  328u,  337u,  347u,
     356u,  365u,  375u,  384u,  394u,  404u,  414u,  424u,  435u,  445u,  456u,  467u,
     477u,  488u,  500u,  511u,  522u,  534u,  545u,  557u,  569u,  581u,  594u,  606u,
     619u,  631u,  644u,  657u,  670u,  683u,  697u,  710u,  724u,  738u,  752u,  766u,
     780u,  794u,  809u,  823u,  838u,  853u,  868u,  884u,  899u,  914u,  930u,  946u,
     962u,  978u,  994u, 1011u, 1027u, 1044u, 1061u, 1078u, 1095u, 1112u, 1130u, 1147u,
    1165u, 1183u, 1201u, 1219u, 1237u, 1256u, 1274u, 1293u, 1312u, 1331u, 1350u, 1370u,
    1389u, 1409u, 1429u, 1449u, 1469u, 1489u, 1509u, 1530u, 1551u, 1572u, 1593u, 1614u,
    1635u, 1657u, 1678u, 1700u, 1722u, 1744u, 1766u, 1789u, 1811u, 1834u, 1857u, 1880u,
    1903u, 1926u, 1950u, 1974u, 1997u, 2021u, 2045u, 2070u, 2094u, 2119u, 2143u, 2168u,
    2193u, 2219u, 2244u, 2270u, 2295u, 2321u, 2347u, 2373u, 2400u, 2426u, 2453u, 2479u,
    2506u, 2534u, 2561u, 2588u, 2616u, 2644u, 2671u, 2700u, 2728u, 2756u, 2785u, 2813u,
    2842u, 2871u, 2900u, 2930u, 2959u, 2989u, 3019u, 3049u, 3079u, 3109u, 3140u, 3170u,
    3201u, 3232u, 3263u, 3295u, 3326u, 3358u, 3390u, 3421u, 3454u, 3486u, 3518u, 3551u,
    3584u, 3617u, 3650u, 3683u, 3716u, 3750u, 3784u, 3818u, 3852u, 3886u, 3920u, 3955u,
    3990u, 4025u, 4060u, 4095u
};

/* Exact Redmi Watch 7 (q65, HyperOS 4.100.125) Linear Q12 -> sRGB Frosted LUT (4096 x u8)
 * Extracted verbatim from vela_resource.bin: misc/gaussian/frosted_q12_to_srgb_lut.bin
 * Note: includes HyperOS 4 dark-floor lift (rev[0] = 4) to prevent muddy blacks on OLED. */
static const uint8_t s_o65m_fg_q12_to_srgb[4096] = {
      4u,   6u,   8u,  10u,  11u,  12u,  13u,  14u,  15u,  16u,  16u,  17u,  18u,  18u,  19u,  20u,
     20u,  21u,  21u,  22u,  22u,  23u,  23u,  24u,  24u,  25u,  25u,  26u,  26u,  27u,  27u,  27u,
     28u,  28u,  29u,  29u,  29u,  30u,  30u,  30u,  31u,  31u,  31u,  32u,  32u,  32u,  33u,  33u,
     33u,  34u,  34u,  34u,  35u,  35u,  35u,  36u,  36u,  36u,  36u,  37u,  37u,  37u,  38u,  38u,
     38u,  38u,  39u,  39u,  39u,  39u,  40u,  40u,  40u,  41u,  41u,  41u,  41u,  42u,  42u,  42u,
     42u,  42u,  43u,  43u,  43u,  43u,  44u,  44u,  44u,  44u,  45u,  45u,  45u,  45u,  45u,  46u,
     46u,  46u,  46u,  47u,  47u,  47u,  47u,  47u,  48u,  48u,  48u,  48u,  48u,  49u,  49u,  49u,
     49u,  49u,  50u,  50u,  50u,  50u,  50u,  51u,  51u,  51u,  51u,  51u,  52u,  52u,  52u,  52u,
     52u,  53u,  53u,  53u,  53u,  53u,  53u,  54u,  54u,  54u,  54u,  54u,  55u,  55u,  55u,  55u,
     55u,  55u,  56u,  56u,  56u,  56u,  56u,  56u,  57u,  57u,  57u,  57u,  57u,  57u,  58u,  58u,
     58u,  58u,  58u,  58u,  59u,  59u,  59u,  59u,  59u,  59u,  60u,  60u,  60u,  60u,  60u,  60u,
     61u,  61u,  61u,  61u,  61u,  61u,  62u,  62u,  62u,  62u,  62u,  62u,  62u,  63u,  63u,  63u,
     63u,  63u,  63u,  63u,  64u,  64u,  64u,  64u,  64u,  64u,  65u,  65u,  65u,  65u,  65u,  65u,
     65u,  66u,  66u,  66u,  66u,  66u,  66u,  66u,  67u,  67u,  67u,  67u,  67u,  67u,  67u,  67u,
     68u,  68u,  68u,  68u,  68u,  68u,  68u,  69u,  69u,  69u,  69u,  69u,  69u,  69u,  70u,  70u,
     70u,  70u,  70u,  70u,  70u,  70u,  71u,  71u,  71u,  71u,  71u,  71u,  71u,  71u,  72u,  72u,
     72u,  72u,  72u,  72u,  72u,  73u,  73u,  73u,  73u,  73u,  73u,  73u,  73u,  74u,  74u,  74u,
     74u,  74u,  74u,  74u,  74u,  75u,  75u,  75u,  75u,  75u,  75u,  75u,  75u,  75u,  76u,  76u,
     76u,  76u,  76u,  76u,  76u,  76u,  77u,  77u,  77u,  77u,  77u,  77u,  77u,  77u,  78u,  78u,
     78u,  78u,  78u,  78u,  78u,  78u,  78u,  79u,  79u,  79u,  79u,  79u,  79u,  79u,  79u,  79u,
     80u,  80u,  80u,  80u,  80u,  80u,  80u,  80u,  81u,  81u,  81u,  81u,  81u,  81u,  81u,  81u,
     81u,  82u,  82u,  82u,  82u,  82u,  82u,  82u,  82u,  82u,  82u,  83u,  83u,  83u,  83u,  83u,
     83u,  83u,  83u,  83u,  84u,  84u,  84u,  84u,  84u,  84u,  84u,  84u,  84u,  85u,  85u,  85u,
     85u,  85u,  85u,  85u,  85u,  85u,  85u,  86u,  86u,  86u,  86u,  86u,  86u,  86u,  86u,  86u,
     87u,  87u,  87u,  87u,  87u,  87u,  87u,  87u,  87u,  87u,  88u,  88u,  88u,  88u,  88u,  88u,
     88u,  88u,  88u,  88u,  89u,  89u,  89u,  89u,  89u,  89u,  89u,  89u,  89u,  89u,  90u,  90u,
     90u,  90u,  90u,  90u,  90u,  90u,  90u,  90u,  91u,  91u,  91u,  91u,  91u,  91u,  91u,  91u,
     91u,  91u,  91u,  92u,  92u,  92u,  92u,  92u,  92u,  92u,  92u,  92u,  92u,  93u,  93u,  93u,
     93u,  93u,  93u,  93u,  93u,  93u,  93u,  93u,  94u,  94u,  94u,  94u,  94u,  94u,  94u,  94u,
     94u,  94u,  94u,  95u,  95u,  95u,  95u,  95u,  95u,  95u,  95u,  95u,  95u,  96u,  96u,  96u,
     96u,  96u,  96u,  96u,  96u,  96u,  96u,  96u,  97u,  97u,  97u,  97u,  97u,  97u,  97u,  97u,
     97u,  97u,  97u,  97u,  98u,  98u,  98u,  98u,  98u,  98u,  98u,  98u,  98u,  98u,  98u,  99u,
     99u,  99u,  99u,  99u,  99u,  99u,  99u,  99u,  99u,  99u, 100u, 100u, 100u, 100u, 100u, 100u,
    100u, 100u, 100u, 100u, 100u, 100u, 101u, 101u, 101u, 101u, 101u, 101u, 101u, 101u, 101u, 101u,
    101u, 102u, 102u, 102u, 102u, 102u, 102u, 102u, 102u, 102u, 102u, 102u, 102u, 103u, 103u, 103u,
    103u, 103u, 103u, 103u, 103u, 103u, 103u, 103u, 103u, 104u, 104u, 104u, 104u, 104u, 104u, 104u,
    104u, 104u, 104u, 104u, 104u, 105u, 105u, 105u, 105u, 105u, 105u, 105u, 105u, 105u, 105u, 105u,
    105u, 105u, 106u, 106u, 106u, 106u, 106u, 106u, 106u, 106u, 106u, 106u, 106u, 106u, 107u, 107u,
    107u, 107u, 107u, 107u, 107u, 107u, 107u, 107u, 107u, 107u, 107u, 108u, 108u, 108u, 108u, 108u,
    108u, 108u, 108u, 108u, 108u, 108u, 108u, 109u, 109u, 109u, 109u, 109u, 109u, 109u, 109u, 109u,
    109u, 109u, 109u, 109u, 110u, 110u, 110u, 110u, 110u, 110u, 110u, 110u, 110u, 110u, 110u, 110u,
    110u, 111u, 111u, 111u, 111u, 111u, 111u, 111u, 111u, 111u, 111u, 111u, 111u, 111u, 112u, 112u,
    112u, 112u, 112u, 112u, 112u, 112u, 112u, 112u, 112u, 112u, 112u, 113u, 113u, 113u, 113u, 113u,
    113u, 113u, 113u, 113u, 113u, 113u, 113u, 113u, 113u, 114u, 114u, 114u, 114u, 114u, 114u, 114u,
    114u, 114u, 114u, 114u, 114u, 114u, 115u, 115u, 115u, 115u, 115u, 115u, 115u, 115u, 115u, 115u,
    115u, 115u, 115u, 115u, 116u, 116u, 116u, 116u, 116u, 116u, 116u, 116u, 116u, 116u, 116u, 116u,
    116u, 116u, 117u, 117u, 117u, 117u, 117u, 117u, 117u, 117u, 117u, 117u, 117u, 117u, 117u, 117u,
    118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 119u, 119u,
    119u, 119u, 119u, 119u, 119u, 119u, 119u, 119u, 119u, 119u, 119u, 119u, 120u, 120u, 120u, 120u,
    120u, 120u, 120u, 120u, 120u, 120u, 120u, 120u, 120u, 120u, 121u, 121u, 121u, 121u, 121u, 121u,
    121u, 121u, 121u, 121u, 121u, 121u, 121u, 121u, 121u, 122u, 122u, 122u, 122u, 122u, 122u, 122u,
    122u, 122u, 122u, 122u, 122u, 122u, 122u, 123u, 123u, 123u, 123u, 123u, 123u, 123u, 123u, 123u,
    123u, 123u, 123u, 123u, 123u, 123u, 124u, 124u, 124u, 124u, 124u, 124u, 124u, 124u, 124u, 124u,
    124u, 124u, 124u, 124u, 124u, 125u, 125u, 125u, 125u, 125u, 125u, 125u, 125u, 125u, 125u, 125u,
    125u, 125u, 125u, 125u, 126u, 126u, 126u, 126u, 126u, 126u, 126u, 126u, 126u, 126u, 126u, 126u,
    126u, 126u, 126u, 126u, 127u, 127u, 127u, 127u, 127u, 127u, 127u, 127u, 127u, 127u, 127u, 127u,
    127u, 127u, 127u, 128u, 128u, 128u, 128u, 128u, 128u, 128u, 128u, 128u, 128u, 128u, 128u, 128u,
    128u, 128u, 129u, 129u, 129u, 129u, 129u, 129u, 129u, 129u, 129u, 129u, 129u, 129u, 129u, 129u,
    129u, 129u, 130u, 130u, 130u, 130u, 130u, 130u, 130u, 130u, 130u, 130u, 130u, 130u, 130u, 130u,
    130u, 130u, 131u, 131u, 131u, 131u, 131u, 131u, 131u, 131u, 131u, 131u, 131u, 131u, 131u, 131u,
    131u, 131u, 132u, 132u, 132u, 132u, 132u, 132u, 132u, 132u, 132u, 132u, 132u, 132u, 132u, 132u,
    132u, 132u, 133u, 133u, 133u, 133u, 133u, 133u, 133u, 133u, 133u, 133u, 133u, 133u, 133u, 133u,
    133u, 133u, 134u, 134u, 134u, 134u, 134u, 134u, 134u, 134u, 134u, 134u, 134u, 134u, 134u, 134u,
    134u, 134u, 134u, 135u, 135u, 135u, 135u, 135u, 135u, 135u, 135u, 135u, 135u, 135u, 135u, 135u,
    135u, 135u, 135u, 136u, 136u, 136u, 136u, 136u, 136u, 136u, 136u, 136u, 136u, 136u, 136u, 136u,
    136u, 136u, 136u, 136u, 137u, 137u, 137u, 137u, 137u, 137u, 137u, 137u, 137u, 137u, 137u, 137u,
    137u, 137u, 137u, 137u, 137u, 138u, 138u, 138u, 138u, 138u, 138u, 138u, 138u, 138u, 138u, 138u,
    138u, 138u, 138u, 138u, 138u, 138u, 139u, 139u, 139u, 139u, 139u, 139u, 139u, 139u, 139u, 139u,
    139u, 139u, 139u, 139u, 139u, 139u, 139u, 140u, 140u, 140u, 140u, 140u, 140u, 140u, 140u, 140u,
    140u, 140u, 140u, 140u, 140u, 140u, 140u, 140u, 141u, 141u, 141u, 141u, 141u, 141u, 141u, 141u,
    141u, 141u, 141u, 141u, 141u, 141u, 141u, 141u, 141u, 141u, 142u, 142u, 142u, 142u, 142u, 142u,
    142u, 142u, 142u, 142u, 142u, 142u, 142u, 142u, 142u, 142u, 142u, 143u, 143u, 143u, 143u, 143u,
    143u, 143u, 143u, 143u, 143u, 143u, 143u, 143u, 143u, 143u, 143u, 143u, 143u, 144u, 144u, 144u,
    144u, 144u, 144u, 144u, 144u, 144u, 144u, 144u, 144u, 144u, 144u, 144u, 144u, 144u, 144u, 145u,
    145u, 145u, 145u, 145u, 145u, 145u, 145u, 145u, 145u, 145u, 145u, 145u, 145u, 145u, 145u, 145u,
    145u, 146u, 146u, 146u, 146u, 146u, 146u, 146u, 146u, 146u, 146u, 146u, 146u, 146u, 146u, 146u,
    146u, 146u, 146u, 147u, 147u, 147u, 147u, 147u, 147u, 147u, 147u, 147u, 147u, 147u, 147u, 147u,
    147u, 147u, 147u, 147u, 147u, 148u, 148u, 148u, 148u, 148u, 148u, 148u, 148u, 148u, 148u, 148u,
    148u, 148u, 148u, 148u, 148u, 148u, 148u, 148u, 149u, 149u, 149u, 149u, 149u, 149u, 149u, 149u,
    149u, 149u, 149u, 149u, 149u, 149u, 149u, 149u, 149u, 149u, 150u, 150u, 150u, 150u, 150u, 150u,
    150u, 150u, 150u, 150u, 150u, 150u, 150u, 150u, 150u, 150u, 150u, 150u, 150u, 151u, 151u, 151u,
    151u, 151u, 151u, 151u, 151u, 151u, 151u, 151u, 151u, 151u, 151u, 151u, 151u, 151u, 151u, 151u,
    152u, 152u, 152u, 152u, 152u, 152u, 152u, 152u, 152u, 152u, 152u, 152u, 152u, 152u, 152u, 152u,
    152u, 152u, 152u, 153u, 153u, 153u, 153u, 153u, 153u, 153u, 153u, 153u, 153u, 153u, 153u, 153u,
    153u, 153u, 153u, 153u, 153u, 153u, 154u, 154u, 154u, 154u, 154u, 154u, 154u, 154u, 154u, 154u,
    154u, 154u, 154u, 154u, 154u, 154u, 154u, 154u, 154u, 154u, 155u, 155u, 155u, 155u, 155u, 155u,
    155u, 155u, 155u, 155u, 155u, 155u, 155u, 155u, 155u, 155u, 155u, 155u, 155u, 156u, 156u, 156u,
    156u, 156u, 156u, 156u, 156u, 156u, 156u, 156u, 156u, 156u, 156u, 156u, 156u, 156u, 156u, 156u,
    156u, 157u, 157u, 157u, 157u, 157u, 157u, 157u, 157u, 157u, 157u, 157u, 157u, 157u, 157u, 157u,
    157u, 157u, 157u, 157u, 157u, 158u, 158u, 158u, 158u, 158u, 158u, 158u, 158u, 158u, 158u, 158u,
    158u, 158u, 158u, 158u, 158u, 158u, 158u, 158u, 158u, 159u, 159u, 159u, 159u, 159u, 159u, 159u,
    159u, 159u, 159u, 159u, 159u, 159u, 159u, 159u, 159u, 159u, 159u, 159u, 159u, 160u, 160u, 160u,
    160u, 160u, 160u, 160u, 160u, 160u, 160u, 160u, 160u, 160u, 160u, 160u, 160u, 160u, 160u, 160u,
    160u, 161u, 161u, 161u, 161u, 161u, 161u, 161u, 161u, 161u, 161u, 161u, 161u, 161u, 161u, 161u,
    161u, 161u, 161u, 161u, 161u, 162u, 162u, 162u, 162u, 162u, 162u, 162u, 162u, 162u, 162u, 162u,
    162u, 162u, 162u, 162u, 162u, 162u, 162u, 162u, 162u, 162u, 163u, 163u, 163u, 163u, 163u, 163u,
    163u, 163u, 163u, 163u, 163u, 163u, 163u, 163u, 163u, 163u, 163u, 163u, 163u, 163u, 163u, 164u,
    164u, 164u, 164u, 164u, 164u, 164u, 164u, 164u, 164u, 164u, 164u, 164u, 164u, 164u, 164u, 164u,
    164u, 164u, 164u, 164u, 165u, 165u, 165u, 165u, 165u, 165u, 165u, 165u, 165u, 165u, 165u, 165u,
    165u, 165u, 165u, 165u, 165u, 165u, 165u, 165u, 165u, 166u, 166u, 166u, 166u, 166u, 166u, 166u,
    166u, 166u, 166u, 166u, 166u, 166u, 166u, 166u, 166u, 166u, 166u, 166u, 166u, 166u, 167u, 167u,
    167u, 167u, 167u, 167u, 167u, 167u, 167u, 167u, 167u, 167u, 167u, 167u, 167u, 167u, 167u, 167u,
    167u, 167u, 167u, 168u, 168u, 168u, 168u, 168u, 168u, 168u, 168u, 168u, 168u, 168u, 168u, 168u,
    168u, 168u, 168u, 168u, 168u, 168u, 168u, 168u, 168u, 169u, 169u, 169u, 169u, 169u, 169u, 169u,
    169u, 169u, 169u, 169u, 169u, 169u, 169u, 169u, 169u, 169u, 169u, 169u, 169u, 169u, 170u, 170u,
    170u, 170u, 170u, 170u, 170u, 170u, 170u, 170u, 170u, 170u, 170u, 170u, 170u, 170u, 170u, 170u,
    170u, 170u, 170u, 170u, 171u, 171u, 171u, 171u, 171u, 171u, 171u, 171u, 171u, 171u, 171u, 171u,
    171u, 171u, 171u, 171u, 171u, 171u, 171u, 171u, 171u, 171u, 172u, 172u, 172u, 172u, 172u, 172u,
    172u, 172u, 172u, 172u, 172u, 172u, 172u, 172u, 172u, 172u, 172u, 172u, 172u, 172u, 172u, 172u,
    173u, 173u, 173u, 173u, 173u, 173u, 173u, 173u, 173u, 173u, 173u, 173u, 173u, 173u, 173u, 173u,
    173u, 173u, 173u, 173u, 173u, 173u, 174u, 174u, 174u, 174u, 174u, 174u, 174u, 174u, 174u, 174u,
    174u, 174u, 174u, 174u, 174u, 174u, 174u, 174u, 174u, 174u, 174u, 174u, 174u, 175u, 175u, 175u,
    175u, 175u, 175u, 175u, 175u, 175u, 175u, 175u, 175u, 175u, 175u, 175u, 175u, 175u, 175u, 175u,
    175u, 175u, 175u, 176u, 176u, 176u, 176u, 176u, 176u, 176u, 176u, 176u, 176u, 176u, 176u, 176u,
    176u, 176u, 176u, 176u, 176u, 176u, 176u, 176u, 176u, 176u, 177u, 177u, 177u, 177u, 177u, 177u,
    177u, 177u, 177u, 177u, 177u, 177u, 177u, 177u, 177u, 177u, 177u, 177u, 177u, 177u, 177u, 177u,
    177u, 178u, 178u, 178u, 178u, 178u, 178u, 178u, 178u, 178u, 178u, 178u, 178u, 178u, 178u, 178u,
    178u, 178u, 178u, 178u, 178u, 178u, 178u, 178u, 179u, 179u, 179u, 179u, 179u, 179u, 179u, 179u,
    179u, 179u, 179u, 179u, 179u, 179u, 179u, 179u, 179u, 179u, 179u, 179u, 179u, 179u, 179u, 180u,
    180u, 180u, 180u, 180u, 180u, 180u, 180u, 180u, 180u, 180u, 180u, 180u, 180u, 180u, 180u, 180u,
    180u, 180u, 180u, 180u, 180u, 180u, 181u, 181u, 181u, 181u, 181u, 181u, 181u, 181u, 181u, 181u,
    181u, 181u, 181u, 181u, 181u, 181u, 181u, 181u, 181u, 181u, 181u, 181u, 181u, 181u, 182u, 182u,
    182u, 182u, 182u, 182u, 182u, 182u, 182u, 182u, 182u, 182u, 182u, 182u, 182u, 182u, 182u, 182u,
    182u, 182u, 182u, 182u, 182u, 182u, 183u, 183u, 183u, 183u, 183u, 183u, 183u, 183u, 183u, 183u,
    183u, 183u, 183u, 183u, 183u, 183u, 183u, 183u, 183u, 183u, 183u, 183u, 183u, 184u, 184u, 184u,
    184u, 184u, 184u, 184u, 184u, 184u, 184u, 184u, 184u, 184u, 184u, 184u, 184u, 184u, 184u, 184u,
    184u, 184u, 184u, 184u, 184u, 185u, 185u, 185u, 185u, 185u, 185u, 185u, 185u, 185u, 185u, 185u,
    185u, 185u, 185u, 185u, 185u, 185u, 185u, 185u, 185u, 185u, 185u, 185u, 185u, 186u, 186u, 186u,
    186u, 186u, 186u, 186u, 186u, 186u, 186u, 186u, 186u, 186u, 186u, 186u, 186u, 186u, 186u, 186u,
    186u, 186u, 186u, 186u, 186u, 186u, 187u, 187u, 187u, 187u, 187u, 187u, 187u, 187u, 187u, 187u,
    187u, 187u, 187u, 187u, 187u, 187u, 187u, 187u, 187u, 187u, 187u, 187u, 187u, 187u, 188u, 188u,
    188u, 188u, 188u, 188u, 188u, 188u, 188u, 188u, 188u, 188u, 188u, 188u, 188u, 188u, 188u, 188u,
    188u, 188u, 188u, 188u, 188u, 188u, 188u, 189u, 189u, 189u, 189u, 189u, 189u, 189u, 189u, 189u,
    189u, 189u, 189u, 189u, 189u, 189u, 189u, 189u, 189u, 189u, 189u, 189u, 189u, 189u, 189u, 190u,
    190u, 190u, 190u, 190u, 190u, 190u, 190u, 190u, 190u, 190u, 190u, 190u, 190u, 190u, 190u, 190u,
    190u, 190u, 190u, 190u, 190u, 190u, 190u, 190u, 191u, 191u, 191u, 191u, 191u, 191u, 191u, 191u,
    191u, 191u, 191u, 191u, 191u, 191u, 191u, 191u, 191u, 191u, 191u, 191u, 191u, 191u, 191u, 191u,
    191u, 192u, 192u, 192u, 192u, 192u, 192u, 192u, 192u, 192u, 192u, 192u, 192u, 192u, 192u, 192u,
    192u, 192u, 192u, 192u, 192u, 192u, 192u, 192u, 192u, 192u, 192u, 193u, 193u, 193u, 193u, 193u,
    193u, 193u, 193u, 193u, 193u, 193u, 193u, 193u, 193u, 193u, 193u, 193u, 193u, 193u, 193u, 193u,
    193u, 193u, 193u, 193u, 194u, 194u, 194u, 194u, 194u, 194u, 194u, 194u, 194u, 194u, 194u, 194u,
    194u, 194u, 194u, 194u, 194u, 194u, 194u, 194u, 194u, 194u, 194u, 194u, 194u, 194u, 195u, 195u,
    195u, 195u, 195u, 195u, 195u, 195u, 195u, 195u, 195u, 195u, 195u, 195u, 195u, 195u, 195u, 195u,
    195u, 195u, 195u, 195u, 195u, 195u, 195u, 196u, 196u, 196u, 196u, 196u, 196u, 196u, 196u, 196u,
    196u, 196u, 196u, 196u, 196u, 196u, 196u, 196u, 196u, 196u, 196u, 196u, 196u, 196u, 196u, 196u,
    196u, 197u, 197u, 197u, 197u, 197u, 197u, 197u, 197u, 197u, 197u, 197u, 197u, 197u, 197u, 197u,
    197u, 197u, 197u, 197u, 197u, 197u, 197u, 197u, 197u, 197u, 197u, 198u, 198u, 198u, 198u, 198u,
    198u, 198u, 198u, 198u, 198u, 198u, 198u, 198u, 198u, 198u, 198u, 198u, 198u, 198u, 198u, 198u,
    198u, 198u, 198u, 198u, 198u, 199u, 199u, 199u, 199u, 199u, 199u, 199u, 199u, 199u, 199u, 199u,
    199u, 199u, 199u, 199u, 199u, 199u, 199u, 199u, 199u, 199u, 199u, 199u, 199u, 199u, 199u, 199u,
    200u, 200u, 200u, 200u, 200u, 200u, 200u, 200u, 200u, 200u, 200u, 200u, 200u, 200u, 200u, 200u,
    200u, 200u, 200u, 200u, 200u, 200u, 200u, 200u, 200u, 200u, 201u, 201u, 201u, 201u, 201u, 201u,
    201u, 201u, 201u, 201u, 201u, 201u, 201u, 201u, 201u, 201u, 201u, 201u, 201u, 201u, 201u, 201u,
    201u, 201u, 201u, 201u, 201u, 202u, 202u, 202u, 202u, 202u, 202u, 202u, 202u, 202u, 202u, 202u,
    202u, 202u, 202u, 202u, 202u, 202u, 202u, 202u, 202u, 202u, 202u, 202u, 202u, 202u, 202u, 203u,
    203u, 203u, 203u, 203u, 203u, 203u, 203u, 203u, 203u, 203u, 203u, 203u, 203u, 203u, 203u, 203u,
    203u, 203u, 203u, 203u, 203u, 203u, 203u, 203u, 203u, 203u, 204u, 204u, 204u, 204u, 204u, 204u,
    204u, 204u, 204u, 204u, 204u, 204u, 204u, 204u, 204u, 204u, 204u, 204u, 204u, 204u, 204u, 204u,
    204u, 204u, 204u, 204u, 204u, 204u, 205u, 205u, 205u, 205u, 205u, 205u, 205u, 205u, 205u, 205u,
    205u, 205u, 205u, 205u, 205u, 205u, 205u, 205u, 205u, 205u, 205u, 205u, 205u, 205u, 205u, 205u,
    205u, 206u, 206u, 206u, 206u, 206u, 206u, 206u, 206u, 206u, 206u, 206u, 206u, 206u, 206u, 206u,
    206u, 206u, 206u, 206u, 206u, 206u, 206u, 206u, 206u, 206u, 206u, 206u, 207u, 207u, 207u, 207u,
    207u, 207u, 207u, 207u, 207u, 207u, 207u, 207u, 207u, 207u, 207u, 207u, 207u, 207u, 207u, 207u,
    207u, 207u, 207u, 207u, 207u, 207u, 207u, 207u, 208u, 208u, 208u, 208u, 208u, 208u, 208u, 208u,
    208u, 208u, 208u, 208u, 208u, 208u, 208u, 208u, 208u, 208u, 208u, 208u, 208u, 208u, 208u, 208u,
    208u, 208u, 208u, 208u, 209u, 209u, 209u, 209u, 209u, 209u, 209u, 209u, 209u, 209u, 209u, 209u,
    209u, 209u, 209u, 209u, 209u, 209u, 209u, 209u, 209u, 209u, 209u, 209u, 209u, 209u, 209u, 210u,
    210u, 210u, 210u, 210u, 210u, 210u, 210u, 210u, 210u, 210u, 210u, 210u, 210u, 210u, 210u, 210u,
    210u, 210u, 210u, 210u, 210u, 210u, 210u, 210u, 210u, 210u, 210u, 210u, 211u, 211u, 211u, 211u,
    211u, 211u, 211u, 211u, 211u, 211u, 211u, 211u, 211u, 211u, 211u, 211u, 211u, 211u, 211u, 211u,
    211u, 211u, 211u, 211u, 211u, 211u, 211u, 211u, 212u, 212u, 212u, 212u, 212u, 212u, 212u, 212u,
    212u, 212u, 212u, 212u, 212u, 212u, 212u, 212u, 212u, 212u, 212u, 212u, 212u, 212u, 212u, 212u,
    212u, 212u, 212u, 212u, 213u, 213u, 213u, 213u, 213u, 213u, 213u, 213u, 213u, 213u, 213u, 213u,
    213u, 213u, 213u, 213u, 213u, 213u, 213u, 213u, 213u, 213u, 213u, 213u, 213u, 213u, 213u, 213u,
    213u, 214u, 214u, 214u, 214u, 214u, 214u, 214u, 214u, 214u, 214u, 214u, 214u, 214u, 214u, 214u,
    214u, 214u, 214u, 214u, 214u, 214u, 214u, 214u, 214u, 214u, 214u, 214u, 214u, 215u, 215u, 215u,
    215u, 215u, 215u, 215u, 215u, 215u, 215u, 215u, 215u, 215u, 215u, 215u, 215u, 215u, 215u, 215u,
    215u, 215u, 215u, 215u, 215u, 215u, 215u, 215u, 215u, 215u, 216u, 216u, 216u, 216u, 216u, 216u,
    216u, 216u, 216u, 216u, 216u, 216u, 216u, 216u, 216u, 216u, 216u, 216u, 216u, 216u, 216u, 216u,
    216u, 216u, 216u, 216u, 216u, 216u, 216u, 217u, 217u, 217u, 217u, 217u, 217u, 217u, 217u, 217u,
    217u, 217u, 217u, 217u, 217u, 217u, 217u, 217u, 217u, 217u, 217u, 217u, 217u, 217u, 217u, 217u,
    217u, 217u, 217u, 217u, 218u, 218u, 218u, 218u, 218u, 218u, 218u, 218u, 218u, 218u, 218u, 218u,
    218u, 218u, 218u, 218u, 218u, 218u, 218u, 218u, 218u, 218u, 218u, 218u, 218u, 218u, 218u, 218u,
    218u, 218u, 219u, 219u, 219u, 219u, 219u, 219u, 219u, 219u, 219u, 219u, 219u, 219u, 219u, 219u,
    219u, 219u, 219u, 219u, 219u, 219u, 219u, 219u, 219u, 219u, 219u, 219u, 219u, 219u, 219u, 220u,
    220u, 220u, 220u, 220u, 220u, 220u, 220u, 220u, 220u, 220u, 220u, 220u, 220u, 220u, 220u, 220u,
    220u, 220u, 220u, 220u, 220u, 220u, 220u, 220u, 220u, 220u, 220u, 220u, 220u, 221u, 221u, 221u,
    221u, 221u, 221u, 221u, 221u, 221u, 221u, 221u, 221u, 221u, 221u, 221u, 221u, 221u, 221u, 221u,
    221u, 221u, 221u, 221u, 221u, 221u, 221u, 221u, 221u, 221u, 221u, 222u, 222u, 222u, 222u, 222u,
    222u, 222u, 222u, 222u, 222u, 222u, 222u, 222u, 222u, 222u, 222u, 222u, 222u, 222u, 222u, 222u,
    222u, 222u, 222u, 222u, 222u, 222u, 222u, 222u, 222u, 223u, 223u, 223u, 223u, 223u, 223u, 223u,
    223u, 223u, 223u, 223u, 223u, 223u, 223u, 223u, 223u, 223u, 223u, 223u, 223u, 223u, 223u, 223u,
    223u, 223u, 223u, 223u, 223u, 223u, 223u, 224u, 224u, 224u, 224u, 224u, 224u, 224u, 224u, 224u,
    224u, 224u, 224u, 224u, 224u, 224u, 224u, 224u, 224u, 224u, 224u, 224u, 224u, 224u, 224u, 224u,
    224u, 224u, 224u, 224u, 224u, 225u, 225u, 225u, 225u, 225u, 225u, 225u, 225u, 225u, 225u, 225u,
    225u, 225u, 225u, 225u, 225u, 225u, 225u, 225u, 225u, 225u, 225u, 225u, 225u, 225u, 225u, 225u,
    225u, 225u, 225u, 225u, 226u, 226u, 226u, 226u, 226u, 226u, 226u, 226u, 226u, 226u, 226u, 226u,
    226u, 226u, 226u, 226u, 226u, 226u, 226u, 226u, 226u, 226u, 226u, 226u, 226u, 226u, 226u, 226u,
    226u, 226u, 227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u,
    227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u, 227u,
    227u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u,
    228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u, 228u,
    229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u,
    229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 229u, 230u,
    230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u,
    230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 230u, 231u,
    231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u,
    231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u, 231u, 232u, 232u,
    232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u,
    232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u, 232u, 233u, 233u,
    233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u,
    233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u, 233u, 234u, 234u,
    234u, 234u, 234u, 234u, 234u, 234u, 234u, 234u, 234u, 234u, 234u, 234u, 234u, 234u, 234u, 234u,
    234u, 234u, 234u, 234u, 234u, 234u, 234u, 234u, 234u, 234u, 234u, 234u, 234u, 235u, 235u, 235u,
    235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u,
    235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u, 235u, 236u, 236u,
    236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u,
    236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u, 236u, 237u, 237u,
    237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u,
    237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u, 237u, 238u, 238u,
    238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u,
    238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 238u, 239u,
    239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u,
    239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u, 239u,
    240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u,
    240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u, 240u,
    240u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u,
    241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u, 241u,
    241u, 241u, 242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u,
    242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u, 242u,
    242u, 242u, 242u, 243u, 243u, 243u, 243u, 243u, 243u, 243u, 243u, 243u, 243u, 243u, 243u, 243u,
    243u, 243u, 243u, 243u, 243u, 243u, 243u, 243u, 243u, 243u, 243u, 243u, 243u, 243u, 243u, 243u,
    243u, 243u, 243u, 243u, 244u, 244u, 244u, 244u, 244u, 244u, 244u, 244u, 244u, 244u, 244u, 244u,
    244u, 244u, 244u, 244u, 244u, 244u, 244u, 244u, 244u, 244u, 244u, 244u, 244u, 244u, 244u, 244u,
    244u, 244u, 244u, 244u, 244u, 244u, 245u, 245u, 245u, 245u, 245u, 245u, 245u, 245u, 245u, 245u,
    245u, 245u, 245u, 245u, 245u, 245u, 245u, 245u, 245u, 245u, 245u, 245u, 245u, 245u, 245u, 245u,
    245u, 245u, 245u, 245u, 245u, 245u, 245u, 245u, 246u, 246u, 246u, 246u, 246u, 246u, 246u, 246u,
    246u, 246u, 246u, 246u, 246u, 246u, 246u, 246u, 246u, 246u, 246u, 246u, 246u, 246u, 246u, 246u,
    246u, 246u, 246u, 246u, 246u, 246u, 246u, 246u, 246u, 246u, 247u, 247u, 247u, 247u, 247u, 247u,
    247u, 247u, 247u, 247u, 247u, 247u, 247u, 247u, 247u, 247u, 247u, 247u, 247u, 247u, 247u, 247u,
    247u, 247u, 247u, 247u, 247u, 247u, 247u, 247u, 247u, 247u, 247u, 247u, 248u, 248u, 248u, 248u,
    248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u,
    248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u, 248u, 249u, 249u,
    249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u,
    249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u, 249u,
    250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u,
    250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u, 250u,
    250u, 250u, 250u, 251u, 251u, 251u, 251u, 251u, 251u, 251u, 251u, 251u, 251u, 251u, 251u, 251u,
    251u, 251u, 251u, 251u, 251u, 251u, 251u, 251u, 251u, 251u, 251u, 251u, 251u, 251u, 251u, 251u,
    251u, 251u, 251u, 251u, 251u, 251u, 252u, 252u, 252u, 252u, 252u, 252u, 252u, 252u, 252u, 252u,
    252u, 252u, 252u, 252u, 252u, 252u, 252u, 252u, 252u, 252u, 252u, 252u, 252u, 252u, 252u, 252u,
    252u, 252u, 252u, 252u, 252u, 252u, 252u, 252u, 252u, 253u, 253u, 253u, 253u, 253u, 253u, 253u,
    253u, 253u, 253u, 253u, 253u, 253u, 253u, 253u, 253u, 253u, 253u, 253u, 253u, 253u, 253u, 253u,
    253u, 253u, 253u, 253u, 253u, 253u, 253u, 253u, 253u, 253u, 253u, 253u, 254u, 254u, 254u, 254u,
    254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u,
    254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 254u, 255u
};

/* Fail closed on unsupported pixel layouts instead of reading them as BGRA. */
static inline uint32_t o65m_fg_row_bytes(uint16_t width, uint8_t cf)
{
    if (cf == O65M_FG_LV_CF_RGB565) return width * 2u;
    if (cf == O65M_FG_LV_CF_RGB888) return width * 3u;
    if (cf == O65M_FG_LV_CF_ARGB8888 || cf == O65M_FG_LV_CF_XRGB8888) return width * 4u;
    return 0u;
}

static inline int o65m_fg_frame_fits(uint16_t w, uint16_t h, uint16_t stride,
                                      uint8_t cf, uint32_t size)
{
    uint32_t row = o65m_fg_row_bytes(w, cf);
    return row && h && stride >= row && (h - 1u) * stride + row <= size;
}

/* Downsample any LVGL framebuffer format (ARGB8888/XRGB8888/RGB565/RGB888) into
 * compact BGRA8888 canvas using 2x2 area-averaged sampling where possible. */
static int32_t o65m_fg_downsample_to_bgra(const uint8_t *src, uint16_t src_w, uint16_t src_h,
                                          uint16_t src_stride, uint8_t src_cf,
                                          uint8_t *dst_bgra, uint16_t dst_w, uint16_t dst_h)
{
    uint32_t y, x;
    uint32_t step_x_fp, step_y_fp;

    if (!src || !dst_bgra || src_w == 0u || src_h == 0u || dst_w == 0u || dst_h == 0u) {
        return -1;
    }
    uint32_t row_bytes = o65m_fg_row_bytes(src_w, src_cf);
    if (!row_bytes || row_bytes > 65535u) return -2;
    if (src_stride == 0u) src_stride = (uint16_t)row_bytes;
    if (src_stride < row_bytes) return -2;

    /* 16.16 fixed-point coordinates */
    step_x_fp = ((uint32_t)src_w << 16) / (uint32_t)dst_w;
    step_y_fp = ((uint32_t)src_h << 16) / (uint32_t)dst_h;

    for (y = 0u; y < dst_h; y++) {
        uint32_t sy0 = (y * step_y_fp) >> 16;
        uint32_t sy1 = sy0 + 1u;
        const uint8_t *row0;
        const uint8_t *row1;
        uint8_t *out = dst_bgra + y * (uint32_t)dst_w * 4u;

        if (sy0 >= src_h) sy0 = (uint32_t)src_h - 1u;
        if (sy1 >= src_h) sy1 = (uint32_t)src_h - 1u;
        row0 = src + sy0 * src_stride;
        row1 = src + sy1 * src_stride;

        if (src_cf == O65M_FG_LV_CF_RGB565) {
            for (x = 0u; x < dst_w; x++) {
                uint32_t sx0 = (x * step_x_fp) >> 16;
                uint32_t sx1 = sx0 + 1u;
                uint16_t p00, p01, p10, p11;
                uint32_t r, g, b;
                if (sx0 >= src_w) sx0 = (uint32_t)src_w - 1u;
                if (sx1 >= src_w) sx1 = (uint32_t)src_w - 1u;
                p00 = (uint16_t)(row0[sx0 * 2u] | ((uint16_t)row0[sx0 * 2u + 1u] << 8));
                p01 = (uint16_t)(row0[sx1 * 2u] | ((uint16_t)row0[sx1 * 2u + 1u] << 8));
                p10 = (uint16_t)(row1[sx0 * 2u] | ((uint16_t)row1[sx0 * 2u + 1u] << 8));
                p11 = (uint16_t)(row1[sx1 * 2u] | ((uint16_t)row1[sx1 * 2u + 1u] << 8));
                r = (((p00 >> 11) & 0x1Fu) + ((p01 >> 11) & 0x1Fu) +
                     ((p10 >> 11) & 0x1Fu) + ((p11 >> 11) & 0x1Fu)) << 1;
                g = (((p00 >> 5) & 0x3Fu) + ((p01 >> 5) & 0x3Fu) +
                     ((p10 >> 5) & 0x3Fu) + ((p11 >> 5) & 0x3Fu));
                b = ((p00 & 0x1Fu) + (p01 & 0x1Fu) +
                     (p10 & 0x1Fu) + (p11 & 0x1Fu)) << 1;
                if (r > 255u) r = 255u;
                if (g > 255u) g = 255u;
                if (b > 255u) b = 255u;
                out[x * 4u + 0u] = (uint8_t)b;
                out[x * 4u + 1u] = (uint8_t)g;
                out[x * 4u + 2u] = (uint8_t)r;
                out[x * 4u + 3u] = 0xFFu;
            }
        } else if (src_cf == O65M_FG_LV_CF_RGB888) {
            for (x = 0u; x < dst_w; x++) {
                uint32_t sx0 = (x * step_x_fp) >> 16;
                uint32_t sx1 = sx0 + 1u;
                const uint8_t *q00, *q01, *q10, *q11;
                if (sx0 >= src_w) sx0 = (uint32_t)src_w - 1u;
                if (sx1 >= src_w) sx1 = (uint32_t)src_w - 1u;
                q00 = row0 + sx0 * 3u;
                q01 = row0 + sx1 * 3u;
                q10 = row1 + sx0 * 3u;
                q11 = row1 + sx1 * 3u;
                out[x * 4u + 0u] = (uint8_t)(((uint32_t)q00[0] + q01[0] + q10[0] + q11[0] + 2u) >> 2);
                out[x * 4u + 1u] = (uint8_t)(((uint32_t)q00[1] + q01[1] + q10[1] + q11[1] + 2u) >> 2);
                out[x * 4u + 2u] = (uint8_t)(((uint32_t)q00[2] + q01[2] + q10[2] + q11[2] + 2u) >> 2);
                out[x * 4u + 3u] = 0xFFu;
            }
        } else {
            /* ARGB8888 (0x10) or XRGB8888 (0x11): little-endian BGRA byte layout */
            for (x = 0u; x < dst_w; x++) {
                uint32_t sx0 = (x * step_x_fp) >> 16;
                uint32_t sx1 = sx0 + 1u;
                const uint8_t *q00, *q01, *q10, *q11;
                if (sx0 >= src_w) sx0 = (uint32_t)src_w - 1u;
                if (sx1 >= src_w) sx1 = (uint32_t)src_w - 1u;
                q00 = row0 + sx0 * 4u;
                q01 = row0 + sx1 * 4u;
                q10 = row1 + sx0 * 4u;
                q11 = row1 + sx1 * 4u;
                out[x * 4u + 0u] = (uint8_t)(((uint32_t)q00[0] + q01[0] + q10[0] + q11[0] + 2u) >> 2);
                out[x * 4u + 1u] = (uint8_t)(((uint32_t)q00[1] + q01[1] + q10[1] + q11[1] + 2u) >> 2);
                out[x * 4u + 2u] = (uint8_t)(((uint32_t)q00[2] + q01[2] + q10[2] + q11[2] + 2u) >> 2);
                out[x * 4u + 3u] = 0xFFu;
            }
        }
    }
    return 0;
}

/* Single-pass O(W*H) separable box blur in Q12 linear space (ping-pong on 3-channel u16 arrays).
 * Scratch buffers lin_a and lin_b must each hold w * h * 3 uint16_t elements. */
static void o65m_fg_box_pass_q12(uint16_t *lin_a, uint16_t *lin_b,
                                 uint16_t w, uint16_t h, uint32_t radius)
{
    uint32_t win = radius * 2u + 1u;
    /* Fixed-point reciprocal: (1 << 16) / win */
    uint32_t inv = (65536u + (win >> 1)) / win;
    uint32_t x, y, i;
    int32_t k;

    /* Horizontal pass: lin_a -> lin_b */
    for (y = 0u; y < h; y++) {
        const uint16_t *row_in = lin_a + y * (uint32_t)w * 3u;
        uint16_t *row_out = lin_b + y * (uint32_t)w * 3u;
        uint32_t sb = 0u, sg = 0u, sr = 0u;

        /* Prime sliding window centered at x = 0 with edge clamping */
        for (k = -(int32_t)radius; k <= (int32_t)radius; k++) {
            uint32_t sx = (k < 0) ? 0u : ((uint32_t)k >= w ? (uint32_t)w - 1u : (uint32_t)k);
            sb += row_in[sx * 3u + 0u];
            sg += row_in[sx * 3u + 1u];
            sr += row_in[sx * 3u + 2u];
        }

        for (x = 0u; x < w; x++) {
            int32_t add_x = (int32_t)x + (int32_t)radius + 1;
            int32_t rem_x = (int32_t)x - (int32_t)radius;
            uint32_t ax = (add_x >= (int32_t)w) ? ((uint32_t)w - 1u) : (uint32_t)add_x;
            uint32_t rx = (rem_x < 0) ? 0u : (uint32_t)rem_x;

            row_out[x * 3u + 0u] = (uint16_t)((sb * inv + 32768u) >> 16);
            row_out[x * 3u + 1u] = (uint16_t)((sg * inv + 32768u) >> 16);
            row_out[x * 3u + 2u] = (uint16_t)((sr * inv + 32768u) >> 16);

            sb = sb + row_in[ax * 3u + 0u] - row_in[rx * 3u + 0u];
            sg = sg + row_in[ax * 3u + 1u] - row_in[rx * 3u + 1u];
            sr = sr + row_in[ax * 3u + 2u] - row_in[rx * 3u + 2u];
        }
    }

    /* Vertical pass: lin_b -> lin_a */
    for (x = 0u; x < w; x++) {
        uint32_t col_off = x * 3u;
        uint32_t stride3 = (uint32_t)w * 3u;
        uint32_t sb = 0u, sg = 0u, sr = 0u;

        for (k = -(int32_t)radius; k <= (int32_t)radius; k++) {
            uint32_t sy = (k < 0) ? 0u : ((uint32_t)k >= h ? (uint32_t)h - 1u : (uint32_t)k);
            const uint16_t *p = lin_b + sy * stride3 + col_off;
            sb += p[0];
            sg += p[1];
            sr += p[2];
        }

        for (y = 0u; y < h; y++) {
            int32_t add_y = (int32_t)y + (int32_t)radius + 1;
            int32_t rem_y = (int32_t)y - (int32_t)radius;
            uint32_t ay = (add_y >= (int32_t)h) ? ((uint32_t)h - 1u) : (uint32_t)add_y;
            uint32_t ry = (rem_y < 0) ? 0u : (uint32_t)rem_y;
            uint16_t *dst_p = lin_a + y * stride3 + col_off;
            const uint16_t *add_p = lin_b + ay * stride3 + col_off;
            const uint16_t *rem_p = lin_b + ry * stride3 + col_off;

            dst_p[0] = (uint16_t)((sb * inv + 32768u) >> 16);
            dst_p[1] = (uint16_t)((sg * inv + 32768u) >> 16);
            dst_p[2] = (uint16_t)((sr * inv + 32768u) >> 16);

            sb = sb + add_p[0] - rem_p[0];
            sg = sg + add_p[1] - rem_p[1];
            sr = sr + add_p[2] - rem_p[2];
        }
    }
    (void)i;
}

/* Full Q12 Frosted Gaussian Blur + Optional Glass Tint + Specular Liquid-Glass Rim.
 * Operates in-place on `bgra` (w*h*4 bytes), using caller-supplied Q12 scratch `lin_a` and `lin_b`
 * (each w*h*3 uint16_t elements, avoiding any malloc). */
static int32_t o65m_fg_blur_q12_inplace(uint8_t *bgra, uint16_t w, uint16_t h,
                                        uint16_t *lin_a, uint16_t *lin_b,
                                        const o65m_fg_params_t *params)
{
    o65m_fg_params_t cfg;
    uint32_t total = (uint32_t)w * (uint32_t)h;
    uint32_t i, p, x, y;
    uint32_t tint_b = 0u, tint_g = 0u, tint_r = 0u, tint_a = 0u;

    if (!bgra || !lin_a || !lin_b || w == 0u || h == 0u) return -1;
    if (params) {
        cfg = *params;
    } else {
        o65m_fg_params_default(&cfg);
    }
    if (cfg.radius == 0u) cfg.radius = 1u;
    if (cfg.radius > 24u) cfg.radius = 24u;
    if (cfg.passes == 0u) cfg.passes = 1u;
    if (cfg.passes > 3u) cfg.passes = 3u;

    /* 1. sRGB u8 -> Linear Q12 (0..4095) using exact q65 LUT */
    for (i = 0u; i < total; i++) {
        const uint8_t *px = bgra + i * 4u;
        uint16_t *lp = lin_a + i * 3u;
        lp[0] = s_o65m_fg_srgb_to_q12[px[0]];
        lp[1] = s_o65m_fg_srgb_to_q12[px[1]];
        lp[2] = s_o65m_fg_srgb_to_q12[px[2]];
    }

    /* 2. Multi-pass separable O(W*H) box blur in linear Q12 space (3 passes ~= Gaussian) */
    for (p = 0u; p < cfg.passes; p++) {
        o65m_fg_box_pass_q12(lin_a, lin_b, w, h, cfg.radius);
    }

    /* 3. Linear Q12 -> sRGB u8 via q65 frosted LUT + optional glass tint */
    if (cfg.tint_alpha > 0u) {
        tint_b = (cfg.tint_argb >> 0)  & 0xFFu;
        tint_g = (cfg.tint_argb >> 8)  & 0xFFu;
        tint_r = (cfg.tint_argb >> 16) & 0xFFu;
        tint_a = cfg.tint_alpha;
    }

    for (i = 0u; i < total; i++) {
        const uint16_t *lp = lin_a + i * 3u;
        uint8_t *px = bgra + i * 4u;
        uint32_t qb = lp[0] > 4095u ? 4095u : lp[0];
        uint32_t qg = lp[1] > 4095u ? 4095u : lp[1];
        uint32_t qr = lp[2] > 4095u ? 4095u : lp[2];
        uint32_t b = s_o65m_fg_q12_to_srgb[qb];
        uint32_t g = s_o65m_fg_q12_to_srgb[qg];
        uint32_t r = s_o65m_fg_q12_to_srgb[qr];

        if (!cfg.dark_lift) {
            b = (b > 4u) ? (b - 4u) : 0u;
            g = (g > 4u) ? (g - 4u) : 0u;
            r = (r > 4u) ? (r - 4u) : 0u;
        }
        if (tint_a > 0u) {
            uint32_t inv_a = 255u - tint_a;
            b = (b * inv_a + tint_b * tint_a + 127u) / 255u;
            g = (g * inv_a + tint_g * tint_a + 127u) / 255u;
            r = (r * inv_a + tint_r * tint_a + 127u) / 255u;
        }
        px[0] = (uint8_t)b;
        px[1] = (uint8_t)g;
        px[2] = (uint8_t)r;
        px[3] = 0xFFu;
    }

    /* 4. Optional Liquid-Glass specular rim highlight (top-left bright rim + bottom subtle sheen) */
    if (cfg.rim_highlight && w >= 8u && h >= 8u) {
        for (y = 0u; y < h; y++) {
            for (x = 0u; x < w; x++) {
                uint32_t boost = 0u;
                if (y == 0u || x == 0u) {
                    boost = 82u; /* crisp top-left glass edge catchlight */
                } else if (y == 1u || x == 1u) {
                    boost = 34u;
                } else if (y + 1u == h || x + 1u == w) {
                    boost = 40u; /* subtle bottom-right refraction rim */
                }
                if (boost > 0u) {
                    uint8_t *px = bgra + (y * (uint32_t)w + x) * 4u;
                    uint32_t b = (uint32_t)px[0] + boost;
                    uint32_t g = (uint32_t)px[1] + boost;
                    uint32_t r = (uint32_t)px[2] + boost;
                    px[0] = (uint8_t)(b > 255u ? 255u : b);
                    px[1] = (uint8_t)(g > 255u ? 255u : g);
                    px[2] = (uint8_t)(r > 255u ? 255u : r);
                }
            }
        }
    }
    return 0;
}

/* ==========================================================================
 * Minimal Zero-Dependency Uncompressed PNG Writer (for QuickApp <image src>)
 * Writes valid RGBA/RGB PNG using stored DEFLATE blocks (RFC 1950 + 1951).
 * ========================================================================== */
static uint32_t o65m_fg_crc32_update(uint32_t crc, const uint8_t *data, uint32_t len)
{
    uint32_t i, j;
    for (i = 0u; i < len; i++) {
        crc ^= (uint32_t)data[i];
        for (j = 0u; j < 8u; j++) {
            if (crc & 1u) crc = (crc >> 1) ^ 0xEDB88320u;
            else crc >>= 1;
        }
    }
    return crc;
}

static void o65m_fg_put_be32(uint8_t *dst, uint32_t v)
{
    dst[0] = (uint8_t)((v >> 24) & 0xFFu);
    dst[1] = (uint8_t)((v >> 16) & 0xFFu);
    dst[2] = (uint8_t)((v >> 8)  & 0xFFu);
    dst[3] = (uint8_t)(v & 0xFFu);
}

/* Encode BGRA8888 buffer into a valid 24-bit RGB PNG (smaller & faster for QuickApp).
 * Returns total PNG byte length written into `out_png`, or 0 if `out_cap` is too small.
 * Required capacity: ~ 68 + h * (1 + w * 3) + 5 * ((h * (1 + w * 3) + 65534) / 65535). */
static uint32_t o65m_fg_encode_rgb_png(const uint8_t *bgra, uint16_t w, uint16_t h,
                                       uint8_t *out_png, uint32_t out_cap)
{
    static const uint8_t png_sig[8] = { 0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au };
    uint32_t row_bytes = 1u + (uint32_t)w * 3u;
    uint32_t raw_size = row_bytes * (uint32_t)h;
    uint32_t num_blocks = (raw_size + 65534u) / 65535u;
    uint32_t zlib_size = 2u + raw_size + num_blocks * 5u + 4u;
    uint32_t total_size = 8u + (12u + 13u) + (12u + zlib_size) + 12u;
    uint32_t pos = 0u;
    uint32_t crc;
    uint32_t adler_s1 = 1u, adler_s2 = 0u;
    uint32_t idat_len_pos, idat_type_pos;
    uint32_t raw_rem = raw_size;
    uint32_t cur_y = 0u, cur_x = 0u; /* cur_x == 0 means filter byte; 1..w*3 means RGB bytes */
    uint32_t i;

    if (!bgra || !out_png || w == 0u || h == 0u || out_cap < total_size) return 0u;

    /* 1. PNG Signature */
    for (i = 0u; i < 8u; i++) out_png[pos++] = png_sig[i];

    /* 2. IHDR chunk (13 bytes, color_type=2 RGB, bit_depth=8) */
    o65m_fg_put_be32(out_png + pos, 13u); pos += 4u;
    idat_type_pos = pos;
    out_png[pos++] = 'I'; out_png[pos++] = 'H'; out_png[pos++] = 'D'; out_png[pos++] = 'R';
    o65m_fg_put_be32(out_png + pos, (uint32_t)w); pos += 4u;
    o65m_fg_put_be32(out_png + pos, (uint32_t)h); pos += 4u;
    out_png[pos++] = 8u; /* bit depth */
    out_png[pos++] = 2u; /* RGB */
    out_png[pos++] = 0u; /* compression */
    out_png[pos++] = 0u; /* filter */
    out_png[pos++] = 0u; /* interlace */
    crc = o65m_fg_crc32_update(0xFFFFFFFFu, out_png + idat_type_pos, 17u) ^ 0xFFFFFFFFu;
    o65m_fg_put_be32(out_png + pos, crc); pos += 4u;

    /* 3. IDAT chunk (stored DEFLATE blocks inside zlib stream) */
    idat_len_pos = pos;
    o65m_fg_put_be32(out_png + pos, zlib_size); pos += 4u;
    idat_type_pos = pos;
    out_png[pos++] = 'I'; out_png[pos++] = 'D'; out_png[pos++] = 'A'; out_png[pos++] = 'T';
    /* zlib header: CMF=0x78, FLG=0x01 (no dict, FCHECK valid: 0x7801 % 31 == 0) */
    out_png[pos++] = 0x78u;
    out_png[pos++] = 0x01u;

    while (raw_rem > 0u) {
        uint32_t blk = raw_rem > 65535u ? 65535u : raw_rem;
        uint8_t bfinal = (raw_rem <= 65535u) ? 1u : 0u;
        uint16_t len16 = (uint16_t)blk;
        uint16_t nlen16 = (uint16_t)(~len16);
        uint32_t k;

        out_png[pos++] = bfinal;
        out_png[pos++] = (uint8_t)(len16 & 0xFFu);
        out_png[pos++] = (uint8_t)((len16 >> 8) & 0xFFu);
        out_png[pos++] = (uint8_t)(nlen16 & 0xFFu);
        out_png[pos++] = (uint8_t)((nlen16 >> 8) & 0xFFu);

        for (k = 0u; k < blk; k++) {
            uint8_t byte_val;
            if (cur_x == 0u) {
                byte_val = 0u; /* PNG filter type 0 (None) */
            } else {
                uint32_t px_idx = (cur_x - 1u) / 3u;
                uint32_t ch = (cur_x - 1u) % 3u;
                const uint8_t *px = bgra + (cur_y * (uint32_t)w + px_idx) * 4u;
                /* BGRA -> RGB */
                byte_val = (ch == 0u) ? px[2] : ((ch == 1u) ? px[1] : px[0]);
            }
            out_png[pos++] = byte_val;
            adler_s1 += (uint32_t)byte_val;
            if (adler_s1 >= 65521u) adler_s1 -= 65521u;
            adler_s2 += adler_s1;
            if (adler_s2 >= 65521u) adler_s2 -= 65521u;

            cur_x++;
            if (cur_x >= row_bytes) {
                cur_x = 0u;
                cur_y++;
            }
        }
        raw_rem -= blk;
    }

    o65m_fg_put_be32(out_png + pos, (adler_s2 << 16) | adler_s1); pos += 4u;
    crc = o65m_fg_crc32_update(0xFFFFFFFFu, out_png + idat_type_pos, 4u + zlib_size) ^ 0xFFFFFFFFu;
    o65m_fg_put_be32(out_png + pos, crc); pos += 4u;
    (void)idat_len_pos;

    /* 4. IEND chunk */
    o65m_fg_put_be32(out_png + pos, 0u); pos += 4u;
    idat_type_pos = pos;
    out_png[pos++] = 'I'; out_png[pos++] = 'E'; out_png[pos++] = 'N'; out_png[pos++] = 'D';
    crc = o65m_fg_crc32_update(0xFFFFFFFFu, out_png + idat_type_pos, 4u) ^ 0xFFFFFFFFu;
    o65m_fg_put_be32(out_png + pos, crc); pos += 4u;

    return pos;
}

#endif /* O65M_FG_IMPLEMENTATION */

#ifdef __cplusplus
}
#endif

#endif /* O65M_FROSTED_GLASS_H */
