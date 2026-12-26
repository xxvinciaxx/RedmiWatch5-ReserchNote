/*
 * ui_boost.c (v2.4) — Selectable 200 / 250 / 333.3 / 500 MHz Zero-Idle-Drain Daemon
 * targeting REDMI Watch 5 eSIM (o65m, FW 3.110.078) built-in `iwasm` (WAMR).
 *
 * Verified hardware DVFS staging on o65m (3.110.078):
 *   - 200 MHz (650 mV, stock, eSIM-safe):
 *       xr_dvfs_qos rmv uib
 *   - 250 MHz (700 mV, native cpufreq_qos tier, eSIM-safe):
 *       xr_dvfs_qos rmv uib
 *       xr_dvfs_qos add uib 250000 500000
 *   - 333.3 MHz (750 mV, non-standard PLL step — bypasses cpufreq, disable eSIM):
 *       xr_dvfs_qos rmv uib
 *       xr_dvfs_qos add uib 500000 500000
 *       echo 394000000 > /proc/dvfs/clk_ap_main
 *   - 500 MHz (800 mV, default, native cpufreq_qos tier, eSIM-safe):
 *       xr_dvfs_qos rmv uib
 *       xr_dvfs_qos add uib 500000 500000
 *
 * Configuration (`/data/cpu_freq_mode`, default if absent: "500 dynamic"):
 *   - Tier:   "200" | "250" | "333" | "500"
 *   - Policy: "dynamic" (1.8 s wake pre-boost on eSIM-safe 250/500 tiers +
 *                        >=10 FPS UI motion boost; 1.8 s idle -> 200 MHz)
 *             "always"  (hold selected tier while screen ON, screen OFF -> 200 MHz)
 *
 * IPC with Canopus `cpu_freq` module (v1.2.0):
 *   - `/tmp/cpu_freq_reload`: written on user tier/policy change (RAM tmpfs).
 *   - `/tmp/cpu_freq_wake`:   written on first LVGL tick after screen wake (RAM tmpfs).
 *   - `/tmp/uib_state`:       live daemon status read by UI.
 *   - `/data/no_uiboost`:     kill-switch to immediately restore 200 MHz & exit.
 *
 * Build:
 *   /opt/homebrew/opt/llvm/bin/clang --target=wasm32 -Os -nostdlib -fno-builtin \
 *     -Wl,--no-entry -Wl,--export=main -Wl,--allow-undefined \
 *     -o ui_boost.wasm ui_boost.c
 */

#include <stdint.h>
#include <stddef.h>

/* Verified WAMR NativeSymbol imports on o65m FW 3.110.078 */
extern int open(const char *path, int oflag, void *mode_ptr);          /* ($i*)i */
extern int read(int fd, void *buf, uint32_t count);                    /* (i*i)i */
extern int write(int fd, const void *buf, uint32_t count);             /* (i*i)i */
extern int close(int fd);                                              /* (i)i */
extern int unlink(const char *pathname);                               /* ($)i */
extern int dup(int oldfd);                                             /* (i)i */
extern int dup2(int oldfd, int newfd);                                 /* (ii)i */
extern int posix_spawn(int *pid, const char *path, void *file_actions,
                       void *attrp, char *const argv[], char *const envp[]); /* (*$**$$)i */
extern int waitpid(int pid, int *status, int options);                 /* (i*i)i */
extern int poll(void *fds, uint32_t nfds, int timeout_ms);             /* (*ii)i @ 0x607CF1C9 */
extern int usleep(uint32_t usec);                                      /* (i)i */
extern unsigned int sleep(unsigned int seconds);                       /* (i)i */

#define O_RDONLY    0x0001
#define O_WRONLY    0x0002
#define O_CREAT     0x0004
#define O_TRUNC     0x0020
#define O_NONBLOCK  0x0040
#define O_CLOEXEC   0x0400

/* Verified against o65m FW 3.110.078 NuttX poll() @ 0x60b7624c (stride = 0x18) */
struct nuttx_pollfd {
    int32_t  fd;       /* +0x00 */
    uint32_t events;   /* +0x04: NUTTX_POLLIN = 0x01 */
    uint32_t revents;  /* +0x08: POLLERR = 0x08 */
    uint32_t arg;      /* +0x0c: kernel sem ptr */
    uint32_t cb;       /* +0x10: kernel poll_default_cb */
    uint32_t priv;     /* +0x14: driver priv */
};
_Static_assert(sizeof(struct nuttx_pollfd) == 24, "NuttX pollfd must be 24 bytes");

#define NUTTX_POLLIN 0x01u

struct screen_ev_s {
    uint64_t timestamp;
    uint32_t val;      /* != 0: screen ON, 0: screen OFF */
    uint32_t pad;
};

#define KILL_PATH    "/data/no_uiboost"
#define CFG_PATH     "/data/cpu_freq_mode"
#define RELOAD_PATH  "/tmp/cpu_freq_reload"
#define WAKE_PATH    "/tmp/cpu_freq_wake"
#define STATE_PATH   "/tmp/uib_state"
#define SCREEN_DEV   "/dev/uorb/screen_status0"

enum {
    TIER_200 = 200u,
    TIER_250 = 250u,
    TIER_333 = 333u,
    TIER_500 = 500u,
};

enum {
    POLICY_DYNAMIC = 0u,
    POLICY_ALWAYS  = 1u,
};

static size_t c_strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

static int write_all(int fd, const char *buf, int len) {
    int off = 0;
    while (off < len) {
        int w = write(fd, buf + off, (uint32_t)(len - off));
        if (w <= 0) return -1;
        off += w;
    }
    return off;
}

static int file_exists(const char *path) {
    int fd = open(path, O_RDONLY, NULL);
    if (fd >= 0) {
        close(fd);
        return 1;
    }
    return 0;
}

static int read_small_file(const char *path, char *buf, int cap) {
    int fd = open(path, O_RDONLY, NULL);
    if (fd < 0) return -1;
    int total = 0;
    while (total < cap - 1) {
        int n = read(fd, buf + total, (uint32_t)(cap - 1 - total));
        if (n <= 0) break;
        total += n;
    }
    close(fd);
    buf[total] = '\0';
    return total;
}

static int str_contains(const char *buf, int len, const char *key) {
    int klen = (int)c_strlen(key);
    if (klen <= 0 || len < klen) return 0;
    for (int i = 0; i + klen <= len; i++) {
        int ok = 1;
        for (int j = 0; j < klen; j++) {
            if (buf[i + j] != key[j]) {
                ok = 0;
                break;
            }
        }
        if (ok) return 1;
    }
    return 0;
}

static int parse_first_u32(const char *buf, int len, uint32_t *out) {
    int i = 0;
    while (i < len && (buf[i] < '0' || buf[i] > '9')) i++;
    if (i >= len) return 0;
    uint32_t v = 0;
    while (i < len && buf[i] >= '0' && buf[i] <= '9') {
        v = v * 10u + (uint32_t)(buf[i] - '0');
        i++;
    }
    *out = v;
    return 1;
}

static int append_str(char *dst, int pos, int cap, const char *src) {
    for (int i = 0; src[i] && pos + 1 < cap; i++) {
        dst[pos++] = src[i];
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static int append_u32(char *dst, int pos, int cap, uint32_t val) {
    char digits[12];
    int n = 0;
    do {
        digits[n++] = (char)('0' + (val % 10u));
        val /= 10u;
    } while (val != 0u);
    while (n > 0 && pos + 1 < cap) {
        dst[pos++] = digits[--n];
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static void publish_state(uint32_t active_mhz, uint32_t cfg_mhz, uint32_t policy) {
    char buf[96];
    int pos = 0;
    int mode = 0644;
    pos = append_str(buf, pos, (int)sizeof(buf), "active=");
    pos = append_u32(buf, pos, (int)sizeof(buf), active_mhz);
    pos = append_str(buf, pos, (int)sizeof(buf), " cfg=");
    pos = append_u32(buf, pos, (int)sizeof(buf), cfg_mhz);
    pos = append_str(buf, pos, (int)sizeof(buf),
                     policy == POLICY_ALWAYS ? " policy=always\n" : " policy=dynamic\n");
    int fd = open(STATE_PATH, O_WRONLY | O_CREAT | O_TRUNC, &mode);
    if (fd >= 0) {
        write_all(fd, buf, pos);
        close(fd);
    }
}

static void run_nsh_script(const char *script) {
    const char *in_path = "/tmp/uib_in.sh";
    int mode = 0644;

    unlink(in_path);
    int in_w = open(in_path, O_WRONLY | O_CREAT | O_TRUNC, &mode);
    if (in_w < 0) {
        return;
    }
    write_all(in_w, script, (int)c_strlen(script));
    close(in_w);

    int saved_in = dup(0);
    int saved_out = dup(1);
    int saved_err = dup(2);

    int in_r = open(in_path, O_RDONLY, NULL);
    int null_fd = open("/dev/null", O_WRONLY, NULL);
    if (in_r >= 0) {
        dup2(in_r, 0);
        close(in_r);
    }
    if (null_fd >= 0) {
        dup2(null_fd, 1);
        dup2(null_fd, 2);
        close(null_fd);
    }

    int pid = -1;
    int rc = posix_spawn(&pid, "/bin/sh", NULL, NULL, NULL, NULL);

    if (saved_in >= 0) {
        dup2(saved_in, 0);
        close(saved_in);
    }
    if (saved_out >= 0) {
        dup2(saved_out, 1);
        close(saved_out);
    }
    if (saved_err >= 0) {
        dup2(saved_err, 2);
        close(saved_err);
    }

    if (rc == 0 && pid > 0) {
        int st = 0;
        waitpid(pid, &st, 0);
    }
    unlink(in_path);
}

static int parse_fb_metric(const char *buf, int len, const char *key, uint32_t *out);

static uint32_t read_ap_main_hz(void) {
    char buf[160];
    int n = read_small_file("/proc/dvfs/clk_ap_main", buf, (int)sizeof(buf));
    if (n <= 0) return 0u;
    uint32_t hz = 0u;
    if (parse_fb_metric(buf, n, "Freq", &hz)) return hz;
    if (parse_first_u32(buf, n, &hz)) return hz;
    return 0u;
}

static void resync_external_500_if_stuck(void) {
    /* If an external 500 MHz voter (e.g. Modem) kept policy->cur == 500000,
     * cpufreq skipped hardware update; resync clk_ap_main back to 500 MHz. */
    uint32_t after_hz = read_ap_main_hz();
    if (after_hz >= 280000000u && after_hz < 450000000u) {
        run_nsh_script(
            "echo 500000000 > /proc/dvfs/clk_ap_main\r\n"
            "exit\r\n"
        );
    }
}

static void apply_tier(uint32_t target_mhz, uint32_t *active_mhz,
                       uint32_t cfg_mhz, uint32_t policy) {
    if (target_mhz == *active_mhz) {
        return;
    }
    uint32_t prev_mhz = *active_mhz;
    /*
     * eSIM / Modem (marconi_modem_rptun_start) holds a 500 MHz / 800 mV
     * cpufreq_qos vote. Writing 394000000 > /proc/dvfs/clk_ap_main bypasses
     * cpufreq, drops shared VCORE to 750 mV, and leaves policy->cur == 500000
     * so __cpufreq_driver_target skips restoring 500 MHz / 800 mV.
     * Avoid touching clk_ap_main whenever an external 500 MHz vote is active.
     */
    if (target_mhz == TIER_333 && prev_mhz != TIER_333) {
        uint32_t cur_hz = read_ap_main_hz();
        if (cur_hz >= 450000000u) {
            target_mhz = TIER_500;
            /* Avoid 10 Hz /bin/sh respawn storm in POLICY_ALWAYS when already at 500 MHz. */
            if (target_mhz == *active_mhz) {
                return;
            }
        }
    }

    if (target_mhz == TIER_500) {
        if (prev_mhz == TIER_333) {
            run_nsh_script(
                "xr_dvfs_qos rmv uib\r\n"
                "xr_dvfs_qos add uib 500000 500000\r\n"
                "echo 500000000 > /proc/dvfs/clk_ap_main\r\n"
                "exit\r\n"
            );
        } else {
            run_nsh_script(
                "xr_dvfs_qos rmv uib\r\n"
                "xr_dvfs_qos add uib 500000 500000\r\n"
                "exit\r\n"
            );
        }
    } else if (target_mhz == TIER_333) {
        run_nsh_script(
            "xr_dvfs_qos rmv uib\r\n"
            "xr_dvfs_qos add uib 500000 500000\r\n"
            "echo 394000000 > /proc/dvfs/clk_ap_main\r\n"
            "exit\r\n"
        );
    } else if (target_mhz == TIER_250) {
        run_nsh_script(
            "xr_dvfs_qos rmv uib\r\n"
            "xr_dvfs_qos add uib 250000 500000\r\n"
            "exit\r\n"
        );
        if (prev_mhz == TIER_333) {
            resync_external_500_if_stuck();
        }
    } else {
        target_mhz = TIER_200;
        run_nsh_script(
            "xr_dvfs_qos rmv uib\r\n"
            "exit\r\n"
        );
        if (prev_mhz == TIER_333) {
            resync_external_500_if_stuck();
        }
    }
    *active_mhz = target_mhz;
    publish_state(*active_mhz, cfg_mhz, policy);
}

static void load_config(uint32_t *cfg_mhz, uint32_t *policy) {
    char buf[96];
    int n = read_small_file(CFG_PATH, buf, (int)sizeof(buf));
    if (n <= 0) {
        *cfg_mhz = TIER_500;
        *policy = POLICY_DYNAMIC;
        return;
    }
    uint32_t v = 0;
    if (parse_first_u32(buf, n, &v)) {
        if (v == TIER_200 || v == TIER_250 || v == TIER_333 || v == TIER_500) {
            *cfg_mhz = v;
        }
    }
    *policy = str_contains(buf, n, "always") ? POLICY_ALWAYS : POLICY_DYNAMIC;
}

static int parse_fb_metric(const char *buf, int len, const char *key, uint32_t *out) {
    int klen = (int)c_strlen(key);
    for (int i = 0; i + klen < len; i++) {
        int match = 1;
        for (int j = 0; j < klen; j++) {
            if (buf[i + j] != key[j]) {
                match = 0;
                break;
            }
        }
        if (!match) continue;
        int pos = i + klen;
        while (pos < len && (buf[pos] == ' ' || buf[pos] == '\t' || buf[pos] == ':')) {
            pos++;
        }
        if (pos < len && buf[pos] >= '0' && buf[pos] <= '9') {
            uint32_t v = 0;
            while (pos < len && buf[pos] >= '0' && buf[pos] <= '9') {
                v = v * 10u + (uint32_t)(buf[pos] - '0');
                pos++;
            }
            *out = v;
            return 1;
        }
    }
    return 0;
}

static int read_fb_stats(uint32_t *pan, uint32_t *sleep_in, uint32_t *sleep_out) {
    char buf[512];
    int total = read_small_file("/proc/fb", buf, (int)sizeof(buf));
    if (total <= 0) return 0;

    if (!parse_fb_metric(buf, total, "pandisplay count", pan)) return 0;
    if (!parse_fb_metric(buf, total, "sleep in count", sleep_in)) return 0;
    if (!parse_fb_metric(buf, total, "sleep out count", sleep_out)) return 0;
    return 1;
}

static int drain_screen_ev(int fd_screen, int *last_on) {
    if (fd_screen < 0) return 0;
    struct screen_ev_s ev;
    int got = 0;
    for (int i = 0; i < 16 && read(fd_screen, &ev, (uint32_t)sizeof(ev)) == (int)sizeof(ev); i++) {
        if (last_on) *last_on = (ev.val != 0u) ? 1 : 0;
        got = 1;
    }
    return got;
}

static int wait_screen_event(int fd_screen, int timeout_ms, int *last_on) {
    if (fd_screen < 0) {
        if (timeout_ms < 0) {
            sleep(1);
        } else {
            usleep((uint32_t)timeout_ms * 1000u);
        }
        return 0;
    }
    struct nuttx_pollfd pfd;
    pfd.fd = fd_screen;
    pfd.events = NUTTX_POLLIN;
    pfd.revents = 0u;
    pfd.arg = 0u;
    pfd.cb = 0u;
    pfd.priv = 0u;
    int rc = poll(&pfd, 1u, timeout_ms);
    if (rc > 0) {
        drain_screen_ev(fd_screen, last_on);
        return 1;
    }
    if (rc < 0) {
        usleep(250000u);
    }
    return 0;
}

int main(void) {
    if (file_exists(KILL_PATH)) {
        return 0;
    }

    uint32_t cfg_mhz = TIER_500;
    uint32_t policy = POLICY_DYNAMIC;
    uint32_t active_mhz = 0u; /* force initial clean restore to 200 MHz */

    int fd_screen = open(SCREEN_DEV, O_RDONLY | O_NONBLOCK | O_CLOEXEC, NULL);
    int screen_ev_on = -1;
    drain_screen_ev(fd_screen, &screen_ev_on);

    load_config(&cfg_mhz, &policy);
    apply_tier(TIER_200, &active_mhz, cfg_mhz, policy);
    unlink(WAKE_PATH);

    uint32_t prev_pan = 0;
    uint32_t pan = 0, sleep_in = 0, sleep_out = 0;
    int have_prev = 0;
    int was_screen_off = 0;
    int consec = 0;
    int idle_ticks = 0;
    int check_ticks = 0;

    for (;;) {
        int reload_now = 0;
        int wake_hint = 0;

        if (file_exists(RELOAD_PATH)) {
            unlink(RELOAD_PATH);
            reload_now = 1;
        }
        if (file_exists(WAKE_PATH)) {
            unlink(WAKE_PATH);
            wake_hint = 1;
        }

        check_ticks++;
        if (check_ticks >= 200) {
            check_ticks = 0;
            if (file_exists(KILL_PATH)) {
                apply_tier(TIER_200, &active_mhz, cfg_mhz, policy);
                unlink(STATE_PATH);
                if (fd_screen >= 0) close(fd_screen);
                return 0;
            }
            reload_now = 1;
        }

        if (reload_now) {
            uint32_t old_mhz = cfg_mhz;
            uint32_t old_pol = policy;
            load_config(&cfg_mhz, &policy);
            if (cfg_mhz != old_mhz || policy != old_pol) {
                publish_state(active_mhz, cfg_mhz, policy);
                if (!was_screen_off) {
                    if (cfg_mhz == TIER_200) {
                        apply_tier(TIER_200, &active_mhz, cfg_mhz, policy);
                    } else {
                        apply_tier(cfg_mhz, &active_mhz, cfg_mhz, policy);
                        idle_ticks = 0;
                    }
                }
            }
        }

        if (!read_fb_stats(&pan, &sleep_in, &sleep_out)) {
            apply_tier(TIER_200, &active_mhz, cfg_mhz, policy);
            sleep(1);
            continue;
        }

        if (sleep_in != sleep_out) {
            /* Screen is OFF: drop to 200 MHz and block indefinitely on native screen_status0
             * via poll(-1) — zero AP wakeups while sleeping, <1 ms wake on screen-on. */
            apply_tier(TIER_200, &active_mhz, cfg_mhz, policy);
            was_screen_off = 1;
            prev_pan = pan;
            have_prev = 1;
            consec = 0;
            idle_ticks = 0;
            drain_screen_ev(fd_screen, &screen_ev_on);
            if (fd_screen >= 0) {
                wait_screen_event(fd_screen, -1, &screen_ev_on);
                check_ticks += 200;
            } else {
                check_ticks += 4;
                sleep(1);
            }
            continue;
        }

        if (was_screen_off || wake_hint) {
            if (was_screen_off) {
                was_screen_off = 0;
                load_config(&cfg_mhz, &policy);
            }
            /*
             * Pre-boost immediately on screen wake ONLY for eSIM-safe native
             * cpufreq_qos tiers (250 / 500 MHz). Skip blind wake pre-boost on
             * non-standard 333 MHz to avoid creating a 1.8 s undervolt race
             * window if the user taps eSIM right after waking the watch.
             */
            if (cfg_mhz == TIER_250 || cfg_mhz == TIER_500) {
                /* Skip redundant /bin/sh xr_dvfs_qos spawn if native cpu_freq v1.3.0
                 * (or Modem) already raised AP frequency to >= target tier on wake. */
                uint32_t cur_hz = read_ap_main_hz();
                uint32_t min_hz = (cfg_mhz == TIER_500) ? 450000000u : 240000000u;
                if (cur_hz < min_hz) {
                    apply_tier(cfg_mhz, &active_mhz, cfg_mhz, policy);
                }
                consec = 0;
                idle_ticks = 0;
            }
        }

        if (cfg_mhz == TIER_200) {
            apply_tier(TIER_200, &active_mhz, cfg_mhz, policy);
            prev_pan = pan;
            have_prev = 1;
            consec = 0;
            idle_ticks = 0;
            wait_screen_event(fd_screen, 1000, &screen_ev_on);
            continue;
        }

        if (policy == POLICY_ALWAYS) {
            apply_tier(cfg_mhz, &active_mhz, cfg_mhz, policy);
            prev_pan = pan;
            have_prev = 1;
            consec = 0;
            idle_ticks = 0;
            wait_screen_event(fd_screen, 1000, &screen_ev_on);
            continue;
        }

        /* POLICY_DYNAMIC: maintain boost on >=10 FPS UI motion, idle 1.8 s -> 200 MHz. */
        if (!have_prev) {
            prev_pan = pan;
            have_prev = 1;
            usleep(50000);
            continue;
        }

        uint32_t delta = pan - prev_pan;
        prev_pan = pan;

        if (active_mhz == TIER_200) {
            if (delta >= 2u || (delta == 1u && consec >= 1)) {
                apply_tier(cfg_mhz, &active_mhz, cfg_mhz, policy);
                consec = 0;
                idle_ticks = 0;
            } else if (delta == 1u) {
                consec++;
            } else {
                consec = 0;
            }
        } else {
            if (delta > 0u) {
                idle_ticks = 0;
            } else {
                idle_ticks++;
                if (idle_ticks >= 36) {
                    apply_tier(TIER_200, &active_mhz, cfg_mhz, policy);
                    consec = 0;
                    idle_ticks = 0;
                }
            }
        }

        usleep(50000);
    }
    return 0;
}
