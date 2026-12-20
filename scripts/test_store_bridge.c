/* Host-only store bridge tests. No watch, WASM runtime or filesystem access. */
#include <assert.h>
#include <string.h>

#define open mock_open
#define close mock_close
#define read mock_read
#define write mock_write
#define mkdir mock_mkdir
#define unlink mock_unlink
#define poll mock_poll
#define usleep mock_usleep
#define main bridge_main
#include "../debug_bridge/canopus_store_bridge.c"
#undef main

static const char *disk[4];
static uint8_t archive[2560];
static unsigned offset, command_count;
static int results[16];
static unsigned commands[16];

int mock_open(const char *path, int flags, void *mode) {
    (void)mode;
    if (c_streq(path, CMD_PATH)) return 10;
    if (c_streq(path, STAGE_DIR "o65m_core.canopus")) { offset = 0; return 11; }
    if (c_streq(path, "/dev/canopus")) return 12;
    if (flags & O_WRONLY) return 13;
    for (int i = 0; i < 4; ++i) {
        if (disk[i] && c_streq(path, disk[i])) return 14;
    }
    return -1;
}

int mock_read(int fd, void *buf, uint32_t size) {
    if (fd == 10) {
        const char cmd[] = "install o65m_core 1.3.1 digest o65m_core-1.3.1.canopus\n";
        assert(size >= sizeof(cmd));
        memcpy(buf, cmd, sizeof(cmd));
        return sizeof(cmd);
    }
    if (fd == 11) {
        assert(offset + size <= sizeof(archive));
        memcpy(buf, archive + offset, size);
        offset += size;
        return (int)size;
    }
    assert(fd == 12 && size >= CPC2_HEADER_SIZE);
    memcpy(buf, g_req_buf, CPC2_HEADER_SIZE);
    put_u16le(g_resp_buf + 6, CPC2_KIND_RESPONSE);
    put_u32le(g_resp_buf + 28, results[commands[command_count - 1]]);
    return CPC2_HEADER_SIZE;
}

int mock_write(int fd, const void *buf, uint32_t size) {
    if (fd == 12) {
        assert(command_count < 16);
        commands[command_count++] = get_u32le((const uint8_t *)buf + 16);
    }
    return (int)size;
}
int mock_close(int fd) { (void)fd; return 0; }
int mock_mkdir(const char *p, int m) { (void)p; (void)m; return 0; }
int mock_unlink(const char *p) { (void)p; return 0; }
int mock_poll(void *p, uint32_t n, int t) { (void)p; (void)n; (void)t; return 0; }
int mock_usleep(uint32_t n) { (void)n; return 0; }

int main(void) {
    const char *ko[] = {INBOX_DIR "motion_vg.ko", INBOX_DIR "motion_vg.ko.b", INBOX_DIR "motion_vg.ko.c"};
    const char *cmi[] = {INBOX_DIR "motion_vg.cmi", INBOX_DIR "motion_vg.cmi.b", INBOX_DIR "motion_vg.cmi.c"};
    record_installed("motion_vg", "0.5.1");
    for (int i = 0; i < 3; ++i) {
        disk[0] = ko[i];
        disk[1] = cmi[i];
        assert(!prune_missing_installed());
        disk[1] = cmi[(i + 1) % 3];
        assert(!module_exists_on_disk("motion_vg"));
    }
    disk[0] = INBOX_DIR "motion_vg.ko.next";
    disk[1] = INBOX_DIR "motion_vg.cmi.next";
    assert(prune_missing_installed());
    assert(find_installed_idx("motion_vg") < 0);

    /* Two one-byte tar members and a zero block. */
    strcpy((char *)archive, TAR_ELF_PATH);
    strcpy((char *)archive + 1024, TAR_CMI_PATH);
    archive[124] = archive[1024 + 124] = '1';
    disk[0] = ko[1];
    disk[1] = cmi[1];
    record_installed("motion_vg", "0.5.1");
    results[CMD_INSTALL] = 6;
    process_install_cmd();
    assert(command_count == 1 && commands[0] == CMD_INSTALL);
    assert(find_installed_idx("motion_vg") >= 0);

    command_count = 0;
    results[CMD_INSTALL] = RESULT_COMPLETED;
    results[CMD_REMOVE] = 6;
    process_install_cmd();
    assert(command_count == 2 && commands[1] == CMD_REMOVE);
    assert(find_installed_idx("motion_vg") >= 0);
    assert(strstr(g_json_buf, "conflict_remove_err"));

    command_count = 0;
    results[CMD_REMOVE] = results[CMD_ENABLE] = RESULT_REBOOT_REQUIRED;
    process_install_cmd();
    assert(command_count == 3 && commands[2] == CMD_ENABLE);
    assert(strstr(g_json_buf, "installed_reboot"));
    assert(find_installed_idx("o65m_core") >= 0);

    disk[0] = disk[1] = NULL;
    command_count = 0;
    results[CMD_ACTIVATE] = RESULT_REBOOT_REQUIRED;
    process_install_cmd();
    assert(strstr(g_json_buf, "installed_reboot"));
    assert(commands[2] == CMD_ACTIVATE);

    command_count = 0;
    results[CMD_ACTIVATE] = RESULT_COMPLETED;
    process_install_cmd();
    assert(strstr(g_json_buf, "\"last_msg\":\"installed\""));
    return 0;
}
