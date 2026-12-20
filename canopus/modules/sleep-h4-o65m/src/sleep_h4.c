/*
 * sleep_h4.c — HyperOS 4 Style Sleep Frontend for REDMI Watch 5 eSIM (o65m).
 *
 * Stage 1 (Safe / Desktop-native):
 *   - Registers Managed UI entry (accessible in Canopus Manager)
 *   - Registers Watch Launcher desktop icon via CANOPUS_SVC_LAUNCHER (pages=NULL)
 *   - Reads stock /data/fitness/view/sleep/view_sleep_v1 + <date>_stage_for_ui
 *   - Optionally reads hrv_engine /data/quickapp/files/com.hrv.o65m/hrv_live.json
 *   - Zero modification to Sensor Hub sleep algorithms
 */

#include "canopus_module_entry.h"
#include "canopus_ui.h"
#include "../../h4_health_ui.h"
#include "canopus_target_config.h"
#include "sleep_parser.h"
#define O65M_MVG_CLIENT_ONLY 1
#include "../../motion-vg-o65m/o65m_motion_vg.h"

#define SLEEP_H4_MODULE_ID      "sleep_h4"
#define SLEEP_H4_MODULE_VERSION "1.2.1"

/* Verified NuttX VFS open() flag on o65m (NOT Linux). */
#define NUTTX_O_RDONLY 0x0001

#define PATH_SLEEP_VIEW "/data/fitness/view/sleep/view_sleep_v1"
#define PATH_HRV_LIVE   "/data/quickapp/files/com.hrv.o65m/hrv_live.json"
#define PATH_RES_LAUNCH "/data/canopus/m.sleep_h4/sleep_launcher.bin"
#define PATH_RES_HERO   "S:/data/canopus/m.sleep_h4/sleep_hero.bin"
#define PATH_RES_NODATA "S:/data/canopus/m.sleep_h4/sleep_nodata.bin"

#define EV_REFRESH     1001u
#define EV_LIQUID_CARD 1002u

/* HyperOS 4 Sleep Palette */
#define H4_RGB_ACCENT 0x7A68FFu
#define H4_RGB_DEEP   0x4A7BFFu
#define H4_RGB_LIGHT  0x46C9F5u
#define H4_RGB_REM    0xB176FFu
#define H4_RGB_HRV    0x32D583u
#define H4_RGB_MUTED  0x98A2B3u

typedef int (*nuttx_open_fn)(const char *, int, ...);

static uint8_t s_view_buf[4096];
static uint8_t s_stage_buf[O65M_SLEEP_STAGE_BLK_SIZE];
static char    s_hrv_buf[512];

static struct sleep_h4_summary s_sleep;
static struct sleep_h4_hrv     s_hrv;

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

static uint32_t append_u2(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
{
    if (pos + 2u < cap) {
        dst[pos++] = (char)('0' + ((val / 10u) % 10u));
        dst[pos++] = (char)('0' + (val % 10u));
        dst[pos] = '\0';
    }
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

static void refresh_sleep_data(void)
{
    int32_t n;

    s_sleep.has_data = 0u;
    s_sleep.has_stages = 0u;
    s_hrv.valid = 0u;

    n = read_file_raw(PATH_SLEEP_VIEW, s_view_buf, sizeof(s_view_buf));
    if (n >= (int32_t)O65M_SLEEP_REC_SIZE) {
        (void)sleep_h4_parse_view_file(s_view_buf, (uint32_t)n, &s_sleep);
    }

    if (s_sleep.has_data && s_sleep.date_yyyymmdd > 0u) {
        char stage_path[80];
        uint32_t pos = 0u;
        pos = append_str(stage_path, pos, sizeof(stage_path), "/data/fitness/view/sleep/");
        pos = append_u32(stage_path, pos, sizeof(stage_path), s_sleep.date_yyyymmdd);
        (void)append_str(stage_path, pos, sizeof(stage_path), "_stage_for_ui");

        n = read_file_raw(stage_path, s_stage_buf, sizeof(s_stage_buf));
        if (n >= (int32_t)O65M_SLEEP_STAGE_BLK_SIZE) {
            (void)sleep_h4_parse_stage_file(s_stage_buf, (uint32_t)n, &s_sleep);
        }
    }

    n = read_file_raw(PATH_HRV_LIVE, s_hrv_buf, sizeof(s_hrv_buf) - 1u);
    if (n > 8) {
        s_hrv_buf[n] = '\0';
        (void)sleep_h4_parse_hrv_json(s_hrv_buf, (uint32_t)n, &s_hrv);
    }
}

static const char *animal_label(uint8_t animal)
{
    switch (animal) {
    case SLEEP_ANIMAL_KOALA:   return "考拉 · 规律深睡";
    case SLEEP_ANIMAL_SHEEP:   return "绵羊 · 节律良好";
    case SLEEP_ANIMAL_PENGUIN: return "企鹅 · 均衡作息";
    case SLEEP_ANIMAL_SHARK:   return "鲨鱼 · 时长偏短";
    case SLEEP_ANIMAL_BEAR:    return "棕熊 · 充沛恢复";
    case SLEEP_ANIMAL_OWL:     return "猫头鹰 · 晚睡型";
    default:                   return "待生成睡眠节律";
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
                            uint32_t accent_rgb)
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
        vis.foreground_rgb = accent_rgb;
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

static void format_hm(char *buf, uint32_t cap, uint32_t total_min)
{
    uint32_t h = total_min / 60u;
    uint32_t m = total_min % 60u;
    uint32_t pos = 0u;
    if (h > 0u) {
        pos = append_u32(buf, pos, cap, h);
        pos = append_str(buf, pos, cap, "小时");
    }
    pos = append_u32(buf, pos, cap, m);
    (void)append_str(buf, pos, cap, "分");
}

static void format_stage_val(char *buf, uint32_t cap, uint32_t mins, uint8_t pct)
{
    uint32_t pos = 0u;
    format_hm(buf, cap, mins);
    pos = str_len(buf);
    pos = append_str(buf, pos, cap, " · ");
    pos = append_u32(buf, pos, cap, (uint32_t)pct);
    (void)append_str(buf, pos, cap, "%");
}

static int32_t render(const struct canopus_context_v1 *ctx,
                      struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    int32_t rc;
    char total_str[32];
    char window_str[32];
    char deep_str[32];
    char light_str[32];
    char rem_str[32];
    char wake_str[24];
    char hrv_str[32];
    char hr_str[24];

    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK) return rc;

    /* Node 1: Root Navigation Page */
    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "睡眠", str_len("睡眠")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }

    if (!s_sleep.has_data) {
        /* Empty state */
        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_section_props_v1 sec = {
                sizeof(sec), "今日睡眠", str_len("今日睡眠")
            };
            rc = ctx->ui->section(tree, 2u, &sec);
            if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 2u, 0x17162Eu);
        }
        if (rc == CANOPUS_UI_OK) {
            rc = add_hero_image(ctx, tree, 3u, PATH_RES_NODATA, 80, 80);
        }
        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_text_props_v1 t = {
                sizeof(t), "暂无睡眠记录", str_len("暂无睡眠记录"), CANOPUS_UI_TEXT_TITLE
            };
            rc = ctx->ui->text(tree, 4u, &t);
        }
        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_text_props_v1 t = {
                sizeof(t), "佩戴手表入睡后将自动读取原生分析结果",
                str_len("佩戴手表入睡后将自动读取原生分析结果"),
                CANOPUS_UI_TEXT_DESCRIPTION
            };
            rc = ctx->ui->text(tree, 5u, &t);
        }
        if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    } else {
        /* Section 1: Hero Sleep Duration & Window (Nodes 2..6) */
        uint32_t pos = 0u;
        uint32_t sh = (s_sleep.start_ts_local % 86400u) / 3600u;
        uint32_t sm = (s_sleep.start_ts_local % 3600u) / 60u;
        uint32_t eh = (s_sleep.end_ts_local % 86400u) / 3600u;
        uint32_t em = (s_sleep.end_ts_local % 3600u) / 60u;

        format_hm(total_str, sizeof(total_str), s_sleep.total_min);
        pos = append_u2(window_str, pos, sizeof(window_str), sh);
        pos = append_str(window_str, pos, sizeof(window_str), ":");
        pos = append_u2(window_str, pos, sizeof(window_str), sm);
        pos = append_str(window_str, pos, sizeof(window_str), " - ");
        pos = append_u2(window_str, pos, sizeof(window_str), eh);
        pos = append_str(window_str, pos, sizeof(window_str), ":");
        (void)append_u2(window_str, pos, sizeof(window_str), em);

        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_section_props_v1 sec = {
                sizeof(sec), "总睡眠时长", str_len("总睡眠时长")
            };
            rc = ctx->ui->section(tree, 2u, &sec);
            if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 2u, 0x17162Eu);
        }
        if (rc == CANOPUS_UI_OK) {
            rc = add_hero_image(ctx, tree, 3u, PATH_RES_HERO, 80, 80);
        }
        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_text_props_v1 t = {
                sizeof(t), total_str, str_len(total_str), CANOPUS_UI_TEXT_TITLE
            };
            rc = ctx->ui->text(tree, 4u, &t);
            if (rc == CANOPUS_UI_OK && ctx->ui->node_set_visual != 0) {
                struct canopus_ui_visual_v1 vis = CANOPUS_UI_VISUAL_DEFAULT;
                vis.flags = CANOPUS_UI_VISUAL_FLAG_FOREGROUND_RGB;
                vis.foreground_rgb = H4_RGB_ACCENT;
                (void)ctx->ui->node_set_visual(tree, 4u, &vis);
            }
        }
        if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 5u, "入睡至醒来", window_str);
        if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 6u, "睡眠画像", animal_label(s_sleep.animal));
        if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

        /* Section 2: Sleep Stages Breakdown (Nodes 7..14) */
        if (s_sleep.has_stages) {
            format_stage_val(deep_str, sizeof(deep_str), s_sleep.deep_min, s_sleep.deep_pct);
            format_stage_val(light_str, sizeof(light_str), s_sleep.light_min, s_sleep.light_pct);
            format_stage_val(rem_str, sizeof(rem_str), s_sleep.rem_min, s_sleep.rem_pct);
            pos = 0u;
            pos = append_u32(wake_str, pos, sizeof(wake_str), s_sleep.wake_count);
            pos = append_str(wake_str, pos, sizeof(wake_str), "次 · ");
            pos = append_u32(wake_str, pos, sizeof(wake_str), s_sleep.awake_min);
            (void)append_str(wake_str, pos, sizeof(wake_str), "分");

            if (rc == CANOPUS_UI_OK) {
                struct canopus_ui_section_props_v1 sec = {
                    sizeof(sec), "睡眠分期", str_len("睡眠分期")
                };
                rc = ctx->ui->section(tree, 7u, &sec);
                if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 7u, 0x161923u);
            }
            if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 8u, "深睡", deep_str);
            if (rc == CANOPUS_UI_OK) rc = add_progress(ctx, tree, 9u, (int32_t)s_sleep.deep_pct, 100, H4_RGB_DEEP);
            if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 10u, "浅睡", light_str);
            if (rc == CANOPUS_UI_OK) rc = add_progress(ctx, tree, 11u, (int32_t)s_sleep.light_pct, 100, H4_RGB_LIGHT);
            if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 12u, "快速眼动", rem_str);
            if (rc == CANOPUS_UI_OK) rc = add_progress(ctx, tree, 13u, (int32_t)s_sleep.rem_pct, 100, H4_RGB_REM);
            if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 14u, "清醒", wake_str);
            if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
        }
    }

    /* Section 3: Optional Sleep HRV (Nodes 15..18) */
    if (s_hrv.valid) {
        uint32_t pos = 0u;
        pos = append_u32(hrv_str, pos, sizeof(hrv_str), s_hrv.rmssd);
        (void)append_str(hrv_str, pos, sizeof(hrv_str), " ms");

        pos = 0u;
        pos = append_u32(hr_str, pos, sizeof(hr_str), s_hrv.hr);
        (void)append_str(hr_str, pos, sizeof(hr_str), " bpm");

        if (rc == CANOPUS_UI_OK) {
            struct canopus_ui_section_props_v1 sec = {
                sizeof(sec), "心率变异性", str_len("心率变异性")
            };
            rc = ctx->ui->section(tree, 15u, &sec);
            if (rc == CANOPUS_UI_OK) h4_card(ctx, tree, 15u, 0x10231Eu);
        }
        if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 16u, "RMSSD", hrv_str);
        if (rc == CANOPUS_UI_OK && s_hrv.sdnn > 0u) {
            pos = append_u32(hrv_str, 0u, sizeof(hrv_str), s_hrv.sdnn);
            (void)append_str(hrv_str, pos, sizeof(hrv_str), " ms");
            rc = add_status(ctx, tree, 21u, "SDNN", hrv_str);
        }
        if (rc == CANOPUS_UI_OK && s_hrv.score > 0u) {
            uint32_t score = s_hrv.score > 100u ? 100u : s_hrv.score;
            pos = append_u32(hrv_str, 0u, sizeof(hrv_str), score);
            (void)append_str(hrv_str, pos, sizeof(hrv_str), " / 100");
            rc = add_status(ctx, tree, 22u, "恢复评分", hrv_str);
            if (rc == CANOPUS_UI_OK) rc = add_progress(ctx, tree, 17u, (int32_t)score,
                              100, H4_RGB_HRV);
        }
        if (rc == CANOPUS_UI_OK && s_hrv.hr > 0u) {
            rc = add_status(ctx, tree, 18u, "静息心率", hr_str);
        }
        if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    }

    /* Section 4: Actions (Nodes 19..20) */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "操作", str_len("操作")
        };
        rc = ctx->ui->section(tree, 19u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        int has_viz = o65m_mvg_has_h4_viz(o65m_mvg_discover_api(ctx));
        const char *sub = has_viz ? "VG-Lite 硬件弹簧分期图" : "需在商店更新 VelaMotion >= 0.3";
        struct canopus_ui_action_row_props_v1 viz = {
            sizeof(viz), "液态睡眠动效卡 (60fps)", str_len("液态睡眠动效卡 (60fps)"),
            sub, str_len(sub),
            EV_LIQUID_CARD, 1u
        };
        rc = ctx->ui->action_row(tree, 23u, &viz);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act = {
            sizeof(act), "刷新睡眠数据", str_len("刷新睡眠数据"),
            "更新睡眠时长和分期", str_len("更新睡眠时长和分期"),
            EV_REFRESH, 1u
        };
        rc = ctx->ui->action_row(tree, 20u, &act);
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
    refresh_sleep_data();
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
            uint32_t hero_pct;
            char ttl[32];
            uint32_t pos = 0u;
            uint32_t wake_pct = 0u;
            if (s_sleep.has_data && s_sleep.total_min > 0u) {
                wake_pct = (s_sleep.awake_min * 100u) / s_sleep.total_min;
                if (wake_pct > 100u) wake_pct = 100u;
            }
            bars[0] = s_sleep.has_stages ? s_sleep.deep_pct  : 28u;
            bars[1] = s_sleep.has_stages ? s_sleep.light_pct : 48u;
            bars[2] = s_sleep.has_stages ? s_sleep.rem_pct   : 20u;
            bars[3] = s_sleep.has_stages ? (uint8_t)wake_pct : 4u;
            cols[0] = H4_RGB_DEEP;
            cols[1] = H4_RGB_LIGHT;
            cols[2] = H4_RGB_REM;
            cols[3] = H4_RGB_HRV;
            if (s_hrv.valid && s_hrv.score > 0u) {
                hero_pct = s_hrv.score > 100u ? 100u : s_hrv.score;
            } else if (s_sleep.has_data) {
                hero_pct = (s_sleep.total_min * 100u) / 480u;
                if (hero_pct > 100u) hero_pct = 100u;
            } else {
                hero_pct = 82u;
            }
            pos = append_str(ttl, pos, sizeof(ttl), "睡眠 ");
            if (s_sleep.has_data) {
                format_hm(ttl + pos, sizeof(ttl) - pos, s_sleep.total_min);
            } else {
                (void)append_str(ttl, pos, sizeof(ttl), "演示");
            }
            if (ctx->haptics != 0 && ctx->haptics->vibrate_preset != 0) {
                (void)ctx->haptics->vibrate_preset(ctx, CANOPUS_HAPTIC_CLICK);
            }
            (void)mvg->show_gauge_viz(ttl, hero_pct, H4_RGB_ACCENT, bars, cols);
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
        refresh_sleep_data();
        if (mvg && mvg->show_pill) (void)mvg->show_pill("睡眠数据已刷新", 1500u);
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
    "睡眠 H4",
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
    "睡眠 H4",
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
    SLEEP_H4_MODULE_ID,
    SLEEP_H4_MODULE_VERSION,
    "o65m-sleep-h4",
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
