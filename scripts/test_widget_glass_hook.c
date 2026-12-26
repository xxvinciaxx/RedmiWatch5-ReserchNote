/*
 * Host C unit test for core_fg_is_widget_card_path & fg_apply_rounded_corner_mask
 * in canopus/modules/o65m-core-o65m/core_frosted_glass.inc.c.
 *
 * Build & run:
 *   gcc -std=c11 -Wall -Wextra -Werror scripts/test_widget_glass_hook.c -o /tmp/test_widget_glass_hook && /tmp/test_widget_glass_hook
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Minimal Canopus ABI stubs so core_frosted_glass.inc.c compiles verbatim on host */
#define CANOPUS_FS_READ   0x01u
#define CANOPUS_FS_WRITE  0x02u
#define CANOPUS_FS_CREATE 0x04u
#define CANOPUS_FS_TRUNC  0x20u

struct canopus_ui_context_v1;
struct canopus_context_v1;

struct stub_fs_ops {
    int32_t (*open)(const struct canopus_context_v1 *ctx, const char *path, uint32_t flags);
    int32_t (*read)(const struct canopus_context_v1 *ctx, int32_t fd, void *buf, uint32_t len);
    int32_t (*write)(const struct canopus_context_v1 *ctx, int32_t fd, const void *buf, uint32_t len);
    int32_t (*close)(const struct canopus_context_v1 *ctx, int32_t fd);
    int32_t (*remove)(const struct canopus_context_v1 *ctx, const char *path);
};

struct stub_time_ops {
    uint64_t (*monotonic_ms)(const struct canopus_context_v1 *ctx);
};

struct canopus_context_v1 {
    const struct stub_fs_ops   *fs;
    const struct stub_time_ops *time;
};

#define O65M_FG_IMPLEMENTATION
#include "../canopus/modules/o65m-core-o65m/o65m_frosted_glass.h"
#include "../canopus/modules/o65m-core-o65m/core_frosted_glass.inc.c"

static void test_positive_all_11_families(void)
{
    static const char *const k_positive_paths[] = {
        /* 1. Activities widget (ui20 / 12.bin cards) */
        "S:/resource/app/activities/widget/ui20_bg.bin",
        "S:/resource/app/activities/widget/card_12.bin",
        "S:/resource/app/activities/widget/ui20/12.bin",
        "S:/resource/app/activities/widget/ui20_rtl.bin",
        "S:/resource/app/activities/widget/ui20_ltr.bin",
        /* 2. Heartrate */
        "S:/resource/app/heartrate/heartrate_widget.bin",
        "S:/resource/app/heartrate/heartrate_widget_rtl.bin",
        "S:/resource/app/heartrate/heartrate_widget_ltr.bin",
        /* 3. Sleep */
        "S:/resource/app/sleep/widget12_bg.bin",
        "S:/resource/app/sleep/widget12_bg_rtl.bin",
        "S:/resource/app/sleep/widget12_bg_ltr.bin",
        /* 4. Oxygen */
        "S:/resource/app/oxygen/oxygen_widget.bin",
        "S:/resource/app/oxygen/oxygen_widget_bg_rtl.bin",
        /* 5. Pressure */
        "S:/resource/app/pressure/pressure_widget_chartbg.bin",
        "S:/resource/app/pressure/pressure_widget_emojibg.bin",
        "S:/resource/app/pressure/pressure_widget_chartbg_rtl.bin",
        /* 6. Breath */
        "S:/resource/app/breath/abdominal_widgetbg.bin",
        "S:/resource/app/breath/box_widgetbg.bin",
        "S:/resource/app/breath/buzz_widgetbg.bin",
        "S:/resource/app/breath/yogo_widgetbg.bin",
        "S:/resource/app/breath/abdominal_widgetbg_rtl.bin",
        /* 7. Media */
        "S:/resource/app/media/widget12_light_bg_01.bin",
        "S:/resource/app/media/widget12_light_bg_rtl.bin",
        "S:/resource/app/media/widget12_light_bg_ltr.bin",
        /* 8. Sport Record */
        "S:/resource/app/sport_record/widgets/sprd_widget_bg.bin",
        "S:/resource/app/sport_record/widgets/sprd_record_bg.bin",
        "S:/resource/app/sport_record/widgets/sprd_widget_bg_rtl.bin",
        /* 9. Calendar */
        "S:/resource/app/calendar/cal_widget_bg.bin",
        "S:/resource/app/calendar/no_cal_widget_bg.bin",
        "S:/resource/app/calendar/cal_widget_bg_rtl.bin",
        /* 10. Timer */
        "S:/resource/app/timer/widget_bg.bin",
        "S:/resource/app/timer/widget_bg_rtl.bin",
        "S:/resource/app/timer/widget_bg_ltr.bin",
        /* 11. Payments & Phone */
        "S:/resource/app/alipay/widget_bg.bin",
        "S:/resource/app/alipay/widget_rtl.bin",
        "S:/resource/app/wxpay/widget_bg.bin",
        "S:/resource/app/wxpay/widget_ltr.bin",
        "S:/resource/app/phone/icon/widget_bg.bin",
        "S:/resource/app/phone/icon/widget_bg_rtl.bin",
    };
    const size_t n = sizeof(k_positive_paths) / sizeof(k_positive_paths[0]);

    g_fg.widget_glass_enabled = 1u;
    for (size_t i = 0; i < n; i++) {
        assert(core_fg_is_widget_card_path(k_positive_paths[i]) == 1);
        assert(fg_match_virtual_path(k_positive_paths[i]) == FG_VAR_WIDGET);
    }
    printf("  [PASS] positive matches across all 11 families + LTR/RTL (%zu paths)\n", n);
}

static void test_negative_paths(void)
{
    static const char *const k_negative_paths[] = {
        NULL,
        "",
        "S:/resource/app/launcher/launcher.bin",
        "launcher.bin",
        "S:/resource/app/weather/widget/wf1_clear.bin",
        "S:/resource/app/activities/widget/icon_only.bin",
        "S:/resource/app/common/bg/list_bg.bin",
        "S:/resource/app/settings/settings_bg.bin",
        "S:/resource/app/calendar/icon.bin",
        "S:/resource/app/phone/icon/call_btn.bin",
    };
    const size_t n = sizeof(k_negative_paths) / sizeof(k_negative_paths[0]);

    g_fg.widget_glass_enabled = 1u;
    for (size_t i = 0; i < n; i++) {
        assert(core_fg_is_widget_card_path(k_negative_paths[i]) == 0);
        assert(fg_match_virtual_path(k_negative_paths[i]) != FG_VAR_WIDGET);
    }
    printf("  [PASS] negative non-widget paths (%zu cases)\n", n);
}

static void test_toggle_on_off(void)
{
    const char *sample = "S:/resource/app/sleep/widget12_bg.bin";

    g_fg.widget_glass_enabled = 0u;
    assert(core_fg_is_widget_card_path(sample) == 0);
    assert(fg_match_virtual_path(sample) == FG_VAR_NONE);

    g_fg.widget_glass_enabled = 1u;
    assert(core_fg_is_widget_card_path(sample) == 1);
    assert(fg_match_virtual_path(sample) == FG_VAR_WIDGET);

    /* Toggle back off */
    fg_set_widget_glass_enabled(NULL, 0u);
    assert(g_fg.widget_glass_enabled == 0u);
    assert(core_fg_is_widget_card_path(sample) == 0);

    fg_set_widget_glass_enabled(NULL, 1u);
    assert(g_fg.widget_glass_enabled == 1u);
    assert(core_fg_is_widget_card_path(sample) == 1);

    printf("  [PASS] toggle on/off behavior\n");
}

static void test_rounded_corner_mask(void)
{
    static uint8_t buf[32u * 32u * 4u];
    memset(buf, 0x80, sizeof(buf));
    for (uint32_t i = 0; i < 32u * 32u; i++) {
        buf[i * 4u + 3u] = 0xFFu;
    }

    fg_apply_rounded_corner_mask(buf, 32u, 32u, 8u);

    /* Extreme outer corners must be transparent (alpha = 0) */
    assert(buf[(0u * 32u + 0u) * 4u + 3u] == 0u);
    assert(buf[(0u * 32u + 31u) * 4u + 3u] == 0u);
    assert(buf[(31u * 32u + 0u) * 4u + 3u] == 0u);
    assert(buf[(31u * 32u + 31u) * 4u + 3u] == 0u);

    /* Center pixel must remain untouched */
    assert(buf[(16u * 32u + 16u) * 4u + 0u] == 0x80u);
    assert(buf[(16u * 32u + 16u) * 4u + 3u] == 0xFFu);

    /* Mid-edge top/left pixel must receive subtle 1px translucent rim highlight */
    assert(buf[(0u * 32u + 16u) * 4u + 0u] > 0x80u);
    assert(buf[(0u * 32u + 16u) * 4u + 3u] == 0xFFu);

    printf("  [PASS] OS4 rounded-corner mask + 1px rim highlight\n");
}

int main(void)
{
    (void)fg_open_preview;
    (void)fg_subsys_activate;
    (void)fg_subsys_deactivate;
    (void)fg_subsys_tick;
    fg_zero(&g_fg, (uint32_t)sizeof(g_fg));
    printf("test_widget_glass_hook:\n");
    test_positive_all_11_families();
    test_negative_paths();
    test_toggle_on_off();
    test_rounded_corner_mask();
    printf("test_widget_glass_hook: ALL PASSED\n");
    return 0;
}
