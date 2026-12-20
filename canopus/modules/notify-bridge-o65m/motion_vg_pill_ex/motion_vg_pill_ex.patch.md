# `motion-vg-o65m` 接入 `show_pill_ex` 补丁说明

以下改动基于仓库内 `canopus/modules/motion-vg-o65m/motion_vg.c`（v0.4.0）和 `o65m_motion_vg.h`，完全向后兼容现有 `show_pill` 调用方。

## 1. `o65m_motion_vg.h`

将 `o65m_motion_vg_pill_ex.h` 中的 `O65M_MVG_PILL_EV_*`、`o65m_mvg_pill_cb_t`、`o65m_mvg_pill_opts_t` 加入头文件，并在 `o65m_mvg_api_v1_t` 末尾追加 3 个成员：

```c
    /* Added in v0.5.0: interactive Dynamic Pill with tap callback & live update */
    int32_t (*show_pill_ex)(const o65m_mvg_pill_opts_t *opts);
    int32_t (*update_pill_text)(uint32_t pill_id, const char *title, const char *subtitle);
    int32_t (*dismiss_pill)(uint32_t pill_id);
```

## 2. `motion_vg.c` 状态结构扩展

在 `g_mvg` 全局状态结构体中增加：

```c
    uint32_t           pill_id_seq;
    uint32_t           pill_active_id;
    uint8_t            pill_persistent;
    void              *pill_label;
    o65m_mvg_pill_cb_t pill_cb;
    void              *pill_cb_ud;
```

## 3. `motion_vg.c` 交互回调与 3 个新 API 实现

```c
#define MVG_LV_EVENT_CLICKED 7u

static void mvg_pill_format_text(char *dst, uint32_t cap,
                                 const char *title, const char *subtitle)
{
    uint32_t pos = 0u;
    if (!title) title = "通知";
    pos = mvg_append_str(dst, pos, cap, title);
    if (subtitle && subtitle[0] != '\0') {
        pos = mvg_append_str(dst, pos, cap, " · ");
        (void)mvg_append_str(dst, pos, cap, subtitle);
    }
}

static void mvg_pill_on_click(void *lv_event)
{
    o65m_mvg_pill_cb_t cb = g_mvg.pill_cb;
    void *ud = g_mvg.pill_cb_ud;
    uint32_t pid = g_mvg.pill_active_id;
    (void)lv_event;

    /* Clear callback before closing to avoid double delivery */
    g_mvg.pill_cb = 0;
    g_mvg.pill_cb_ud = 0;
    mvg_close_pill();
    if (cb) {
        cb(pid, O65M_MVG_PILL_EV_TAP, ud);
    }
}

static int32_t mvg_api_show_pill_ex(const o65m_mvg_pill_opts_t *opts)
{
    static char s_pill_buf[128];
    uint32_t dur;
    int32_t rc;

    if (!opts || !opts->title) return -1;
    mvg_pill_format_text(s_pill_buf, sizeof(s_pill_buf), opts->title, opts->subtitle);

    /* duration_ms == 0 => persistent Dynamic Island */
    dur = (opts->duration_ms == 0u) ? 0x7FFFFFFFu : opts->duration_ms;
    rc = mvg_api_show_pill(s_pill_buf, dur);
    if (rc != 0) return rc;

    g_mvg.pill_id_seq++;
    if (g_mvg.pill_id_seq == 0u) g_mvg.pill_id_seq = 1u;
    g_mvg.pill_active_id  = g_mvg.pill_id_seq;
    g_mvg.pill_persistent = (opts->duration_ms == 0u) ? 1u : 0u;
    g_mvg.pill_cb         = opts->cb;
    g_mvg.pill_cb_ud      = opts->user_data;

    if (opts->accent_rgb != 0u && g_mvg.pill_box) {
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            g_mvg.pill_box, MVG_STYLE_BG_COLOR, opts->accent_rgb & 0xFFFFFFu, 0u);
    }
    if (g_mvg.pill_box && opts->cb) {
        CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            g_mvg.pill_box, mvg_pill_on_click, MVG_LV_EVENT_CLICKED, 0);
    }
    return (int32_t)g_mvg.pill_active_id;
}

static int32_t mvg_api_update_pill_text(uint32_t pill_id,
                                        const char *title, const char *subtitle)
{
    static char s_upd_buf[128];
    if (pill_id == 0u || pill_id != g_mvg.pill_active_id || !g_mvg.pill_label) {
        return -1;
    }
    mvg_pill_format_text(s_upd_buf, sizeof(s_upd_buf), title, subtitle);
    CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_mvg.pill_label, s_upd_buf);
    return 0;
}

static int32_t mvg_api_dismiss_pill(uint32_t pill_id)
{
    if (pill_id != 0u && pill_id != g_mvg.pill_active_id) return -1;
    g_mvg.pill_cb = 0;
    g_mvg.pill_cb_ud = 0;
    mvg_close_pill();
    return 0;
}
```

并在 `mvg_api_show_pill` 创建 `lbl` 后保存 `g_mvg.pill_label = lbl;`，在 `mvg_pill_tick` 中跳过 `g_mvg.pill_persistent == 1u` 时的倒计时收起，最后将 3 个函数指针注册到 `s_mvg_api_v1` 末尾即可。
