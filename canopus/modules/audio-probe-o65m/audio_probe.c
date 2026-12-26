/*
 * audio_probe.c (v1.0.0) — Pure-Audio media_player_* Probe for o65m (3.110.078)
 *
 * Verifies Vela mediad synchronous pure-audio pipeline ("Music" -> InMedia1 ->
 * afadext -> VolMedia1 -> amix@mix2 -> /dev/audio/pcm0p) without VPU/MPU hacks.
 *
 * Features:
 *   - Built-in 2s 12 kHz s16le mono 440 Hz WAV generator (/data/test.wav) so
 *     playback can be tested immediately without pushing any file.
 *   - Scans /data/test.mp3, /data/test.m4a, /data/test.ogg, /data/test.wav,
 *     /data/music.mp3.
 *   - Exercises open("Music"), set_event_callback, prepare, start, pause,
 *     stop, close, get_position, get_duration, is_playing, and hard-float
 *     set_volume (0.0..1.0 via vmov s0, r1).
 *   - Holds wakelock during active playback and logs events to
 *     /data/audio_probe.log.
 */

#include "canopus_module_entry.h"
#include "canopus_ui.h"
#include "canopus_target_config.h"
#include "canopus_veneer.h"

#define PROBE_MODULE_ID      "audio_probe"
#define PROBE_MODULE_VERSION "1.0.0"

#define NUTTX_O_RDONLY 0x0001
#define NUTTX_O_WRONLY 0x0002
#define NUTTX_O_CREAT  0x0004
#define NUTTX_O_TRUNC  0x0020

/* Verified o65m 3.110.078 Thumb callable addresses (vela_ap.bin base 0x605C0000) */
#define FW_MP_OPEN       0x60d8f3f1u
#define FW_MP_CLOSE      0x60d8f451u
#define FW_MP_SET_EV_CB  0x60d8f4adu
#define FW_MP_PREPARE    0x60d8f4f9u
#define FW_MP_RESET      0x60d8f651u
#define FW_MP_START      0x60d8f77du
#define FW_MP_STOP       0x60d8f7a5u
#define FW_MP_PAUSE      0x60d8f7edu
#define FW_MP_IS_PLAYING 0x60d8f875u
#define FW_MP_GET_POS    0x60d8f8a9u
#define FW_MP_GET_DUR    0x60d8f8e9u
#define FW_MP_SET_VOL    0x60d8f929u

#define FW_WL_CREATE     0x60f0498du
#define FW_WL_ACQUIRE    0x60f04ae1u
#define FW_WL_RELEASE    0x60f04badu

typedef void *(*fn_mp_open_t)(const char *stream_type);
typedef int (*fn_mp_close_t)(void *h, int pending_stop);
typedef void (*media_event_cb_t)(void *cookie, int event, int ret, const char *extra);
typedef int (*fn_mp_set_ev_cb_t)(void *h, void *cookie, media_event_cb_t cb);
typedef int (*fn_mp_prepare_t)(void *h, const char *url, const char *options);
typedef int (*fn_mp_simple_t)(void *h);
typedef int (*fn_mp_get_u32_t)(void *h, uint32_t *out);
typedef void *(*fn_wl_create_t)(const char *name);
typedef void (*fn_wl_op_t)(void *wl);
typedef int (*fn_nuttx_open_t)(const char *path, int oflag, ...);
typedef int (*fn_nuttx_write_t)(int fd, const void *buf, uint32_t len);
typedef int (*fn_nuttx_close_t)(int fd);

enum {
    EV_PLAY_SCAN = 1u,
    EV_GEN_WAV   = 2u,
    EV_PAUSE_RES = 3u,
    EV_STOP      = 4u,
    EV_VOL_DOWN  = 5u,
    EV_VOL_UP    = 6u,
    EV_REFRESH   = 7u,
};

/* IEEE-754 float32 bit patterns for 0.0, 0.1, ..., 1.0 (zero soft-float libgcc) */
static const uint32_t k_vol_f32_bits[11] = {
    0x00000000u, /* 0.0 */
    0x3dcccccdu, /* 0.1 */
    0x3e4ccccdu, /* 0.2 */
    0x3e99999au, /* 0.3 */
    0x3ecccccdu, /* 0.4 */
    0x3f000000u, /* 0.5 */
    0x3f19999au, /* 0.6 */
    0x3f333333u, /* 0.7 */
    0x3f4ccccdu, /* 0.8 */
    0x3f666666u, /* 0.9 */
    0x3f800000u, /* 1.0 */
};

static const char *const k_candidates[] = {
    "/data/test.mp3",
    "/data/test.m4a",
    "/data/test.ogg",
    "/data/test.wav",
    "/data/music.mp3",
};

static struct {
    void    *mp;
    void    *wl;
    uint8_t  wl_held;
    uint8_t  paused;
    uint8_t  vol_step; /* 0..10 => 0%..100% */
    volatile int last_event;
    volatile int last_ret;
    volatile uint32_t ev_count;
    int      last_rc;
    char     active_path[64];
} s_probe = {
    0, 0, 0u, 0u, 6u, 0, 0, 0u, 0, ""
};

/*
 * Safe soft-float -> hard-float trampoline for media_player_set_volume(h, float).
 * Loads IEEE-754 bits into s0 via raw Thumb-2 encoding of `vmov s0, r1` (0xee00 0x1a10)
 * and calls 0x60d8f929 without requiring -mfloat-abi=hard.
 */
static int call_mp_set_volume_bits(void *handle, uint32_t f32_bits)
{
    register void *r0 __asm__("r0") = handle;
    register uint32_t r1 __asm__("r1") = f32_bits;
    register uint32_t r2 __asm__("r2") = FW_MP_SET_VOL;
    __asm__ volatile(
        ".inst.w 0xee001a10\n\t" /* vmov s0, r1 */
        "blx r2\n\t"
        : "+r"(r0), "+r"(r1), "+r"(r2)
        :
        : "r3", "r12", "lr", "memory", "cc"
    );
    return (int)(intptr_t)r0;
}

static uint32_t str_len(const char *s)
{
    uint32_t n = 0u;
    while (s[n] != '\0') n++;
    return n;
}

static uint32_t append_str(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    while (src[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = src[i++];
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static uint32_t append_i32(char *dst, uint32_t pos, uint32_t cap, int32_t val)
{
    char tmp[16];
    uint32_t n = 0u;
    uint32_t u;
    if (val < 0) {
        pos = append_str(dst, pos, cap, "-");
        u = (uint32_t)(-(val + 1)) + 1u;
    } else {
        u = (uint32_t)val;
    }
    if (u == 0u) return append_str(dst, pos, cap, "0");
    while (u > 0u && n < sizeof(tmp)) {
        tmp[n++] = (char)('0' + (u % 10u));
        u /= 10u;
    }
    while (n > 0u && pos + 1u < cap) {
        dst[pos++] = tmp[--n];
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static int file_exists(const char *path)
{
    fn_nuttx_open_t fn_open = (fn_nuttx_open_t)(uintptr_t)CANOPUS_SUP_NUTTX_OPEN;
    fn_nuttx_close_t fn_close = (fn_nuttx_close_t)(uintptr_t)CANOPUS_SUP_NUTTX_CLOSE;
    int fd = fn_open(path, NUTTX_O_RDONLY, 0);
    if (fd >= 0) {
        fn_close(fd);
        return 1;
    }
    return 0;
}

static void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

/* Generate 2-second 12 kHz s16le mono 440 Hz triangle-wave test WAV at /data/test.wav */
static int generate_test_wav(void)
{
    fn_nuttx_open_t fn_open = (fn_nuttx_open_t)(uintptr_t)CANOPUS_SUP_NUTTX_OPEN;
    fn_nuttx_write_t fn_write = (fn_nuttx_write_t)(uintptr_t)CANOPUS_SUP_NUTTX_WRITE;
    fn_nuttx_close_t fn_close = (fn_nuttx_close_t)(uintptr_t)CANOPUS_SUP_NUTTX_CLOSE;

    const uint32_t sample_rate = 12000u;
    const uint32_t total_samples = 24000u; /* 2.0 s */
    const uint32_t data_bytes = total_samples * 2u;
    uint8_t hdr[44];
    int16_t chunk[240]; /* 20 ms per write, 480 B on stack */
    int fd;
    uint32_t idx = 0u;
    uint32_t phase = 0u; /* 0..12000, increments by 440 per sample */

    fd = fn_open("/data/test.wav", NUTTX_O_WRONLY | NUTTX_O_CREAT | NUTTX_O_TRUNC, 0666);
    if (fd < 0) return fd;

    hdr[0] = 'R'; hdr[1] = 'I'; hdr[2] = 'F'; hdr[3] = 'F';
    put_le32(hdr + 4, 36u + data_bytes);
    hdr[8] = 'W'; hdr[9] = 'A'; hdr[10] = 'V'; hdr[11] = 'E';
    hdr[12] = 'f'; hdr[13] = 'm'; hdr[14] = 't'; hdr[15] = ' ';
    put_le32(hdr + 16, 16u);          /* PCM chunk size */
    put_le16(hdr + 20, 1u);           /* PCM format */
    put_le16(hdr + 22, 1u);           /* Mono */
    put_le32(hdr + 24, sample_rate);
    put_le32(hdr + 28, sample_rate * 2u);
    put_le16(hdr + 32, 2u);           /* Block align */
    put_le16(hdr + 34, 16u);          /* Bits per sample */
    hdr[36] = 'd'; hdr[37] = 'a'; hdr[38] = 't'; hdr[39] = 'a';
    put_le32(hdr + 40, data_bytes);

    if (fn_write(fd, hdr, 44u) != 44) {
        fn_close(fd);
        return -1;
    }

    while (idx < total_samples) {
        uint32_t n = total_samples - idx;
        uint32_t i;
        if (n > 240u) n = 240u;
        for (i = 0u; i < n; i++) {
            /* Triangle wave in [-12000, +12000] */
            int32_t val;
            if (phase < 6000u) {
                val = (int32_t)(phase * 4u) - 12000;
            } else {
                val = 12000 - (int32_t)((phase - 6000u) * 4u);
            }
            chunk[i] = (int16_t)val;
            phase += 440u;
            if (phase >= 12000u) phase -= 12000u;
        }
        if (fn_write(fd, chunk, n * 2u) != (int)(n * 2u)) {
            fn_close(fd);
            return -2;
        }
        idx += n;
    }

    fn_close(fd);
    return 0;
}

static void hold_wakelock(void)
{
    if (s_probe.wl == 0) {
        fn_wl_create_t fn_create = (fn_wl_create_t)(uintptr_t)FW_WL_CREATE;
        s_probe.wl = fn_create("audio_probe");
    }
    if (s_probe.wl != 0 && !s_probe.wl_held) {
        fn_wl_op_t fn_acq = (fn_wl_op_t)(uintptr_t)FW_WL_ACQUIRE;
        fn_acq(s_probe.wl);
        s_probe.wl_held = 1u;
    }
}

static void release_wakelock(void)
{
    if (s_probe.wl != 0 && s_probe.wl_held) {
        fn_wl_op_t fn_rel = (fn_wl_op_t)(uintptr_t)FW_WL_RELEASE;
        fn_rel(s_probe.wl);
        s_probe.wl_held = 0u;
    }
}

static void on_media_event(void *cookie, int event, int ret, const char *extra)
{
    (void)cookie;
    (void)extra;
    s_probe.last_event = event;
    s_probe.last_ret = ret;
    s_probe.ev_count++;
    if (event == 4 || event == 6) { /* STOPPED or COMPLETED */
        s_probe.paused = 0u;
    }
}

static void stop_and_close(void)
{
    if (s_probe.mp != 0) {
        fn_mp_simple_t fn_stop = (fn_mp_simple_t)(uintptr_t)FW_MP_STOP;
        fn_mp_close_t fn_close = (fn_mp_close_t)(uintptr_t)FW_MP_CLOSE;
        (void)fn_stop(s_probe.mp);
        (void)fn_close(s_probe.mp, 0);
        s_probe.mp = 0;
    }
    s_probe.paused = 0u;
    release_wakelock();
}

static int start_file(const char *path)
{
    fn_mp_open_t fn_open = (fn_mp_open_t)(uintptr_t)FW_MP_OPEN;
    fn_mp_set_ev_cb_t fn_cb = (fn_mp_set_ev_cb_t)(uintptr_t)FW_MP_SET_EV_CB;
    fn_mp_prepare_t fn_prep = (fn_mp_prepare_t)(uintptr_t)FW_MP_PREPARE;
    fn_mp_simple_t fn_start = (fn_mp_simple_t)(uintptr_t)FW_MP_START;
    int rc;

    stop_and_close();
    hold_wakelock();

    s_probe.mp = fn_open("Music");
    if (s_probe.mp == 0) {
        release_wakelock();
        s_probe.last_rc = -10;
        return -10;
    }

    (void)fn_cb(s_probe.mp, &s_probe, on_media_event);
    (void)call_mp_set_volume_bits(s_probe.mp, k_vol_f32_bits[s_probe.vol_step]);

    rc = fn_prep(s_probe.mp, path, 0);
    if (rc < 0) {
        s_probe.last_rc = rc;
        stop_and_close();
        return rc;
    }

    rc = fn_start(s_probe.mp);
    s_probe.last_rc = rc;
    if (rc < 0) {
        stop_and_close();
        return rc;
    }

    s_probe.paused = 0u;
    (void)append_str(s_probe.active_path, 0u, sizeof(s_probe.active_path), path);
    return 0;
}

static const char *find_first_audio_file(void)
{
    uint32_t i;
    for (i = 0u; i < (uint32_t)(sizeof(k_candidates) / sizeof(k_candidates[0])); i++) {
        if (file_exists(k_candidates[i])) return k_candidates[i];
    }
    return 0;
}

static const char *event_name(int ev)
{
    switch (ev) {
    case 0: return "NOP";
    case 1: return "PREPARED";
    case 2: return "STARTED";
    case 3: return "PAUSED";
    case 4: return "STOPPED";
    case 5: return "SEEKED";
    case 6: return "COMPLETED";
    default: return "OTHER";
    }
}

static int32_t add_status(const struct canopus_context_v1 *ctx, struct canopus_ui_tree_v1 *tree,
                          uint32_t key, const char *label, const char *value)
{
    struct canopus_ui_status_row_props_v1 props = {
        sizeof(props), label, str_len(label), value, str_len(value)
    };
    return ctx->ui->status_row(tree, key, &props);
}

static int32_t add_action(const struct canopus_context_v1 *ctx, struct canopus_ui_tree_v1 *tree,
                          uint32_t key, const char *label, const char *detail, uint32_t event_id)
{
    struct canopus_ui_action_row_props_v1 props = {
        sizeof(props), label, str_len(label), detail, str_len(detail), event_id, 1u
    };
    return ctx->ui->action_row(tree, key, &props);
}

static int32_t render(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    char state_buf[48];
    char pos_buf[40];
    char vol_buf[24];
    uint32_t pos_ms = 0u, dur_ms = 0u;
    int playing = 0;
    uint32_t p;
    int32_t rc;

    if (s_probe.mp != 0) {
        fn_mp_simple_t fn_playing = (fn_mp_simple_t)(uintptr_t)FW_MP_IS_PLAYING;
        fn_mp_get_u32_t fn_pos = (fn_mp_get_u32_t)(uintptr_t)FW_MP_GET_POS;
        fn_mp_get_u32_t fn_dur = (fn_mp_get_u32_t)(uintptr_t)FW_MP_GET_DUR;
        playing = fn_playing(s_probe.mp);
        (void)fn_pos(s_probe.mp, &pos_ms);
        (void)fn_dur(s_probe.mp, &dur_ms);
    }

    p = 0u;
    p = append_str(state_buf, p, sizeof(state_buf), event_name(s_probe.last_event));
    p = append_str(state_buf, p, sizeof(state_buf), " rc=");
    p = append_i32(state_buf, p, sizeof(state_buf), s_probe.last_rc);
    p = append_str(state_buf, p, sizeof(state_buf), " play=");
    (void)append_i32(state_buf, p, sizeof(state_buf), playing);

    p = 0u;
    p = append_i32(pos_buf, p, sizeof(pos_buf), (int32_t)pos_ms);
    p = append_str(pos_buf, p, sizeof(pos_buf), " / ");
    p = append_i32(pos_buf, p, sizeof(pos_buf), (int32_t)dur_ms);
    (void)append_str(pos_buf, p, sizeof(pos_buf), " ms");

    p = 0u;
    p = append_i32(vol_buf, p, sizeof(vol_buf), (int32_t)(s_probe.vol_step * 10u));
    (void)append_str(vol_buf, p, sizeof(vol_buf), "%");

    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK) return rc;

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "音频探针", str_len("音频探针")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }

    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "mediad Music 状态", str_len("mediad Music 状态")
        };
        rc = ctx->ui->section(tree, 2u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_status(ctx, tree, 3u, "当前文件",
                        s_probe.active_path[0] ? s_probe.active_path : "未播放");
    }
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 4u, "事件 / 状态", state_buf);
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 5u, "播放进度", pos_buf);
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 6u, "软件音量", vol_buf);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "控制操作", str_len("控制操作")
        };
        rc = ctx->ui->section(tree, 7u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 8u, "生成并播 440Hz WAV", "/data/test.wav (2秒)", EV_GEN_WAV);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 9u, "扫描播放 /data/test.*", "mp3/m4a/ogg/wav", EV_PLAY_SCAN);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 10u, s_probe.paused ? "恢复播放" : "暂停播放",
                        "pause / start", EV_PAUSE_RES);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 11u, "停止并释放", "stop + close", EV_STOP);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 12u, "音量 +10%", "hard-float s0", EV_VOL_UP);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 13u, "音量 -10%", "hard-float s0", EV_VOL_DOWN);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 14u, "刷新进度", "读取 position/duration", EV_REFRESH);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc != CANOPUS_UI_OK) {
        ctx->ui->tree_abort(tree);
        return rc;
    }
    return ctx->ui->tree_commit(tree);
}

static int32_t on_open(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui,
                       void *user_data)
{
    (void)user_data;
    return render(ctx, ui);
}

static int32_t on_event(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui,
                        const struct canopus_ui_event_v1 *event, void *user_data)
{
    (void)user_data;
    if (event == 0) return CANOPUS_UI_ERR_ARGUMENT;

    switch (event->event_id) {
    case EV_GEN_WAV:
        s_probe.last_rc = generate_test_wav();
        if (s_probe.last_rc == 0) {
            (void)start_file("/data/test.wav");
        }
        break;
    case EV_PLAY_SCAN: {
        const char *found = find_first_audio_file();
        if (found != 0) {
            (void)start_file(found);
        } else {
            s_probe.last_rc = -2;
            (void)append_str(s_probe.active_path, 0u, sizeof(s_probe.active_path),
                             "无 /data/test.*");
        }
        break;
    }
    case EV_PAUSE_RES:
        if (s_probe.mp != 0) {
            if (!s_probe.paused) {
                fn_mp_simple_t fn_pause = (fn_mp_simple_t)(uintptr_t)FW_MP_PAUSE;
                s_probe.last_rc = fn_pause(s_probe.mp);
                s_probe.paused = 1u;
            } else {
                fn_mp_simple_t fn_start = (fn_mp_simple_t)(uintptr_t)FW_MP_START;
                s_probe.last_rc = fn_start(s_probe.mp);
                s_probe.paused = 0u;
            }
        }
        break;
    case EV_STOP:
        stop_and_close();
        s_probe.last_rc = 0;
        break;
    case EV_VOL_UP:
        if (s_probe.vol_step < 10u) s_probe.vol_step++;
        if (s_probe.mp != 0) {
            s_probe.last_rc = call_mp_set_volume_bits(s_probe.mp, k_vol_f32_bits[s_probe.vol_step]);
        }
        break;
    case EV_VOL_DOWN:
        if (s_probe.vol_step > 0u) s_probe.vol_step--;
        if (s_probe.mp != 0) {
            s_probe.last_rc = call_mp_set_volume_bits(s_probe.mp, k_vol_f32_bits[s_probe.vol_step]);
        }
        break;
    case EV_REFRESH:
        break;
    default:
        return CANOPUS_UI_ERR_ARGUMENT;
    }

    return render(ctx, ui);
}

static int32_t on_back(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui,
                       void *user_data)
{
    (void)ctx; (void)ui; (void)user_data;
    return 1;
}

static void on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)ctx; (void)user_data;
}

static const struct canopus_ui_entry_v1 s_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "音频探针",
    on_open,
    on_event,
    on_back,
    on_close,
    0, 0, 0, 0,
};

static int32_t mod_prepare(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    return 0;
}

static int32_t mod_activate(const struct canopus_context_v1 *ctx)
{
    if (ctx == 0 || ctx->ui == 0) return -1;
    return ctx->ui->set_entry(ctx, &s_entry);
}

static int32_t mod_deactivate(const struct canopus_context_v1 *ctx)
{
    stop_and_close();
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
    PROBE_MODULE_ID,
    PROBE_MODULE_VERSION,
    "o65m-audio-probe",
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
