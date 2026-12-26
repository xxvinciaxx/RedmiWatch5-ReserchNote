/* Host-only ui_boost daemon tests. No watch, WASM runtime or filesystem access. */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define open mock_open
#define read mock_read
#define write mock_write
#define close mock_close
#define unlink mock_unlink
#define dup mock_dup
#define dup2 mock_dup2
#define posix_spawn mock_posix_spawn
#define waitpid mock_waitpid
#define poll mock_poll
#define usleep mock_usleep
#define sleep mock_sleep
#define main ui_boost_main
#include "../debug_bridge/ui_boost.c"
#undef main

/* Verify NuttX 24-byte pollfd layout and field offsets */
_Static_assert(sizeof(struct nuttx_pollfd) == 24, "struct nuttx_pollfd must be 24 bytes");
_Static_assert(offsetof(struct nuttx_pollfd, fd) == 0, "pollfd.fd offset");
_Static_assert(offsetof(struct nuttx_pollfd, events) == 4, "pollfd.events offset");
_Static_assert(offsetof(struct nuttx_pollfd, revents) == 8, "pollfd.revents offset");
_Static_assert(offsetof(struct nuttx_pollfd, arg) == 12, "pollfd.arg offset");
_Static_assert(offsetof(struct nuttx_pollfd, cb) == 16, "pollfd.cb offset");
_Static_assert(offsetof(struct nuttx_pollfd, priv) == 20, "pollfd.priv offset");

/* Mock state */
static const char *mock_fb_content;
static unsigned mock_fb_off;
static const char *mock_cfg_content;
static unsigned mock_cfg_off;
static int mock_screen_fd_available;
static struct screen_ev_s mock_screen_ev;
static int mock_screen_ev_pending;
static int mock_kill_present;
static int mock_kill_after_polls;
static int mock_kill_after_sleeps;

static int mock_poll_calls;
static int mock_last_poll_fd;
static uint32_t mock_last_poll_events;
static uint32_t mock_last_poll_nfds;
static int mock_last_poll_timeout_ms;
static int mock_poll_return_val;
static struct nuttx_pollfd mock_last_pfd;

static int mock_sleep_calls;
static unsigned int mock_last_sleep_sec;
static int mock_usleep_calls;
static uint32_t mock_last_usleep_usec;
static int mock_spawn_calls;

static void reset_mocks(void) {
    mock_fb_content = NULL;
    mock_fb_off = 0;
    mock_cfg_content = NULL;
    mock_cfg_off = 0;
    mock_screen_fd_available = 1;
    memset(&mock_screen_ev, 0, sizeof(mock_screen_ev));
    mock_screen_ev_pending = 0;
    mock_kill_present = 0;
    mock_kill_after_polls = -1;
    mock_kill_after_sleeps = -1;

    mock_poll_calls = 0;
    mock_last_poll_fd = -1;
    mock_last_poll_events = 0;
    mock_last_poll_nfds = 0;
    mock_last_poll_timeout_ms = 0;
    mock_poll_return_val = 0;
    memset(&mock_last_pfd, 0, sizeof(mock_last_pfd));

    mock_sleep_calls = 0;
    mock_last_sleep_sec = 0;
    mock_usleep_calls = 0;
    mock_last_usleep_usec = 0;
    mock_spawn_calls = 0;
}

int mock_open(const char *path, int oflag, void *mode_ptr) {
    (void)mode_ptr;
    if (strcmp(path, KILL_PATH) == 0) {
        if (mock_kill_present) return 90;
        if (mock_kill_after_polls >= 0 && mock_poll_calls >= mock_kill_after_polls) return 90;
        if (mock_kill_after_sleeps >= 0 && mock_sleep_calls >= mock_kill_after_sleeps) return 90;
        return -1;
    }
    if (strcmp(path, SCREEN_DEV) == 0) {
        return mock_screen_fd_available ? 30 : -1;
    }
    if (strcmp(path, "/proc/fb") == 0 && mock_fb_content != NULL) {
        mock_fb_off = 0;
        return 31;
    }
    if (strcmp(path, CFG_PATH) == 0 && mock_cfg_content != NULL) {
        mock_cfg_off = 0;
        return 32;
    }
    if (oflag & O_WRONLY) {
        return 40;
    }
    return -1;
}

int mock_read(int fd, void *buf, uint32_t count) {
    if (fd == 30) {
        if (mock_screen_ev_pending && count >= sizeof(struct screen_ev_s)) {
            memcpy(buf, &mock_screen_ev, sizeof(struct screen_ev_s));
            mock_screen_ev_pending = 0;
            return (int)sizeof(struct screen_ev_s);
        }
        return 0;
    }
    if (fd == 31 && mock_fb_content != NULL) {
        uint32_t len = (uint32_t)strlen(mock_fb_content);
        if (mock_fb_off >= len) return 0;
        uint32_t rem = len - mock_fb_off;
        if (rem > count) rem = count;
        memcpy(buf, mock_fb_content + mock_fb_off, rem);
        mock_fb_off += rem;
        return (int)rem;
    }
    if (fd == 32 && mock_cfg_content != NULL) {
        uint32_t len = (uint32_t)strlen(mock_cfg_content);
        if (mock_cfg_off >= len) return 0;
        uint32_t rem = len - mock_cfg_off;
        if (rem > count) rem = count;
        memcpy(buf, mock_cfg_content + mock_cfg_off, rem);
        mock_cfg_off += rem;
        return (int)rem;
    }
    return 0;
}

int mock_write(int fd, const void *buf, uint32_t count) {
    (void)fd;
    (void)buf;
    return (int)count;
}

int mock_close(int fd) {
    (void)fd;
    return 0;
}

int mock_unlink(const char *pathname) {
    (void)pathname;
    return 0;
}

int mock_dup(int oldfd) {
    (void)oldfd;
    return -1;
}

int mock_dup2(int oldfd, int newfd) {
    (void)oldfd;
    (void)newfd;
    return 0;
}

int mock_posix_spawn(int *pid, const char *path, void *file_actions,
                     void *attrp, char *const argv[], char *const envp[]) {
    (void)path;
    (void)file_actions;
    (void)attrp;
    (void)argv;
    (void)envp;
    mock_spawn_calls++;
    if (pid) *pid = 123;
    return 0;
}

int mock_waitpid(int pid, int *status, int options) {
    (void)pid;
    (void)options;
    if (status) *status = 0;
    return pid;
}

int mock_poll(void *fds, uint32_t nfds, int timeout_ms) {
    mock_poll_calls++;
    mock_last_poll_nfds = nfds;
    mock_last_poll_timeout_ms = timeout_ms;
    if (fds != NULL && nfds >= 1) {
        memcpy(&mock_last_pfd, fds, sizeof(struct nuttx_pollfd));
        mock_last_poll_fd = mock_last_pfd.fd;
        mock_last_poll_events = mock_last_pfd.events;
    }
    return mock_poll_return_val;
}

int mock_usleep(uint32_t usec) {
    mock_usleep_calls++;
    mock_last_usleep_usec = usec;
    return 0;
}

unsigned int mock_sleep(unsigned int seconds) {
    mock_sleep_calls++;
    mock_last_sleep_sec = seconds;
    return 0;
}

static void test_pollfd_layout(void) {
    assert(sizeof(struct nuttx_pollfd) == 24);
    assert(offsetof(struct nuttx_pollfd, fd) == 0);
    assert(offsetof(struct nuttx_pollfd, events) == 4);
    assert(offsetof(struct nuttx_pollfd, revents) == 8);
    assert(offsetof(struct nuttx_pollfd, arg) == 12);
    assert(offsetof(struct nuttx_pollfd, cb) == 16);
    assert(offsetof(struct nuttx_pollfd, priv) == 20);
}

static void test_wait_screen_event_behavior(void) {
    int last_on = -1;

    /* Screen OFF blocking poll(&pfd, 1, -1) with wake event */
    reset_mocks();
    mock_poll_return_val = 1;
    mock_screen_ev.val = 1u;
    mock_screen_ev_pending = 1;
    assert(wait_screen_event(30, -1, &last_on) == 1);
    assert(mock_poll_calls == 1);
    assert(mock_last_poll_nfds == 1u);
    assert(mock_last_poll_fd == 30);
    assert(mock_last_poll_events == NUTTX_POLLIN);
    assert(mock_last_poll_timeout_ms == -1);
    assert(mock_last_pfd.revents == 0u);
    assert(mock_last_pfd.arg == 0u);
    assert(mock_last_pfd.cb == 0u);
    assert(mock_last_pfd.priv == 0u);
    assert(last_on == 1);
    assert(mock_sleep_calls == 0);
    assert(mock_usleep_calls == 0);

    /* Screen ON steady-tier 1000 ms poll timeout */
    reset_mocks();
    mock_poll_return_val = 0;
    assert(wait_screen_event(30, 1000, &last_on) == 0);
    assert(mock_poll_calls == 1);
    assert(mock_last_poll_nfds == 1u);
    assert(mock_last_poll_fd == 30);
    assert(mock_last_poll_events == NUTTX_POLLIN);
    assert(mock_last_poll_timeout_ms == 1000);
    assert(mock_sleep_calls == 0);
    assert(mock_usleep_calls == 0);

    /* poll error falls back to 250 ms usleep */
    reset_mocks();
    mock_poll_return_val = -1;
    assert(wait_screen_event(30, -1, &last_on) == 0);
    assert(mock_poll_calls == 1);
    assert(mock_usleep_calls == 1);
    assert(mock_last_usleep_usec == 250000u);

    /* fd_screen < 0 fallback with negative timeout uses sleep(1) */
    reset_mocks();
    assert(wait_screen_event(-1, -1, &last_on) == 0);
    assert(mock_poll_calls == 0);
    assert(mock_sleep_calls == 1);
    assert(mock_last_sleep_sec == 1u);
    assert(mock_usleep_calls == 0);

    /* fd_screen < 0 fallback with positive timeout uses usleep(timeout_ms * 1000) */
    reset_mocks();
    assert(wait_screen_event(-1, 1000, &last_on) == 0);
    assert(mock_poll_calls == 0);
    assert(mock_sleep_calls == 0);
    assert(mock_usleep_calls == 1);
    assert(mock_last_usleep_usec == 1000000u);
}

static void test_main_screen_off_and_steady_tiers(void) {
    /* Screen OFF with valid fd_screen -> poll(&pfd, 1, -1) */
    reset_mocks();
    mock_screen_fd_available = 1;
    mock_fb_content = "pandisplay count: 10\nsleep in count: 2\nsleep out count: 1\n";
    mock_cfg_content = "500 dynamic\n";
    mock_kill_after_polls = 1;
    assert(ui_boost_main() == 0);
    assert(mock_poll_calls == 1);
    assert(mock_last_poll_nfds == 1u);
    assert(mock_last_poll_fd == 30);
    assert(mock_last_poll_events == NUTTX_POLLIN);
    assert(mock_last_poll_timeout_ms == -1);
    assert(mock_sleep_calls == 0);

    /* Screen OFF with fd_screen < 0 -> sleep(1) fallback */
    reset_mocks();
    mock_screen_fd_available = 0;
    mock_fb_content = "pandisplay count: 10\nsleep in count: 2\nsleep out count: 1\n";
    mock_cfg_content = "500 dynamic\n";
    mock_kill_after_sleeps = 1;
    assert(ui_boost_main() == 0);
    assert(mock_poll_calls == 0);
    assert(mock_sleep_calls == 40);
    assert(mock_last_sleep_sec == 1u);

    /* Screen ON steady-tier (200 MHz) -> poll(&pfd, 1, 1000) */
    reset_mocks();
    mock_screen_fd_available = 1;
    mock_fb_content = "pandisplay count: 10\nsleep in count: 2\nsleep out count: 2\n";
    mock_cfg_content = "200 dynamic\n";
    mock_kill_after_polls = 1;
    assert(ui_boost_main() == 0);
    assert(mock_poll_calls == 199);
    assert(mock_last_poll_nfds == 1u);
    assert(mock_last_poll_fd == 30);
    assert(mock_last_poll_events == NUTTX_POLLIN);
    assert(mock_last_poll_timeout_ms == 1000);
    assert(mock_sleep_calls == 0);

    /* Screen ON steady-tier (500 always) -> poll(&pfd, 1, 1000) */
    reset_mocks();
    mock_screen_fd_available = 1;
    mock_fb_content = "pandisplay count: 10\nsleep in count: 2\nsleep out count: 2\n";
    mock_cfg_content = "500 always\n";
    mock_kill_after_polls = 1;
    assert(ui_boost_main() == 0);
    assert(mock_poll_calls == 199);
    assert(mock_last_poll_nfds == 1u);
    assert(mock_last_poll_fd == 30);
    assert(mock_last_poll_events == NUTTX_POLLIN);
    assert(mock_last_poll_timeout_ms == 1000);
    assert(mock_sleep_calls == 0);

    /* Missing /proc/fb falls back to sleep(1) */
    reset_mocks();
    mock_screen_fd_available = 1;
    mock_fb_content = NULL;
    mock_cfg_content = "500 dynamic\n";
    mock_kill_after_sleeps = 1;
    assert(ui_boost_main() == 0);
    assert(mock_poll_calls == 0);
    assert(mock_sleep_calls >= 1);
    assert(mock_last_sleep_sec == 1u);
}

int main(void) {
    test_pollfd_layout();
    test_wait_screen_event_behavior();
    test_main_screen_off_and_steady_tiers();
    printf("test_ui_boost: all tests passed\n");
    return 0;
}
