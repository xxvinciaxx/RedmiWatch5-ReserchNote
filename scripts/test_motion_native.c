/* Run native math/codec code only. No hardware entry points or firmware. */
#include <assert.h>
#include <math.h>
#include <string.h>
#define O65M_FG_IMPLEMENTATION
#include "motion_backdrop.h"
#include "o65m_motion_vg.h"
#include "vmot_demos.h"

static uint32_t path[O65M_VMOT_SLOT_WORDS];

static void test_vector(void)
{
    uint8_t data[sizeof(s_vmot_star_badge) + 1];
    uint8_t *asset = data + 1;
    const uint32_t len = sizeof(s_vmot_star_badge);
    memcpy(asset, s_vmot_star_badge, len);
    const float ys[] = {6, 8, 13, 18, 14, 10, 8.4f};
    const float ts[] = {-0.1f, 0, 0.25f, 0.5f, 0.75f, 1, 1.1f};
    for (unsigned i = 0; i < sizeof(ts)/sizeof(*ts); i++) {
        float y;
        assert(o65m_vmot_eval_to_vg_path(asset, len, ts[i], path, sizeof(path)) == 132);
        assert(path[0] == VLC_OP_MOVE && path[31] == VLC_OP_CLOSE && path[32] == VLC_OP_END);
        memcpy(&y, path + 2, 4);
        assert(fabsf(y - ys[i]) < 0.001f);
    }
    path[0] = 42;
    for (unsigned n = 0; n < len; n++)
        assert(!o65m_vmot_eval_to_vg_path(asset, n, 0, path, sizeof(path)));
    assert(!o65m_vmot_eval_to_vg_path(asset, len, NAN, path, sizeof(path)));
    assert(!o65m_vmot_eval_to_vg_path(asset, len, .5f, path, 131));
    unsigned offsets[] = {5, 8, 24, 25, 26, 30};
    unsigned invalid[] = {9, 12, VLC_OP_LINE, 42, VLC_OP_END, VLC_OP_CLOSE};
    for (unsigned i = 0; i < 6; ++i) {
        asset[offsets[i]] = invalid[i];
        assert(!o65m_vmot_eval_to_vg_path(asset, len, 0, path, sizeof(path)));
        asset[offsets[i]] = s_vmot_star_badge[offsets[i]];
    }
    assert(!o65m_vg_build_capsule(path, 179, 0, 0, 100, 60, 50));
    assert(path[0] == 42);
    assert(o65m_vg_build_capsule(path, 180, 0, 0, 100, 60, 50) == 180);
    assert(path[44] == VLC_OP_END);
    assert(o65m_vmot_eval_to_vg_path(s_vmot_play_stop, sizeof(s_vmot_play_stop), .5f, path, sizeof(path)) == 132);
    assert(o65m_vmot_eval_to_vg_path(s_vmot_sun_moon, sizeof(s_vmot_sun_moon), 1, path, sizeof(path)) == 160);
}

static void test_glass(void)
{
    enum { W = O65M_FG_DEFAULT_W, H = O65M_FG_DEFAULT_H, STRIDE = MVG_CANVAS_W * 4 + 8 };
    static uint8_t src[W*H*4], dst[STRIDE * MVG_CANVAS_H];
    static uint16_t a[W*H*3], b[W*H*3];
    assert(o65m_fg_frame_fits(2, 2, 12, O65M_FG_LV_CF_ARGB8888, 20));
    assert(!o65m_fg_frame_fits(2, 2, 12, O65M_FG_LV_CF_ARGB8888, 19));
    assert(!o65m_fg_frame_fits(2, 2, 7, O65M_FG_LV_CF_ARGB8888, 20));
    assert(o65m_fg_downsample_to_bgra(src, W, H, 0, 0xff, dst, 1, 1) < 0);
    assert(o65m_fg_downsample_to_bgra(src, W, H, W, O65M_FG_LV_CF_RGB565, dst, 1, 1) < 0);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        src[4*(y*W+x)] = x;
        src[4*(y*W+x)+1] = y;
    }
    assert(mvg_prepare_crop(dst, 2, src) < 0);
    assert(!mvg_prepare_crop(dst, STRIDE, src));
    for (int y = 0; y < MVG_CANVAS_H; ++y) {
        for (int x = 0; x < MVG_CANVAS_W; ++x) {
            uint8_t *p = dst + STRIDE*y + 4*x;
            assert(p[0] == (x + 72) / 4);
            assert(p[1] == ((y + 89)*2+1) * H / (2*MVG_SCREEN_H));
            assert(p[3] == 255);
        }
        assert(dst[STRIDE*(y+1)-1] == 0);
    }
    assert(!o65m_fg_blur_q12_inplace(src, W, H, a, b, NULL));
    assert(src[3] == 255 && src[4*(W-1)] > src[0]);
}

int main(void)
{
    test_vector();
    test_glass();
    for (int preset = 0; preset < 4; ++preset) {
        o65m_spring_t s;
        o65m_spring_init(&s, 0, preset);
        o65m_spring_retarget(&s, 1);
        for (int i = 0; i < 5; ++i) o65m_spring_step(&s, 0.016f);
        float v = s.velocity;
        o65m_spring_retarget(&s, 0);
        assert(v == s.velocity && v > 0);
        for (int i = 0; i < 200 && o65m_spring_step(&s, 0.016f); ++i) {}
        assert(s.value == 0 && s.velocity == 0);
    }
    return 0;
}
