/* Host-only store bridge tests. No watch, WASM runtime or filesystem access. */
#include <assert.h>
#include <stdio.h>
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
static const char *cmd_input = "install o65m_core 1.3.1 digest o65m_core-1.3.1.canopus\n";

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
        uint32_t len = (uint32_t)strlen(cmd_input);
        assert(size > len);
        memcpy(buf, cmd_input, len + 1);
        return (int)(len + 1);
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

static void test_validators(void) {
    /* is_safe_id */
    assert(is_safe_id("a"));
    assert(is_safe_id("o65m_core"));
    assert(is_safe_id("cpu-freq"));
    assert(is_safe_id("mod_123-abc"));
    char max_id[32];
    memset(max_id, 'a', 31);
    max_id[31] = '\0';
    assert(is_safe_id(max_id));

    char over_id[33];
    memset(over_id, 'a', 32);
    over_id[32] = '\0';
    assert(!is_safe_id(over_id));
    assert(!is_safe_id(""));
    assert(!is_safe_id("../evil"));
    assert(!is_safe_id(".."));
    assert(!is_safe_id("a/b"));
    assert(!is_safe_id("a\\b"));
    assert(!is_safe_id("Upper"));
    assert(!is_safe_id("has.dot"));
    assert(!is_safe_id("has space"));

    /* is_safe_res_filename */
    assert(is_safe_res_filename("icon.png"));
    assert(is_safe_res_filename("a"));
    assert(is_safe_res_filename("sub_file-1.0.bin"));
    assert(is_safe_res_filename("ASSET.RES"));
    char max_res[96];
    memset(max_res, 'x', 95);
    max_res[95] = '\0';
    assert(is_safe_res_filename(max_res));

    char over_res[97];
    memset(over_res, 'x', 96);
    over_res[96] = '\0';
    assert(!is_safe_res_filename(over_res));
    assert(!is_safe_res_filename(""));
    assert(!is_safe_res_filename(".hidden"));
    assert(!is_safe_res_filename("-dash"));
    assert(!is_safe_res_filename("a/b.png"));
    assert(!is_safe_res_filename("a\\b.png"));
    assert(!is_safe_res_filename("a..b.png"));
    assert(!is_safe_res_filename("../etc"));
    assert(!is_safe_res_filename("bad name.png"));
    assert(!is_safe_res_filename("bad$name"));
}

static void test_disable_and_remove(void) {
    /* disable: invalid ID */
    command_count = 0;
    cmd_input = "disable ../bad\n";
    process_install_cmd();
    assert(command_count == 0);
    assert(strstr(g_json_buf, "\"last_ok\":false"));
    assert(strstr(g_json_buf, "\"last_rc\":-1"));
    assert(strstr(g_json_buf, "\"reboot_required\":false"));
    assert(strstr(g_json_buf, "\"last_msg\":\"invalid_cmd\""));

    /* disable: immediate completion */
    command_count = 0;
    cmd_input = "disable o65m_core\n";
    results[CMD_DISABLE] = RESULT_COMPLETED;
    results[CMD_NATIVE_STAGE] = RESULT_COMPLETED;
    process_install_cmd();
    assert(command_count == 2 && commands[0] == CMD_DISABLE && commands[1] == CMD_NATIVE_STAGE);
    assert(strstr(g_json_buf, "\"last_ok\":true"));
    assert(strstr(g_json_buf, "\"last_rc\":5"));
    assert(strstr(g_json_buf, "\"reboot_required\":false"));
    assert(strstr(g_json_buf, "\"last_msg\":\"disabled\""));

    /* disable: reboot required */
    command_count = 0;
    results[CMD_DISABLE] = RESULT_REBOOT_REQUIRED;
    process_install_cmd();
    assert(command_count == 1 && commands[0] == CMD_DISABLE);
    assert(strstr(g_json_buf, "\"last_ok\":true"));
    assert(strstr(g_json_buf, "\"last_rc\":8"));
    assert(strstr(g_json_buf, "\"reboot_required\":true"));
    assert(strstr(g_json_buf, "\"last_msg\":\"disabled_reboot\""));

    /* disable: CPC2 error */
    command_count = 0;
    results[CMD_DISABLE] = 6;
    process_install_cmd();
    assert(command_count == 1 && commands[0] == CMD_DISABLE);
    assert(strstr(g_json_buf, "\"last_ok\":false"));
    assert(strstr(g_json_buf, "\"last_rc\":6"));
    assert(strstr(g_json_buf, "\"reboot_required\":false"));
    assert(strstr(g_json_buf, "\"last_msg\":\"cpc_disable_err\""));

    /* remove: invalid ID */
    command_count = 0;
    cmd_input = "remove a/b\n";
    process_install_cmd();
    assert(command_count == 0);
    assert(strstr(g_json_buf, "\"last_ok\":false"));
    assert(strstr(g_json_buf, "\"last_rc\":-1"));
    assert(strstr(g_json_buf, "\"reboot_required\":false"));
    assert(strstr(g_json_buf, "\"last_msg\":\"invalid_cmd\""));

    /* remove: CPC2 error keeps installed entry */
    record_installed("cpu_freq", "1.0.0");
    command_count = 0;
    cmd_input = "remove cpu_freq\n";
    results[CMD_REMOVE] = 6;
    process_install_cmd();
    assert(command_count == 1 && commands[0] == CMD_REMOVE);
    assert(find_installed_idx("cpu_freq") >= 0);
    assert(strstr(g_json_buf, "\"last_ok\":false"));
    assert(strstr(g_json_buf, "\"last_rc\":6"));
    assert(strstr(g_json_buf, "\"reboot_required\":false"));
    assert(strstr(g_json_buf, "\"last_msg\":\"cpc_remove_err\""));

    /* remove: reboot required while still on disk keeps installed entry */
    disk[0] = INBOX_DIR "cpu_freq.ko";
    disk[1] = INBOX_DIR "cpu_freq.cmi";
    command_count = 0;
    results[CMD_REMOVE] = RESULT_REBOOT_REQUIRED;
    process_install_cmd();
    assert(command_count == 1 && commands[0] == CMD_REMOVE);
    assert(find_installed_idx("cpu_freq") >= 0);
    assert(strstr(g_json_buf, "\"last_ok\":true"));
    assert(strstr(g_json_buf, "\"last_rc\":8"));
    assert(strstr(g_json_buf, "\"reboot_required\":true"));
    assert(strstr(g_json_buf, "\"last_msg\":\"removed_reboot\""));

    /* remove: reboot required when already absent from disk removes entry */
    disk[0] = disk[1] = NULL;
    command_count = 0;
    results[CMD_REMOVE] = RESULT_REBOOT_REQUIRED;
    process_install_cmd();
    assert(command_count == 1 && commands[0] == CMD_REMOVE);
    assert(find_installed_idx("cpu_freq") < 0);
    assert(strstr(g_json_buf, "\"reboot_required\":true"));
    assert(strstr(g_json_buf, "\"last_msg\":\"removed_reboot\""));

    /* remove: immediate completion removes entry and refreshes stage 2 */
    record_installed("cpu_freq", "1.0.0");
    disk[0] = INBOX_DIR "cpu_freq.ko";
    disk[1] = INBOX_DIR "cpu_freq.cmi";
    command_count = 0;
    results[CMD_REMOVE] = RESULT_COMPLETED;
    results[CMD_NATIVE_STAGE] = RESULT_COMPLETED;
    process_install_cmd();
    assert(command_count == 2 && commands[0] == CMD_REMOVE && commands[1] == CMD_NATIVE_STAGE);
    assert(find_installed_idx("cpu_freq") < 0);
    assert(strstr(g_json_buf, "\"last_ok\":true"));
    assert(strstr(g_json_buf, "\"last_rc\":5"));
    assert(strstr(g_json_buf, "\"reboot_required\":false"));
    assert(strstr(g_json_buf, "\"last_msg\":\"removed\""));
    disk[0] = disk[1] = NULL;
}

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

    test_validators();
    test_disable_and_remove();
    printf("test_store_bridge: all tests passed\n");
    return 0;
}
