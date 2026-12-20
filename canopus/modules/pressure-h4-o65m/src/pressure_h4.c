/*
 * pressure_h4.c — HyperOS 4 Style Pressure/Stress Frontend for REDMI Watch 5 eSIM (o65m).
 *
 * Stage 1 (Safe / Desktop-native):
 *   - Registers Managed UI entry (accessible in Canopus Manager)
 *   - Registers Watch Launcher desktop icon via CANOPUS_SVC_LAUNCHER (pages=NULL)
 *   - Reads stock /data/fitness/view/stress/pr_today_detail_v1.algo
 *     and /data/fitness/view/stress/pr_today_distribute_v1.algo
 *   - Displays HyperOS 4 4-tier hero visual (Relax / Mild / Moderate / Severe)
 *   - Zero modification to Sensor Hub stress algorithms
 */

#include "canopus_module_entry.h"
#include "canopus_ui.h"
#include "../../h4_health_ui.h"
#include "canopus_target_config.h"
#include "pressure_parser.h"
#define O65M_MVG_CLIENT_ONLY 1
#include "../../motion-vg-o65m/o65m_motion_vg.h"

#define PRESSURE_H4_MODULE_ID      "pressure_h4"
#define PRESSURE_H4_MODULE_VERSION "1.2.1"

/* Verified NuttX VFS open() flag on o65m (NOT Linux). */
#define NUTTX_O_RDONLY 0x0001

#define PATH_PR_DETAIL  "/data/fitness/view/stress/pr_today_detail_v1.algo"
#define PATH_PR_DIST    "/data/fitness/view/stress/pr_today_distribute_v1.algo"

#define PATH_RES_LAUNCH   "/data/canopus/m.pressure_h4/pressure_launcher.bin"
#define PATH_RES_RELAX    "S:/data/canopus/m.pressure_h4/tier_relax.bin"
#define PATH_RES_MILD     "S:/data/canopus/m.pressure_h4/tier_mild.bin"
#define PATH_RES_MODERATE "S:/data/canopus/m.pressure_h4/tier_moderate.bin"
#define PATH_RES_SEVERE   "S:/data/canopus/m.pressure_h4/tier_severe.bin"
#define PATH_RES_NODATA   "S:/data/canopus/m.pressure_h4/pressure_nodata.bin"

#define EV_REFRESH     2001u
#define EV_LIQUID_CARD 2002u

/* HyperOS 4 4-Tier Stress Palette */
#define H4_RGB_RELAX    0x2ED573u
#define H4_RGB_MILD     0x3A9CFFu
#define H4_RGB_MODERATE 0xFFA502u
#define H4_RGB_SEVERE   0xFF4757u

typedef int (*nuttx_open_fn)(const char *, int, ...);

static uint8_t s_detail_buf[O65M_PRESSURE_DETAIL_SIZE * 4u];
static uint8_t s_dist_buf[O65M_PRESSURE_DIST_SIZE * 16u];
static struct pressure_h4_summary s_pr;

static uint32_t str_len(const char *s)
{
    uint32_t n = 0u;
    if (s == 0) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

static uint32_t append_str(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (cap == 0u || src == 0) return pos;
    while (src[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = src[i++];
    }
    dst[pos] = '\0';
    return pos;
}

static uint32_t append_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
{
    char tmp[12];
    uint32_t n = 0u;
    if (cap == 0u) return pos;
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

static int32_t read_file_raw(const char *path, void *buf, uint32_t cap)
{
    nuttx_open_fn open_fn = (nuttx_open_fn)(uintptr_t)CANOPUS_SUP_NUTTX_OPEN;
    int fd;
    uint32_t total = 0u;
    uint8_t *dst = (uint8_t *)buf;

    if (path == 0 || buf == 0 || cap == 0u) return -1;
    fd = open_fn(path, NUTTX_O_RDONLY, 0);
    if (fd < 0) return -1;

    while (total < cap) {
        int n = canopus_fw_read(fd, dst + total, cap - total);
        if (n <= 0) break;
        total += (uint32_t)n;
    }
    (void)canopus_fw_close(fd);
    return (int32_t)total;
}

static void refresh_pressure_data(void)
{
    int32_t n;

    s_pr.has_detail = 0u;
    s_pr.has_dist = 0u;

    n = read_file_raw(PATH_PR_DETAIL, s_detail_buf, sizeof(s_detail_buf));
    if (n >= (int32_t)O65M_PRESSURE_DETAIL_SIZE) {
        (void)pressure_h4_parse_detail_file(s_detail_buf, (uint32_t)n, &s_pr);
    }

    n = read_file_raw(PATH_PR_DIST, s_dist_buf, sizeof(s_dist_buf));
    if (n >= (int32_t)O65M_PRESSURE_DIST_SIZE) {
        (void)pressure_h4_parse_dist_file(s_dist_buf, (uint32_t)n, &s_pr);
    }
}

static const char *tier_name(uint8_t tier)
{
    switch (tier) {
    case PRESSURE_TIER_RELAX:    return "放松";
    case PRESSURE_TIER_MILD:     return "正常";
    case PRESSURE_TIER_MODERATE: return "中等";
    case PRESSURE_TIER_SEVERE:   return "偏高";
    default:                     return "暂无";
    }
}

static const char *tier_image_path(uint8_t tier)
{
    switch (tier) {
    case PRESSURE_TIER_RELAX:    return PATH_RES_RELAX;
    case PRESSURE_TIER_MILD:     return PATH_RES_MILD;
    case PRESSURE_TIER_MODERATE: return PATH_RES_MODERATE;
    case PRESSURE_TIER_SEVERE:   return PATH_RES_SEVERE;
    default:                     return PATH_RES_NODATA;
    }
}

static uint32_t tier_rgb(uint8_t tier)
{
    switch (tier) {
    case PRESSURE_TIER_RELAX:    return H4_RGB_RELAX;
    case PRESSURE_TIER_MILD:     return H4_RGB_MILD;
    case PRESSURE_TIER_MODERATE: return H4_RGB_MODERATE;
    case PRESSURE_TIER_SEVERE:   return H4_RGB_SEVERE;
    default:                     return H4_RGB_MILD;
    }
}

static int32_t add_status(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_tree_v1 *tree,
                          uint32_t key, const char *label, const char *val)
{
    struct canopus_ui_status_row_props_v1 p = {
        sizeof(p), label, str_len(label), val, str_len(val)
    };
    return ctx->ui->status_row(tree, key, &p);
}

static int32_t add_progress(const struct canopus_context_v1 *ctx,
                            struct canopus_ui_tree_v1 *tree,
                            uint32_t key, int32_t val, int32_t max_val,
                            uint32_t rgb)
{
    struct canopus_ui_component_props_v1 p = {
        sizeof(p), "", 0u, "", 0u, 0u,
        CANOPUS_UI_NODE_FLAG_VISIBLE,
        val, 0, max_val, 0, 0u
    };
    int32_t rc = ctx->ui->component(tree, key, CANOPUS_UI_NODE_PROGRESS, &p);
    if (rc == CANOPUS_UI_OK && ctx->ui->node_set_visual != 0) {
        struct canopus_ui_visual_v1 vis = CANOPUS_UI_VISUAL_DEFAULT;
        vis.flags = CANOPUS_UI_VISUAL_FLAG_FOREGROUND_RGB;
        vis.foreground_rgb = rgb;
        (void)ctx->ui->node_set_visual(tree, key, &vis);
    }
    return rc;
}

static int32_t add_hero_image(const struct canopus_context_v1 *ctx,
                              struct canopus_ui_tree_v1 *tree,
                              uint32_t key, const char *path,
                              int16_t w, int16_t h)
{
    struct canopus_ui_component_props_v1 p = {
        sizeof(p), path, str_len(path), "", 0u, 0u,
        CANOPUS_UI_NODE_FLAG_VISIBLE,
        0, 0, 0, 0, 1u
    };
    struct canopus_ui_layout_v1 lay = CANOPUS_UI_LAYOUT_DEFAULT;
    int32_t rc = ctx->ui->component(tree, key, CANOPUS_UI_NODE_IMAGE, &p);
    lay.width = w;
    lay.height = h;
    lay.align = CANOPUS_UI_ALIGN_CENTER;
    if (rc == CANOPUS_UI_OK && ctx->ui->node_set_layout != 0) {
        rc = ctx->ui->node_set_layout(tree, key, &lay);
    }
    return rc;
}

static void format_pct_cnt(char *buf, uint32_t cap, uint8_t pct, uint16_t cnt)
{
    uint32_t pos = 0u;
    pos = append_u32(buf, pos, cap, (uint32_t)pct);
    pos = append_str(buf, pos, cap, "% (");
    pos = append_u32(buf, pos, cap, (uint32_t)cnt);
    (void)append_str(buf, pos, cap, "次)");
}

static int32_t render(const struct canopus_context_v1 *ctx,
                      struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    int32_t rc;
    char hero_str[32];
    char range_str[32];
    char relax_str[24];
    char mild_str[24];
    char mod_str[24];
    char sev_str[24];

    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK) return rc;

    /* Node 1: Root Navigation Page */
    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "压力", str_len("压力")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }

    if (!s_pr.has_detail) {
        /* Empty state */
        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_section_props_v1 sec = {
                sizeof(sec), "今日压力", str_len("今日压力")
            };
            rc = ctx->ui->section(tree, 2u, &sec);
            if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 2u, 0x112329u);
        }
        if (rc == CANOPUS_UI_OK) {
            rc = add_hero_image(ctx, tree, 3u, PATH_RES_NODATA, 80, 80);
        }
        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_text_props_v1 t = {
                sizeof(t), "暂无压力数据", str_len("暂无压力数据"), CANOPUS_UI_TEXT_TITLE
            };
            rc = ctx->ui->text(tree, 4u, &t);
        }
        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_text_props_v1 t = {
                sizeof(t), "请保持佩戴或开启全天压力监测",
                str_len("请保持佩戴或开启全天压力监测"),
                CANOPUS_UI_TEXT_DESCRIPTION
            };
            rc = ctx->ui->text(tree, 5u, &t);
        }
        if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    } else {
        /* Section 1: 4-Tier Hero Card (Nodes 2..6) */
        uint32_t pos = 0u;
        pos = append_u32(hero_str, pos, sizeof(hero_str), (uint32_t)s_pr.latest);
        pos = append_str(hero_str, pos, sizeof(hero_str), " · ");
        (void)append_str(hero_str, pos, sizeof(hero_str), tier_name(s_pr.tier));

        pos = 0u;
        pos = append_u32(range_str, pos, sizeof(range_str), (uint32_t)s_pr.min_val);
        pos = append_str(range_str, pos, sizeof(range_str), " - ");
        pos = append_u32(range_str, pos, sizeof(range_str), (uint32_t)s_pr.max_val);
        pos = append_str(range_str, pos, sizeof(range_str), " (");
        pos = append_u32(range_str, pos, sizeof(range_str), s_pr.sample_count);
        (void)append_str(range_str, pos, sizeof(range_str), "次)");

        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_section_props_v1 sec = {
                sizeof(sec), "最近一次", str_len("最近一次")
            };
            rc = ctx->ui->section(tree, 2u, &sec);
            if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 2u, 0x112329u);
        }
        if (rc == CANOPUS_UI_OK) {
            rc = add_hero_image(ctx, tree, 3u, tier_image_path(s_pr.tier), 160, 160);
        }
        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_text_props_v1 t = {
                sizeof(t), hero_str, str_len(hero_str), CANOPUS_UI_TEXT_TITLE
            };
            rc = ctx->ui->text(tree, 4u, &t);
            if (rc == CANOPUS_UI_OK && ctx->ui->node_set_visual != 0) {
                struct canopus_ui_visual_v1 vis = CANOPUS_UI_VISUAL_DEFAULT;
                vis.flags = CANOPUS_UI_VISUAL_FLAG_FOREGROUND_RGB;
                vis.foreground_rgb = tier_rgb(s_pr.tier);
                (void)ctx->ui->node_set_visual(tree, 4u, &vis);
            }
        }
        if (rc == CANOPUS_UI_OK) {
            rc = add_progress(ctx, tree, 5u, (int32_t)s_pr.latest, 99, tier_rgb(s_pr.tier));
        }
        if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 6u, "今日范围", range_str);
        if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    }

    /* Section 2: 4-Tier Distribution (Nodes 7..15) */
    if (s_pr.has_dist) {
        format_pct_cnt(relax_str, sizeof(relax_str), s_pr.relax_pct, s_pr.relax_cnt);
        format_pct_cnt(mild_str,  sizeof(mild_str),  s_pr.mild_pct,  s_pr.mild_cnt);
        format_pct_cnt(mod_str,   sizeof(mod_str),   s_pr.moderate_pct, s_pr.moderate_cnt);
        format_pct_cnt(sev_str,   sizeof(sev_str),   s_pr.severe_pct,   s_pr.severe_cnt);

        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_section_props_v1 sec = {
                sizeof(sec), "压力分布", str_len("压力分布")
            };
            rc = ctx->ui->section(tree, 7u, &sec);
            if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 7u, 0x161923u);
        }
        if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 8u,  "放松 1-29", relax_str);
        if (rc == CANOPUS_UI_OK) rc = add_progress(ctx, tree, 9u,  (int32_t)s_pr.relax_pct, 100, H4_RGB_RELAX);
        if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 10u, "正常 30-59", mild_str);
        if (rc == CANOPUS_UI_OK) rc = add_progress(ctx, tree, 11u, (int32_t)s_pr.mild_pct, 100, H4_RGB_MILD);
        if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 12u, "中等 60-79", mod_str);
        if (rc == CANOPUS_UI_OK) rc = add_progress(ctx, tree, 13u, (int32_t)s_pr.moderate_pct, 100, H4_RGB_MODERATE);
        if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 14u, "偏高 80-99", sev_str);
        if (rc == CANOPUS_UI_OK) rc = add_progress(ctx, tree, 15u, (int32_t)s_pr.severe_pct, 100, H4_RGB_SEVERE);
        if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    }

    /* Section 3: Actions (Nodes 16..17) */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "操作", str_len("操作")
        };
        rc = ctx->ui->section(tree, 16u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        int has_viz = o65m_mvg_has_h4_viz(o65m_mvg_discover_api(ctx));
        const char *sub = has_viz ? "VG-Lite 硬件弹簧分布图" : "需在商店更新 VelaMotion >= 0.3";
        struct canopus_ui_action_row_props_v1 viz = {
            sizeof(viz), "液态压力动效卡 (60fps)", str_len("液态压力动效卡 (60fps)"),
            sub, str_len(sub),
            EV_LIQUID_CARD, 1u
        };
        rc = ctx->ui->action_row(tree, 18u, &viz);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), "刷新压力数据", str_len("刷新压力数据"),
            "更新最近记录和今日分布", str_len("更新最近记录和今日分布"),
            EV_REFRESH, 1u
        };
        rc = ctx->ui->action_row(tree, 17u, &act);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree); /* page */
    if (rc == CANOPUS_UI_OK) return ctx->ui->tree_commit(tree);
    ctx->ui->tree_abort(tree);
    return rc;
}

static int32_t on_open(const struct canopus_context_v1 *ctx,
                       struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    refresh_pressure_data();
    return render(ctx, ui);
}

static int32_t on_event(const struct canopus_context_v1 *ctx,
                        struct canopus_ui_context_v1 *ui,
                        const struct canopus_ui_event_v1 *event,
                        void *user_data)
{
    (void)user_data;
    if (event->type == CANOPUS_UI_EVENT_ACTIVATE && event->event_id == EV_LIQUID_CARD) {
        const o65m_mvg_api_v1_t *mvg = o65m_mvg_discover_api(ctx);
        if (o65m_mvg_has_h4_viz(mvg)) {
            uint8_t bars[4];
            uint32_t cols[4];
            char ttl[32];
            uint32_t pos = 0u;
            bars[0] = s_pr.has_dist ? s_pr.relax_pct    : 40u;
            bars[1] = s_pr.has_dist ? s_pr.mild_pct     : 35u;
            bars[2] = s_pr.has_dist ? s_pr.moderate_pct : 18u;
            bars[3] = s_pr.has_dist ? s_pr.severe_pct   : 7u;
            cols[0] = H4_RGB_RELAX;
            cols[1] = H4_RGB_MILD;
            cols[2] = H4_RGB_MODERATE;
            cols[3] = H4_RGB_SEVERE;
            pos = append_str(ttl, pos, sizeof(ttl), "压力 ");
            if (s_pr.has_detail) {
                pos = append_u32(ttl, pos, sizeof(ttl), (uint32_t)s_pr.latest);
                pos = append_str(ttl, pos, sizeof(ttl), " ");
                (void)append_str(ttl, pos, sizeof(ttl), tier_name(s_pr.tier));
            } else {
                (void)append_str(ttl, pos, sizeof(ttl), "演示");
            }
            if (ctx->haptics != 0 && ctx->haptics->vibrate_preset != 0) {
                (void)ctx->haptics->vibrate_preset(ctx, CANOPUS_HAPTIC_CLICK);
            }
            (void)mvg->show_gauge_viz(ttl, s_pr.has_detail ? (uint32_t)s_pr.latest : 42u,
                                      tier_rgb(s_pr.tier), bars, cols);
        } else if (mvg && mvg->show_pill) {
            (void)mvg->show_pill("请先在商店更新 VelaMotion", 2200u);
        }
        return CANOPUS_UI_OK;
    }
    if (event->type == CANOPUS_UI_EVENT_ACTIVATE && event->event_id == EV_REFRESH) {
        const o65m_mvg_api_v1_t *mvg = o65m_mvg_discover_api(ctx);
        if (ctx->haptics != 0 && ctx->haptics->vibrate_preset != 0) {
            (void)ctx->haptics->vibrate_preset(ctx, CANOPUS_HAPTIC_CLICK);
        }
        refresh_pressure_data();
        if (mvg && mvg->show_pill) (void)mvg->show_pill("压力数据已刷新", 1500u);
        return render(ctx, ui);
    }
    return CANOPUS_UI_OK;
}

static int32_t on_back(const struct canopus_context_v1 *ctx,
                       struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)ctx;
    (void)ui;
    (void)user_data;
    return 1;
}

static void on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)ctx;
    (void)user_data;
}

static const struct canopus_ui_entry_v1 s_ui_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "压力 H4",
    on_open,
    on_event,
    on_back,
    on_close,
    0,
    0,
    0,
    0,
};

static const struct canopus_app_entry_v1 s_launcher_entry = {
    sizeof(struct canopus_app_entry_v1),
    "压力 H4",
    PATH_RES_LAUNCH,
    0,
    0u,
};

static int32_t mod_prepare(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    return 0;
}

static int32_t mod_activate(const struct canopus_context_v1 *ctx)
{
    int32_t rc;
    if (ctx == 0 || ctx->ui == 0) return -1;
    rc = ctx->ui->set_entry(ctx, &s_ui_entry);
    if (rc == 0 && canopus_services_has(ctx, CANOPUS_SVC_LAUNCHER, 1) &&
        ctx->launcher != 0 && ctx->launcher->register_app != 0) {
        /* Register desktop Launcher icon (gracefully ignored if BUSY/unsupported). */
        (void)ctx->launcher->register_app(ctx, &s_launcher_entry);
    }
    return rc;
}

static int32_t mod_deactivate(const struct canopus_context_v1 *ctx)
{
    if (ctx != 0 && ctx->ui != 0) {
        (void)ctx->ui->set_entry(ctx, 0);
    }
    return 0;
}

static int32_t mod_stop(const struct canopus_context_v1 *ctx)
{
    return mod_deactivate(ctx);
}

static int32_t mod_query(struct canopus_status_writer_v1 *writer)
{
    (void)writer;
    return 0;
}

static const struct canopus_module_descriptor_v1 s_descriptor = {
    sizeof(struct canopus_module_descriptor_v1),
    CANOPUS_ABI_MAJOR,
    CANOPUS_ABI_MINOR,
    0u,
    PRESSURE_H4_MODULE_ID,
    PRESSURE_H4_MODULE_VERSION,
    "o65m-pressure-h4",
    CANOPUS_TARGET_ID,
    mod_prepare,
    mod_activate,
    mod_deactivate,
    mod_stop,
    mod_query,
    0,
    0,
};

CANOPUS_MODULE_ENTRY(s_descriptor)
