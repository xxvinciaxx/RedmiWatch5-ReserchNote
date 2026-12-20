/*
 * breath_h4.c — HyperOS 4 Style Guided Breathing Native Module for o65m.
 *
 * Stage 1 (Safe / Desktop-native):
 *   - Registers Managed UI entry (accessible in Canopus Manager)
 *   - Registers Watch Launcher desktop icon via CANOPUS_SVC_LAUNCHER (pages=NULL)
 *   - Uses Canopus ABI 2 periodic timer + haptics for real-time breathing pacing
 *   - Keeps stock com.xiaomi.miwear.breath code intact while replacing assets/UI
 */

#include "canopus_module_entry.h"
#include "canopus_ui.h"
#include "../../h4_health_ui.h"
#include "canopus_target_config.h"
#include "breath_engine.h"
#define O65M_MVG_CLIENT_ONLY 1
#include "../../motion-vg-o65m/o65m_motion_vg.h"

#define BREATH_H4_MODULE_ID      "breath_h4"
#define BREATH_H4_MODULE_VERSION "1.2.1"

#define PATH_RES_LAUNCH "/data/canopus/m.breath_h4/breath_launcher.bin"
#define PATH_RES_HERO   "S:/data/canopus/m.breath_h4/breath_hero.bin"

#define EV_START        2001u
#define EV_STOP         2002u
#define EV_CYCLE_DUR    2003u
#define EV_CYCLE_PRESET 2004u
#define EV_TOGGLE_HAPT  2005u
#define EV_BACK_SETUP   2006u
#define EV_START_LIQUID 2007u

/* HyperOS 4 Breathing Palette */
#define H4_RGB_TEAL    0x2CE6D2u
#define H4_RGB_SKY     0x52B6FFu
#define H4_RGB_MINT    0x32D583u
#define H4_RGB_MUTED   0x98A2B3u
#define H4_RGB_SURFACE 0x12222Cu

static struct breath_engine        s_eng;
static struct canopus_ui_context_v1 *s_ui_ctx = 0;
static uint8_t                     s_page_open = 0u;
static int32_t                     s_timer_id = -1;
static uint64_t                    s_last_tick_ms = 0u;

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

static const char *preset_label(uint8_t idx)
{
    switch (idx) {
    case BREATH_PRESET_DEEP:    return "深呼吸 4-7-8";
    case BREATH_PRESET_BALANCE: return "平衡 5-5";
    case BREATH_PRESET_CALM:
    default:                    return "舒缓 4-4";
    }
}

static const char *phase_title(uint8_t phase)
{
    switch (phase) {
    case BREATH_PHASE_INHALE: return "慢慢吸气";
    case BREATH_PHASE_HOLD:   return "轻柔屏息";
    case BREATH_PHASE_EXHALE: return "缓缓呼气";
    case BREATH_PHASE_DONE:   return "训练完成";
    default:                  return "准备就绪";
    }
}

static uint32_t phase_color(uint8_t phase)
{
    switch (phase) {
    case BREATH_PHASE_INHALE: return H4_RGB_TEAL;
    case BREATH_PHASE_HOLD:   return H4_RGB_SKY;
    case BREATH_PHASE_EXHALE: return H4_RGB_MINT;
    default:                  return H4_RGB_TEAL;
    }
}

static void add_text(const struct canopus_context_v1 *ctx,
                     struct canopus_ui_tree_v1 *tree,
                     uint32_t key, const char *txt,
                     uint32_t style, uint32_t rgb, uint16_t font_px)
{
    struct canopus_ui_text_props_v1 tp;
    tp.struct_size = sizeof(tp);
    tp.text = txt;
    tp.text_len = str_len(txt);
    tp.style = style;
    (void)ctx->ui->text(tree, key, &tp);

    if (rgb != 0u || font_px != 0u) {
        struct canopus_ui_visual_v1 vis = CANOPUS_UI_VISUAL_DEFAULT;
        if (rgb != 0u) {
            vis.flags |= CANOPUS_UI_VISUAL_FLAG_FOREGROUND_RGB;
            vis.foreground_rgb = rgb;
        }
        vis.font_px = font_px;
        (void)ctx->ui->node_set_visual(tree, key, &vis);
    }
}

static void add_status(const struct canopus_context_v1 *ctx,
                       struct canopus_ui_tree_v1 *tree,
                       uint32_t key, const char *label, const char *val)
{
    struct canopus_ui_status_row_props_v1 sp;
    sp.struct_size = sizeof(sp);
    sp.label = label;
    sp.label_len = str_len(label);
    sp.value = val;
    sp.value_len = str_len(val);
    (void)ctx->ui->status_row(tree, key, &sp);
}

static void add_action(const struct canopus_context_v1 *ctx,
                       struct canopus_ui_tree_v1 *tree,
                       uint32_t key, const char *label,
                       const char *detail, uint32_t event_id)
{
    struct canopus_ui_action_row_props_v1 ap;
    ap.struct_size = sizeof(ap);
    ap.label = label;
    ap.label_len = str_len(label);
    ap.detail = detail;
    ap.detail_len = str_len(detail);
    ap.event_id = event_id;
    ap.enabled = 1u;
    (void)ctx->ui->action_row(tree, key, &ap);
}

static void add_button(const struct canopus_context_v1 *ctx,
                       struct canopus_ui_tree_v1 *tree,
                       uint32_t key, const char *label,
                       uint32_t event_id, uint16_t variant)
{
    struct canopus_ui_button_props_v1 bp;
    struct canopus_ui_style_v1 st;
    bp.struct_size = sizeof(bp);
    bp.label = label;
    bp.label_len = str_len(label);
    bp.event_id = event_id;
    bp.enabled = 1u;
    (void)ctx->ui->button(tree, key, &bp);

    st.variant = variant;
    st.text_style = CANOPUS_UI_TEXT_BODY;
    st.foreground = CANOPUS_UI_COLOR_INHERIT;
    st.background = CANOPUS_UI_COLOR_INHERIT;
    st.accent = CANOPUS_UI_COLOR_ACCENT;
    st.border_color = CANOPUS_UI_COLOR_INHERIT;
    st.corner_radius = 18;
    st.border_width = 0;
    st.opacity = 0u;
    st.reserved = 0u;
    (void)ctx->ui->node_set_style(tree, key, &st);
}

static void add_progress(const struct canopus_context_v1 *ctx,
                         struct canopus_ui_tree_v1 *tree,
                         uint32_t key, int32_t val, int32_t max_val,
                         uint32_t rgb)
{
    struct canopus_ui_component_props_v1 cp;
    cp.struct_size = sizeof(cp);
    cp.primary = "";
    cp.primary_len = 0u;
    cp.secondary = "";
    cp.secondary_len = 0u;
    cp.event_id = 0u;
    cp.flags = CANOPUS_UI_NODE_FLAG_VISIBLE;
    cp.value = val;
    cp.minimum = 0;
    cp.maximum = max_val;
    cp.step = 0;
    cp.resource_id = 0u;
    (void)ctx->ui->component(tree, key, CANOPUS_UI_NODE_PROGRESS, &cp);

    if (rgb != 0u) {
        struct canopus_ui_visual_v1 vis = CANOPUS_UI_VISUAL_DEFAULT;
        vis.flags |= CANOPUS_UI_VISUAL_FLAG_FOREGROUND_RGB;
        vis.foreground_rgb = rgb;
        (void)ctx->ui->node_set_visual(tree, key, &vis);
    }
}

static void add_image(const struct canopus_context_v1 *ctx,
                      struct canopus_ui_tree_v1 *tree,
                      uint32_t key, const char *path)
{
    struct canopus_ui_component_props_v1 cp;
    cp.struct_size = sizeof(cp);
    cp.primary = path;
    cp.primary_len = str_len(path);
    cp.secondary = "";
    cp.secondary_len = 0u;
    cp.event_id = 0u;
    cp.flags = CANOPUS_UI_NODE_FLAG_VISIBLE;
    cp.value = 0;
    cp.minimum = 0;
    cp.maximum = 0;
    cp.step = 0;
    cp.resource_id = 1u;
    if (!ctx->ui->node_set_layout) return;
    if (ctx->ui->component(tree, key, CANOPUS_UI_NODE_IMAGE, &cp) == CANOPUS_UI_OK) {
        struct canopus_ui_layout_v1 layout = CANOPUS_UI_LAYOUT_DEFAULT;
        layout.width = layout.height = 64;
        layout.align = CANOPUS_UI_ALIGN_CENTER;
        layout.margin_top = 8;
        (void)ctx->ui->node_set_layout(tree, key, &layout);
    }
}

static void fire_haptic(const struct canopus_context_v1 *ctx, uint32_t preset)
{
    if (!s_eng.haptic_on) return;
    if (ctx != 0 && ctx->haptics != 0 && ctx->haptics->vibrate_preset != 0) {
        (void)ctx->haptics->vibrate_preset(ctx, preset);
    }
}

static void stop_timer(const struct canopus_context_v1 *ctx)
{
    if (s_timer_id >= 0 && ctx != 0 && ctx->time != 0) {
        if (ctx->time->timer_stop != 0) {
            (void)ctx->time->timer_stop(ctx, s_timer_id);
        }
        if (ctx->time->timer_destroy != 0) {
            (void)ctx->time->timer_destroy(ctx, s_timer_id);
        }
    }
    s_timer_id = -1;
}

static int32_t render(const struct canopus_context_v1 *ctx,
                      struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    struct canopus_ui_navigation_page_props_v1 page;
    struct canopus_ui_section_props_v1 sec;
    char buf1[48];
    char buf2[48];
    uint32_t pos;

    if (ctx == 0 || ctx->ui == 0 || ui == 0) return CANOPUS_UI_ERR_ARGUMENT;
    if (ctx->ui->tree_begin(ui, &tree) != CANOPUS_UI_OK) return CANOPUS_UI_ERR_STATE;

    page.struct_size = sizeof(page);
    page.title = "呼吸";
    page.title_len = str_len(page.title);
    (void)ctx->ui->navigation_page(tree, 1u, &page);

    if (s_eng.phase == BREATH_PHASE_IDLE) {
        add_image(ctx, tree, 2u, PATH_RES_HERO);
        add_text(ctx, tree, 3u, "跟随节律 · 放松身心", CANOPUS_UI_TEXT_DESCRIPTION, H4_RGB_TEAL, 0u);

        sec.struct_size = sizeof(sec);
        sec.title = "训练设置";
        sec.title_len = str_len(sec.title);
        (void)ctx->ui->section(tree, 10u, &sec);
        h4_card(ctx, tree, 10u, 0x111E22u);

        pos = 0u;
        pos = append_u32(buf1, pos, sizeof(buf1), breath_duration_minutes(s_eng.duration_idx));
        (void)append_str(buf1, pos, sizeof(buf1), " 分钟");
        add_action(ctx, tree, 11u, "训练时长", buf1, EV_CYCLE_DUR);
        add_action(ctx, tree, 12u, "呼吸节律", preset_label(s_eng.preset_idx), EV_CYCLE_PRESET);
        add_action(ctx, tree, 13u, "震动引导", s_eng.haptic_on ? "开启" : "关闭", EV_TOGGLE_HAPT);
        (void)ctx->ui->end(tree);

        add_button(ctx, tree, 20u, "开始呼吸", EV_START, CANOPUS_UI_VARIANT_FILLED);
        add_button(ctx, tree, 21u,
                   o65m_mvg_has_h4_viz(o65m_mvg_discover_api(ctx))
                       ? "液态呼吸光环 (60fps)"
                       : "液态光环 (需升级 VelaMotion)",
                   EV_START_LIQUID, CANOPUS_UI_VARIANT_TONAL);
    } else if (s_eng.phase == BREATH_PHASE_DONE) {
        add_image(ctx, tree, 2u, PATH_RES_HERO);
        add_text(ctx, tree, 3u, "呼吸引导已完成", CANOPUS_UI_TEXT_TITLE, H4_RGB_MINT, 0u);

        sec.struct_size = sizeof(sec);
        sec.title = "本次摘要";
        sec.title_len = str_len(sec.title);
        (void)ctx->ui->section(tree, 30u, &sec);
        h4_card(ctx, tree, 30u, 0x111E22u);

        pos = 0u;
        pos = append_u32(buf1, pos, sizeof(buf1), breath_duration_minutes(s_eng.duration_idx));
        (void)append_str(buf1, pos, sizeof(buf1), " 分钟");
        add_status(ctx, tree, 31u, "完成时长", buf1);

        pos = 0u;
        pos = append_u32(buf2, pos, sizeof(buf2), (uint32_t)s_eng.cycles_completed);
        (void)append_str(buf2, pos, sizeof(buf2), " 次循环");
        add_status(ctx, tree, 32u, "完整呼吸", buf2);
        add_status(ctx, tree, 33u, "使用节律", preset_label(s_eng.preset_idx));
        (void)ctx->ui->end(tree);

        add_button(ctx, tree, 34u, "再练一次", EV_START, CANOPUS_UI_VARIANT_FILLED);
        add_button(ctx, tree, 35u, "返回设置", EV_BACK_SETUP, CANOPUS_UI_VARIANT_TONAL);
    } else {
        uint32_t rem_s = breath_engine_remaining_sec(&s_eng);
        uint32_t ph_s  = breath_engine_phase_remaining_sec(&s_eng);
        uint32_t col   = phase_color(s_eng.phase);

        sec.struct_size = sizeof(sec);
        sec.title = "";
        sec.title_len = 0u;
        (void)ctx->ui->section(tree, 39u, &sec);
        h4_card(ctx, tree, 39u, s_eng.phase == BREATH_PHASE_HOLD ? 0x122338u :
                              s_eng.phase == BREATH_PHASE_EXHALE ? 0x10291Fu : 0x0B292Cu);
        add_image(ctx, tree, 2u, PATH_RES_HERO);
        add_text(ctx, tree, 40u, phase_title(s_eng.phase), CANOPUS_UI_TEXT_TITLE, col, 0u);

        pos = 0u;
        pos = append_str(buf1, pos, sizeof(buf1), "还剩 ");
        pos = append_u32(buf1, pos, sizeof(buf1), ph_s);
        (void)append_str(buf1, pos, sizeof(buf1), " 秒");
        add_text(ctx, tree, 41u, buf1, CANOPUS_UI_TEXT_BODY, H4_RGB_MUTED, 0u);

        add_progress(ctx, tree, 42u, (int32_t)h4_breath_fill(s_eng.phase_permille), 1000, col);
        (void)ctx->ui->end(tree);

        sec.struct_size = sizeof(sec);
        sec.title = "训练进度";
        sec.title_len = str_len(sec.title);
        (void)ctx->ui->section(tree, 43u, &sec);
        h4_card(ctx, tree, 43u, 0x111E22u);

        pos = 0u;
        pos = append_u2(buf2, pos, sizeof(buf2), rem_s / 60u);
        pos = append_str(buf2, pos, sizeof(buf2), ":");
        (void)append_u2(buf2, pos, sizeof(buf2), rem_s % 60u);
        add_status(ctx, tree, 44u, "剩余时间", buf2);

        pos = 0u;
        pos = append_u32(buf1, pos, sizeof(buf1), (uint32_t)s_eng.cycles_completed);
        (void)append_str(buf1, pos, sizeof(buf1), " 次");
        add_status(ctx, tree, 45u, "已完成呼吸", buf1);

        add_progress(ctx, tree, 46u, (int32_t)s_eng.session_permille, 1000, H4_RGB_TEAL);
        (void)ctx->ui->end(tree);

        add_button(ctx, tree, 47u, "结束训练", EV_STOP, CANOPUS_UI_VARIANT_DESTRUCTIVE);
    }

    (void)ctx->ui->end(tree);
    return ctx->ui->tree_commit(tree);
}

static void on_ui_refresh(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)user_data;
    if (s_page_open && s_ui_ctx != 0) {
        (void)render(ctx, s_ui_ctx);
    }
}

static void on_timer_tick(const struct canopus_context_v1 *ctx,
                          int32_t timer_id, void *user_data)
{
    uint32_t dt_ms = 200u;
    uint32_t trans;

    (void)timer_id;
    (void)user_data;

    if (!s_page_open) {
        stop_timer(ctx);
        return;
    }

    if (ctx != 0 && ctx->time != 0 && ctx->time->monotonic_ms != 0) {
        uint64_t now = ctx->time->monotonic_ms(ctx);
        if (s_last_tick_ms > 0u && now > s_last_tick_ms) {
            uint64_t diff = now - s_last_tick_ms;
            dt_ms = (diff > 5000u) ? 5000u : (uint32_t)diff;
        }
        s_last_tick_ms = now;
    }

    trans = breath_engine_step(&s_eng, dt_ms);
    if ((trans & BREATH_TRANS_DONE) != 0u) {
        fire_haptic(ctx, CANOPUS_HAPTIC_DOUBLE_CLICK);
        stop_timer(ctx);
    } else if ((trans & BREATH_TRANS_INHALE) != 0u) {
        fire_haptic(ctx, CANOPUS_HAPTIC_CLICK);
    } else if ((trans & (BREATH_TRANS_HOLD | BREATH_TRANS_EXHALE)) != 0u) {
        fire_haptic(ctx, CANOPUS_HAPTIC_TICK);
    }

    if (ctx != 0 && ctx->ui != 0 && ctx->ui->post != 0) {
        (void)ctx->ui->post(ctx, on_ui_refresh, 0);
    } else if (s_ui_ctx != 0) {
        (void)render(ctx, s_ui_ctx);
    }
}

static void start_session(const struct canopus_context_v1 *ctx)
{
    stop_timer(ctx);
    (void)breath_engine_start(&s_eng);
    fire_haptic(ctx, CANOPUS_HAPTIC_CLICK);

    if (ctx != 0 && ctx->time != 0 && ctx->time->monotonic_ms != 0) {
        s_last_tick_ms = ctx->time->monotonic_ms(ctx);
    } else {
        s_last_tick_ms = 0u;
    }

    if (ctx != 0 && ctx->time != 0 && ctx->time->timer_create != 0 &&
        ctx->time->timer_start != 0) {
        int32_t tid = ctx->time->timer_create(ctx, 200u, 1, on_timer_tick, 0);
        if (tid >= 0) {
            s_timer_id = tid;
            (void)ctx->time->timer_start(ctx, tid);
        }
    }
}

static int32_t on_open(const struct canopus_context_v1 *ctx,
                       struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    s_ui_ctx = ui;
    s_page_open = 1u;
    return render(ctx, ui);
}

static int32_t on_event(const struct canopus_context_v1 *ctx,
                        struct canopus_ui_context_v1 *ui,
                        const struct canopus_ui_event_v1 *event,
                        void *user_data)
{
    (void)user_data;
    s_ui_ctx = ui;
    if (event->type != CANOPUS_UI_EVENT_ACTIVATE) {
        return CANOPUS_UI_OK;
    }

    switch (event->event_id) {
    case EV_CYCLE_DUR:
        s_eng.duration_idx = (uint8_t)((s_eng.duration_idx + 1u) % 4u);
        fire_haptic(ctx, CANOPUS_HAPTIC_TICK);
        return render(ctx, ui);
    case EV_CYCLE_PRESET: {
        const o65m_mvg_api_v1_t *mvg = o65m_mvg_discover_api(ctx);
        s_eng.preset_idx = (uint8_t)((s_eng.preset_idx + 1u) % BREATH_PRESET_COUNT);
        fire_haptic(ctx, CANOPUS_HAPTIC_TICK);
        if (mvg && mvg->show_pill) (void)mvg->show_pill(preset_label(s_eng.preset_idx), 1400u);
        return render(ctx, ui);
    }
    case EV_TOGGLE_HAPT:
        s_eng.haptic_on = s_eng.haptic_on ? 0u : 1u;
        fire_haptic(ctx, CANOPUS_HAPTIC_TICK);
        return render(ctx, ui);
    case EV_START:
        start_session(ctx);
        return render(ctx, ui);
    case EV_START_LIQUID: {
        const o65m_mvg_api_v1_t *mvg = o65m_mvg_discover_api(ctx);
        struct breath_preset_spec spec = breath_preset_spec_get(s_eng.preset_idx);
        if (o65m_mvg_has_h4_viz(mvg)) {
            fire_haptic(ctx, CANOPUS_HAPTIC_CLICK);
            (void)mvg->show_breath_viz(spec.inhale_ms, spec.hold_ms, spec.exhale_ms,
                                       breath_duration_minutes(s_eng.duration_idx) * 60u);
            return CANOPUS_UI_OK;
        }
        if (mvg && mvg->show_pill) {
            (void)mvg->show_pill("请先在商店更新 VelaMotion", 2200u);
        }
        start_session(ctx);
        return render(ctx, ui);
    }
    case EV_STOP:
    case EV_BACK_SETUP:
        stop_timer(ctx);
        breath_engine_stop(&s_eng);
        fire_haptic(ctx, CANOPUS_HAPTIC_TICK);
        return render(ctx, ui);
    default:
        return CANOPUS_UI_OK;
    }
}

static int32_t on_back(const struct canopus_context_v1 *ctx,
                       struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    if (s_eng.phase != BREATH_PHASE_IDLE) {
        stop_timer(ctx);
        breath_engine_stop(&s_eng);
        (void)render(ctx, ui);
        return 0; /* Consume back to return to setup screen first */
    }
    return 1;
}

static void on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)user_data;
    s_page_open = 0u;
    s_ui_ctx = 0;
    stop_timer(ctx);
    breath_engine_stop(&s_eng);
}

static const struct canopus_ui_entry_v1 s_ui_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "呼吸 H4",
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
    "呼吸 H4",
    PATH_RES_LAUNCH,
    0,
    0u,
};

static int32_t mod_prepare(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    breath_engine_init(&s_eng);
    return 0;
}

static int32_t mod_activate(const struct canopus_context_v1 *ctx)
{
    int32_t rc;
    if (ctx == 0 || ctx->ui == 0) return -1;
    breath_engine_init(&s_eng);
    rc = ctx->ui->set_entry(ctx, &s_ui_entry);
    if (rc == 0 && canopus_services_has(ctx, CANOPUS_SVC_LAUNCHER, 1) &&
        ctx->launcher != 0 && ctx->launcher->register_app != 0) {
        (void)ctx->launcher->register_app(ctx, &s_launcher_entry);
    }
    return rc;
}

static int32_t mod_deactivate(const struct canopus_context_v1 *ctx)
{
    s_page_open = 0u;
    s_ui_ctx = 0;
    stop_timer(ctx);
    breath_engine_stop(&s_eng);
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
    BREATH_H4_MODULE_ID,
    BREATH_H4_MODULE_VERSION,
    "o65m-breath-h4",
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
