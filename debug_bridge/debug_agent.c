/*
 * debug_agent.c — On-Demand Low-Power Reverse-TCP Native Debug & NSH Agent
 * targeting REDMI Watch 5 eSIM (o65m, FW 3.110.078) built-in `iwasm` (WAMR).
 *
 * Verified against `vela_ap.bin` WAMR NativeSymbol table (0x61A5E000..0x61A66000)
 * and NuttX wrapper disassembly (`open` 0x607cf17c, `posix_spawn` 0x607cf1e8):
 *   1. NuttX open flags: O_RDONLY=0x0001, O_WRONLY=0x0002, O_CREAT=0x0004,
 *      O_APPEND=0x0010, O_TRUNC=0x0020, O_NONBLOCK=0x0040, O_CLOEXEC=0x0400.
 *      Also `open_wrapper` dereferences non-NULL arg3 as `int *mode` (`ldr r2, [r4]`).
 *   2. `posix_spawn_wrapper` passes argv/envp elements untranslated to NuttX, so
 *      we strictly pass `argv=NULL, envp=NULL` to `/bin/sh` and feed the command
 *      via stdin redirected from `/tmp/dbg_in.sh`.
 *   3. Power Architecture (Standby-first + Screen-Off Zero-Wakeup + Backoff):
 *      - By default, boots into Standby (`active=0`) unless `auto_connect` exists:
 *        zero sockets, zero `connect()`, zero `m1_pm_bt` wakelocks.
 *      - While screen is OFF and disconnected (Standby or Active), blocks
 *        indefinitely via NuttX `poll(-1)` on `/dev/uorb/screen_status0`.
 *      - QuickApp `com.dbg.o65m` wakes/sleeps the agent via `debug_cmd.txt`
 *        (`wake` / `sleep` / `quit`) and reads live state from `debug_status.json`.
 *      - While Active & screen ON, reconnects with exponential backoff
 *        (`5s x3 -> 15s -> 30s -> 60s`) and auto-returns to Standby after 5 min
 *        (300s) of unreachable retries.
 *
 * Build:
 *   /opt/homebrew/opt/llvm/bin/clang --target=wasm32 -Os -nostdlib -fno-builtin \
 *     -Wl,--no-entry -Wl,--export=main -Wl,--allow-undefined \
 *     -o debug_agent.wasm debug_agent.c
 */

#include <stdint.h>
#include <stddef.h>

/* Verified WAMR NativeSymbol imports on o65m FW 3.110.078 */
extern int socket(int domain, int type, int protocol);                 /* (iii)i */
extern int connect(int sockfd, const void *addr, uint32_t addrlen);    /* (i*i)i */
extern int send(int sockfd, const void *buf, uint32_t len, int flags); /* (i*ii)i */
extern int recv(int sockfd, void *buf, uint32_t len, int flags);       /* (i*ii)i */
extern int close(int fd);                                              /* (i)i */
extern uint32_t inet_addr(const char *cp);                             /* ($)i */
extern int open(const char *path, int oflag, void *mode_ptr);          /* ($i*)i */
extern int read(int fd, void *buf, uint32_t count);                    /* (i*i)i */
extern int write(int fd, const void *buf, uint32_t count);             /* (i*i)i */
extern int dup(int oldfd);                                             /* (i)i */
extern int dup2(int oldfd, int newfd);                                 /* (ii)i */
extern int posix_spawn(int *pid, const char *path, void *file_actions,
                       void *attrp, char *const argv[], char *const envp[]); /* (*$**$$)i */
extern int waitpid(int pid, int *status, int options);                 /* (i*i)i */
extern int insmod(const char *filename, const char *modname);          /* ($$)i */
extern int dlopen(const char *filename, int flag);                     /* ($i)i */
extern int unlink(const char *pathname);                               /* ($)i */
extern int rename(const char *oldpath, const char *newpath);           /* ($$)i */
extern int mkdir(const char *pathname, int mode);                      /* ($i)i */
extern int poll(void *fds, uint32_t nfds, int timeout_ms);             /* (*ii)i @ 0x607CF1C9 */
extern unsigned int sleep(unsigned int seconds);                       /* (i)i */
extern int64_t time(int64_t *tloc);                                    /* (*)I */

#define AF_INET      2
#define SOCK_STREAM  1
#define O_RDONLY     0x0001
#define O_WRONLY     0x0002
#define O_CREAT      0x0004
#define O_TRUNC      0x0020
#define O_NONBLOCK   0x0040
#define O_CLOEXEC    0x0400
#define RTLD_NOW     2
#define NUTTX_POLLIN 0x01u

#define SCREEN_DEV     "/dev/uorb/screen_status0"
#define DBG_DIR        "/data/quickapp/files/com.dbg.o65m"
#define TARGET_PATH    DBG_DIR "/debug_target.txt"
#define LEGACY_TARGET  "/data/quickapp/files/com.hrv.o65m/debug_target.txt"
#define CMD_PATH       DBG_DIR "/debug_cmd.txt"
#define STATUS_PATH    DBG_DIR "/debug_status.json"
#define AUTO_PATH      DBG_DIR "/auto_connect"

#define UNREACHABLE_AUTO_SLEEP_SEC 300LL

enum {
    CMD_NONE  = 0,
    CMD_WAKE  = 1,
    CMD_SLEEP = 2,
    CMD_QUIT  = 3,
};

struct sockaddr_in_nuttx {
    uint16_t sin_family;
    uint16_t sin_port;
    uint32_t sin_addr;
    uint8_t  sin_zero[8];
};

/* Verified against o65m FW 3.110.078 NuttX poll() @ 0x60b7624c (stride = 0x18) */
struct nuttx_pollfd {
    int32_t  fd;
    uint32_t events;
    uint32_t revents;
    uint32_t arg;
    uint32_t cb;
    uint32_t priv;
};
_Static_assert(sizeof(struct nuttx_pollfd) == 24, "NuttX pollfd must be 24 bytes");

struct screen_ev_s {
    uint64_t timestamp;
    uint32_t val;      /* != 0: screen ON, 0: screen OFF */
    uint32_t pad;
};

static uint16_t htons_u16(uint16_t x) {
    return (uint16_t)((x >> 8) | (x << 8));
}

static size_t c_strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

static int c_strncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i] || a[i] == 0) return (unsigned char)a[i] - (unsigned char)b[i];
    }
    return 0;
}

static int c_atoi(const char *s) {
    int v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        s++;
    }
    return v;
}

static int file_exists(const char *path) {
    int fd = open(path, O_RDONLY, NULL);
    if (fd >= 0) {
        close(fd);
        return 1;
    }
    return 0;
}

static void send_str(int fd, const char *s) {
    send(fd, s, (uint32_t)c_strlen(s), 0);
}

static int format_int(char *out, int v) {
    int idx = 0;
    unsigned int uv;
    if (v < 0) {
        out[idx++] = '-';
        uv = (unsigned int)(-v);
    } else {
        uv = (unsigned int)v;
    }
    char rev[12];
    int r = 0;
    if (uv == 0) {
        rev[r++] = '0';
    } else {
        while (uv > 0) {
            rev[r++] = (char)('0' + (uv % 10));
            uv /= 10;
        }
    }
    while (r > 0) out[idx++] = rev[--r];
    out[idx] = '\0';
    return idx;
}

static void send_int(int fd, int v) {
    char buf[16];
    int n = format_int(buf, v);
    send(fd, buf, (uint32_t)n, 0);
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

static void append_str(char *dst, int *pos, int max_sz, const char *s) {
    while (*s && *pos + 1 < max_sz) {
        dst[(*pos)++] = *s++;
    }
    dst[*pos] = '\0';
}

static void publish_status(const char *state, const char *host, int port, unsigned int fails) {
    char buf[192];
    int pos = 0;
    char num[16];
    int auto_en = file_exists(AUTO_PATH);

    append_str(buf, &pos, (int)sizeof(buf), "{\"state\":\"");
    append_str(buf, &pos, (int)sizeof(buf), state);
    append_str(buf, &pos, (int)sizeof(buf), "\",\"target\":\"");
    append_str(buf, &pos, (int)sizeof(buf), host);
    append_str(buf, &pos, (int)sizeof(buf), ":");
    format_int(num, port);
    append_str(buf, &pos, (int)sizeof(buf), num);
    append_str(buf, &pos, (int)sizeof(buf), "\",\"fails\":");
    format_int(num, (int)fails);
    append_str(buf, &pos, (int)sizeof(buf), num);
    append_str(buf, &pos, (int)sizeof(buf), ",\"auto\":");
    append_str(buf, &pos, (int)sizeof(buf), auto_en ? "1" : "0");
    append_str(buf, &pos, (int)sizeof(buf), "}\n");

    int mode = 0644;
    int fd = open(STATUS_PATH, O_WRONLY | O_CREAT | O_TRUNC, &mode);
    if (fd >= 0) {
        write_all(fd, buf, pos);
        close(fd);
    }
}

static void handle_exec(int sock, const char *cmdline) {
    const char *in_path = "/tmp/dbg_in.sh";
    const char *out_path = "/tmp/dbg_out.txt";
    int mode = 0644;

    unlink(in_path);
    unlink(out_path);

    int in_w = open(in_path, O_WRONLY | O_CREAT | O_TRUNC, &mode);
    if (in_w < 0) {
        send_str(sock, "ERR: cannot create /tmp/dbg_in.sh\n---END---\n");
        return;
    }
    write_all(in_w, cmdline, (int)c_strlen(cmdline));
    write_all(in_w, "\r\nexit\r\n", 8);
    close(in_w);

    int saved_in = dup(0);
    int saved_out = dup(1);
    int saved_err = dup(2);

    int in_r = open(in_path, O_RDONLY, NULL);
    int cap_fd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC, &mode);
    if (in_r >= 0) {
        dup2(in_r, 0);
        close(in_r);
    }
    if (cap_fd >= 0) {
        dup2(cap_fd, 1);
        dup2(cap_fd, 2);
        close(cap_fd);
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
    } else {
        send_str(sock, "ERR: posix_spawn(/bin/sh) rc=");
        send_int(sock, rc);
        send_str(sock, "\n");
    }

    int rfd = open(out_path, O_RDONLY, NULL);
    if (rfd >= 0) {
        char buf[512];
        int n;
        while ((n = read(rfd, buf, sizeof(buf))) > 0) {
            send(sock, buf, (uint32_t)n, 0);
        }
        close(rfd);
    }
    send_str(sock, "\n---END---\n");
}

static void handle_read_file(int sock, const char *path) {
    int fd = open(path, O_RDONLY, NULL);
    if (fd < 0) {
        send_str(sock, "ERR: open failed\n---END---\n");
        return;
    }
    char buf[512];
    int n;
    while ((n = read(fd, buf, sizeof(buf))) > 0) {
        send(sock, buf, (uint32_t)n, 0);
    }
    close(fd);
    send_str(sock, "\n---END---\n");
}

static void handle_write_file(int sock, char *args) {
    char *sp = args;
    while (*sp && *sp != ' ') sp++;
    if (*sp != ' ') {
        send_str(sock, "ERR: usage: write <path> <text>\n---END---\n");
        return;
    }
    *sp = '\0';
    const char *text = sp + 1;
    int mode = 0644;
    unlink(args);
    int fd = open(args, O_WRONLY | O_CREAT | O_TRUNC, &mode);
    if (fd < 0) {
        send_str(sock, "ERR: open failed for write\n---END---\n");
        return;
    }
    int n = write_all(fd, text, (int)c_strlen(text));
    write_all(fd, "\n", 1);
    close(fd);
    if (n >= 0) {
        send_str(sock, "OK: wrote ");
        send_int(sock, n + 1);
        send_str(sock, " bytes\n---END---\n");
    } else {
        send_str(sock, "ERR: write failed\n---END---\n");
    }
}

static void handle_insmod(int sock, char *args) {
    char *sp = args;
    while (*sp && *sp != ' ') sp++;
    if (*sp != ' ') {
        send_str(sock, "ERR: usage: insmod <path> <modname>\n---END---\n");
        return;
    }
    *sp = '\0';
    const char *modname = sp + 1;
    int rc = insmod(args, modname);
    if (rc == 0) {
        send_str(sock, "OK: insmod succeeded\n---END---\n");
    } else {
        send_str(sock, "ERR: insmod failed rc=");
        send_int(sock, rc);
        send_str(sock, "\n---END---\n");
    }
}

static void handle_dlopen(int sock, const char *path) {
    int h = dlopen(path, RTLD_NOW);
    if (h != 0) {
        send_str(sock, "OK: dlopen loaded\n---END---\n");
    } else {
        send_str(sock, "ERR: dlopen returned NULL\n---END---\n");
    }
}

static void handle_rm(int sock, const char *path) {
    int rc = unlink(path);
    if (rc == 0) {
        send_str(sock, "OK: removed\n---END---\n");
    } else {
        send_str(sock, "ERR: unlink failed rc=");
        send_int(sock, rc);
        send_str(sock, "\n---END---\n");
    }
}

static void handle_mv(int sock, char *args) {
    char *sp = args;
    while (*sp && *sp != ' ') sp++;
    if (*sp != ' ') {
        send_str(sock, "ERR: usage: mv <old> <new>\n---END---\n");
        return;
    }
    *sp = '\0';
    int rc = rename(args, sp + 1);
    if (rc == 0) {
        send_str(sock, "OK: renamed\n---END---\n");
    } else {
        send_str(sock, "ERR: rename failed rc=");
        send_int(sock, rc);
        send_str(sock, "\n---END---\n");
    }
}

static void handle_mkdir(int sock, const char *path) {
    int rc = mkdir(path, 0755);
    if (rc == 0) {
        send_str(sock, "OK: mkdir created\n---END---\n");
    } else {
        send_str(sock, "ERR: mkdir failed rc=");
        send_int(sock, rc);
        send_str(sock, "\n---END---\n");
    }
}

static void fill_sockaddr(struct sockaddr_in_nuttx *sa, const char *host, int port) {
    sa->sin_family = AF_INET;
    sa->sin_port = htons_u16((uint16_t)port);
    sa->sin_addr = inet_addr(host);
    for (int i = 0; i < 8; i++) sa->sin_zero[i] = 0;
}

static void load_target(char *host_buf, int host_sz, int *port_out, struct sockaddr_in_nuttx *sa) {
    const char *def_host = "192.168.1.124";
    int i = 0;
    while (def_host[i] && i + 1 < host_sz) {
        host_buf[i] = def_host[i];
        i++;
    }
    host_buf[i] = '\0';
    *port_out = 9999;

    int fd = open(TARGET_PATH, O_RDONLY, NULL);
    if (fd < 0) {
        fd = open(LEGACY_TARGET, O_RDONLY, NULL);
    }
    if (fd >= 0) {
        char buf[64];
        int n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n > 0) {
            buf[n] = '\0';
            int colon = -1;
            for (int j = 0; j < n; j++) {
                if (buf[j] == '\r' || buf[j] == '\n' || buf[j] == ' ') {
                    buf[j] = '\0';
                    break;
                }
                if (buf[j] == ':') colon = j;
            }
            if (colon > 0) {
                buf[colon] = '\0';
                int p = c_atoi(buf + colon + 1);
                if (p > 0 && p <= 65535) *port_out = p;
            }
            if (buf[0] != '\0') {
                int k = 0;
                while (buf[k] && k + 1 < host_sz) {
                    host_buf[k] = buf[k];
                    k++;
                }
                host_buf[k] = '\0';
            }
        }
    }
    fill_sockaddr(sa, host_buf, *port_out);
}

static int poll_cmd_file(char *host, int host_sz, int *port, struct sockaddr_in_nuttx *sa) {
    int fd = open(CMD_PATH, O_RDONLY, NULL);
    if (fd < 0) return CMD_NONE;
    char buf[64];
    int n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    unlink(CMD_PATH);
    if (n <= 0) return CMD_NONE;
    buf[n] = '\0';
    for (int i = 0; i < n; i++) {
        if (buf[i] == '\r' || buf[i] == '\n') {
            buf[i] = '\0';
            break;
        }
    }
    if (c_strncmp(buf, "wake", 4) == 0) {
        load_target(host, host_sz, port, sa);
        return CMD_WAKE;
    }
    if (c_strncmp(buf, "sleep", 5) == 0) {
        return CMD_SLEEP;
    }
    if (c_strncmp(buf, "quit", 4) == 0) {
        return CMD_QUIT;
    }
    return CMD_NONE;
}

static int drain_screen_ev(int fd_screen, int *screen_on) {
    if (fd_screen < 0) return 0;
    struct screen_ev_s ev;
    int got = 0;
    for (int i = 0; i < 16 && read(fd_screen, &ev, (uint32_t)sizeof(ev)) == (int)sizeof(ev); i++) {
        if (screen_on) *screen_on = (ev.val != 0u) ? 1 : 0;
        got = 1;
    }
    return got;
}

static int wait_screen_poll(int fd_screen, int timeout_ms, int *screen_on) {
    if (fd_screen < 0) {
        unsigned int secs = (timeout_ms > 0) ? (unsigned int)((timeout_ms + 999) / 1000) : 5u;
        sleep(secs);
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
        drain_screen_ev(fd_screen, screen_on);
        return 1;
    }
    if (rc < 0) {
        sleep(1);
    }
    return 0;
}

static unsigned int reconnect_backoff_secs(unsigned int fail_streak) {
    if (fail_streak <= 3u) return 5u;
    if (fail_streak == 4u) return 15u;
    if (fail_streak == 5u) return 30u;
    return 60u;
}

int main(void) {
    char host[48];
    int port = 9999;
    struct sockaddr_in_nuttx sa;
    load_target(host, sizeof(host), &port, &sa);

    int fd_screen = open(SCREEN_DEV, O_RDONLY | O_NONBLOCK | O_CLOEXEC, NULL);
    int screen_on = 1;
    drain_screen_ev(fd_screen, &screen_on);

    int active = file_exists(AUTO_PATH) ? 1 : 0;
    unsigned int fail_streak = 0u;
    int64_t first_fail_ts = 0;
    char line[512];

    publish_status(active ? "connecting" : "standby", host, port, 0u);

    for (;;) {
        /* 1. Standby loop: zero network activity; poll(-1) when screen is OFF */
        while (!active) {
            drain_screen_ev(fd_screen, &screen_on);
            int cmd = poll_cmd_file(host, sizeof(host), &port, &sa);
            if (cmd == CMD_QUIT) {
                if (fd_screen >= 0) close(fd_screen);
                return 0;
            }
            if (cmd == CMD_WAKE) {
                active = 1;
                fail_streak = 0u;
                first_fail_ts = 0;
                publish_status("connecting", host, port, 0u);
                break;
            }
            if (!screen_on && fd_screen >= 0) {
                wait_screen_poll(fd_screen, -1, &screen_on);
            } else {
                wait_screen_poll(fd_screen, 1000, &screen_on);
            }
        }

        /* 2. Active state: check QuickApp commands & screen-off pause before dialing */
        drain_screen_ev(fd_screen, &screen_on);
        int pre_cmd = poll_cmd_file(host, sizeof(host), &port, &sa);
        if (pre_cmd == CMD_QUIT) {
            if (fd_screen >= 0) close(fd_screen);
            return 0;
        }
        if (pre_cmd == CMD_SLEEP) {
            active = 0;
            fail_streak = 0u;
            first_fail_ts = 0;
            publish_status("standby", host, port, 0u);
            continue;
        }
        if (pre_cmd == CMD_WAKE) {
            fail_streak = 0u;
            first_fail_ts = 0;
        }

        if (!screen_on && fd_screen >= 0) {
            /* Disconnected while screen is OFF: block indefinitely until screen-on */
            while (!screen_on) {
                wait_screen_poll(fd_screen, -1, &screen_on);
            }
            /* If we already failed >5 min ago before screen-off, drop back to Standby */
            int64_t wake_now = time(NULL);
            if (first_fail_ts > 0 && (wake_now - first_fail_ts) >= UNREACHABLE_AUTO_SLEEP_SEC) {
                active = 0;
                fail_streak = 0u;
                first_fail_ts = 0;
                publish_status("standby", host, port, 0u);
                continue;
            }
            fail_streak = 0u;
        }

        int s = socket(AF_INET, SOCK_STREAM, 0);
        if (s < 0 || connect(s, &sa, sizeof(sa)) != 0) {
            if (s >= 0) close(s);
            fail_streak++;
            int64_t now = time(NULL);
            if (first_fail_ts == 0) first_fail_ts = now;
            if ((now - first_fail_ts) >= UNREACHABLE_AUTO_SLEEP_SEC) {
                active = 0;
                fail_streak = 0u;
                first_fail_ts = 0;
                publish_status("standby", host, port, 0u);
                continue;
            }
            publish_status("connecting", host, port, fail_streak);
            /* Slice backoff into 1s screen-aware waits so QuickApp sleep/wake reacts fast */
            unsigned int rem = reconnect_backoff_secs(fail_streak);
            while (rem > 0u && active) {
                wait_screen_poll(fd_screen, 1000, &screen_on);
                if (!screen_on && fd_screen >= 0) break;
                int bcmd = poll_cmd_file(host, sizeof(host), &port, &sa);
                if (bcmd == CMD_QUIT) {
                    if (fd_screen >= 0) close(fd_screen);
                    return 0;
                }
                if (bcmd == CMD_SLEEP) {
                    active = 0;
                    fail_streak = 0u;
                    first_fail_ts = 0;
                    publish_status("standby", host, port, 0u);
                    break;
                }
                if (bcmd == CMD_WAKE) {
                    fail_streak = 0u;
                    first_fail_ts = 0;
                    break;
                }
                rem--;
            }
            continue;
        }

        fail_streak = 0u;
        first_fail_ts = 0;
        publish_status("connected", host, port, 0u);
        send_str(s, "o65m-debug-agent ready (iwasm /bin/sh)\n---END---\n");

        int go_sleep = 0;
        for (;;) {
            int n = recv(s, line, sizeof(line) - 1, 0);
            if (n <= 0) break;
            while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) n--;
            line[n] = '\0';
            if (n == 0) continue;

            if (c_strncmp(line, "ping", 4) == 0 && line[4] == '\0') {
                send_str(s, "pong\n---END---\n");
            } else if (c_strncmp(line, "help", 4) == 0 && line[4] == '\0') {
                send_str(s, "commands: ping | sleep | read <p> | write <p> <txt> | rm <p> | mv <o> <n> | mkdir <p> | insmod <p> <m> | dlopen <p> | exec <sh> | <sh> | quit\n---END---\n");
            } else if (c_strncmp(line, "sleep", 5) == 0 && line[5] == '\0') {
                send_str(s, "OK: entering standby\n---END---\n");
                go_sleep = 1;
                break;
            } else if (c_strncmp(line, "quit", 4) == 0 && line[4] == '\0') {
                close(s);
                if (fd_screen >= 0) close(fd_screen);
                return 0;
            } else if (c_strncmp(line, "exec ", 5) == 0) {
                handle_exec(s, line + 5);
            } else if (c_strncmp(line, "read ", 5) == 0) {
                handle_read_file(s, line + 5);
            } else if (c_strncmp(line, "write ", 6) == 0) {
                handle_write_file(s, line + 6);
            } else if (c_strncmp(line, "rm ", 3) == 0) {
                handle_rm(s, line + 3);
            } else if (c_strncmp(line, "mv ", 3) == 0) {
                handle_mv(s, line + 3);
            } else if (c_strncmp(line, "mkdir ", 6) == 0) {
                handle_mkdir(s, line + 6);
            } else if (c_strncmp(line, "insmod ", 7) == 0) {
                handle_insmod(s, line + 7);
            } else if (c_strncmp(line, "dlopen ", 7) == 0) {
                handle_dlopen(s, line + 7);
            } else {
                handle_exec(s, line);
            }
        }
        close(s);
        if (go_sleep) {
            active = 0;
            fail_streak = 0u;
            first_fail_ts = 0;
            publish_status("standby", host, port, 0u);
            continue;
        }
        publish_status("connecting", host, port, 0u);
        drain_screen_ev(fd_screen, &screen_on);
        if (screen_on) {
            wait_screen_poll(fd_screen, 3000, &screen_on);
        }
    }
    return 0;
}
