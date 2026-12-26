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
#define rename mock_rename
#define fsync mock_fsync
#define poll mock_poll
#define usleep mock_usleep
#define main bridge_main
#include "../debug_bridge/canopus_store_bridge.c"
#undef main

#define MAX_VFILES 32
#define MAX_VFILE_DATA 4096
#define MAX_UNLINKS 32

struct vfile {
    int used;
    char path[192];
    uint8_t data[MAX_VFILE_DATA];
    uint32_t len;
};

struct vfd {
    int used;
    int kind; /* 1=cmd, 2=archive, 3=cpc2, 4=vfile */
    int vidx;
    int writable;
    uint32_t pos;
};

static const char *disk[4];
static uint8_t archive[16384];
static uint32_t archive_len = 2560u;
static unsigned command_count;
static int results[16];
static unsigned commands[16];
static const char *cmd_input = "install o65m_core 1.3.1 digest o65m_core-1.3.1.canopus\n";
static const char *mock_mass_path = NULL;
static struct vfile vfiles[MAX_VFILES];
static struct vfd vfds[16];
static char unlinked_paths[MAX_UNLINKS][192];
static int unlink_count;
static int mass_mode;

static void reset_vfs(void) {
    memset(vfiles, 0, sizeof(vfiles));
    memset(vfds, 0, sizeof(vfds));
    memset(unlinked_paths, 0, sizeof(unlinked_paths));
    unlink_count = 0;
}

static int find_vfile(const char *path) {
    for (int i = 0; i < MAX_VFILES; ++i) {
        if (vfiles[i].used && c_streq(vfiles[i].path, path)) return i;
    }
    return -1;
}

static int was_unlinked(const char *path) {
    for (int i = 0; i < unlink_count; ++i) {
        if (c_streq(unlinked_paths[i], path)) return 1;
    }
    return 0;
}

static int alloc_fd(int kind, int vidx, int writable) {
    for (int i = 0; i < 16; ++i) {
        if (!vfds[i].used) {
            vfds[i].used = 1;
            vfds[i].kind = kind;
            vfds[i].vidx = vidx;
            vfds[i].writable = writable;
            vfds[i].pos = 0u;
            return 20 + i;
        }
    }
    return -1;
}

int mock_open(const char *path, int flags, void *mode) {
    (void)mode;
    if (c_streq(path, CMD_PATH)) return alloc_fd(1, -1, 0);
    if (c_streq(path, STAGE_DIR "o65m_core.canopus")) return alloc_fd(2, -1, 0);
    if (mock_mass_path && c_streq(path, mock_mass_path)) return alloc_fd(2, -1, 0);
    if (c_streq(path, "/dev/canopus")) return alloc_fd(3, -1, 1);

    if (mass_mode) {
        int idx = find_vfile(path);
        if (flags & O_WRONLY) {
            if (idx < 0) {
                for (int i = 0; i < MAX_VFILES; ++i) {
                    if (!vfiles[i].used) {
                        idx = i;
                        vfiles[i].used = 1;
                        c_strcpy_n(vfiles[i].path, sizeof(vfiles[i].path), path);
                        break;
                    }
                }
            }
            assert(idx >= 0);
            if (flags & O_TRUNC) vfiles[idx].len = 0u;
            return alloc_fd(4, idx, 1);
        }
        if (idx >= 0) return alloc_fd(4, idx, 0);
    }

    if (flags & O_WRONLY) return 13;
    for (int i = 0; i < 4; ++i) {
        if (disk[i] && c_streq(path, disk[i])) return 14;
    }
    return -1;
}

int mock_read(int fd, void *buf, uint32_t size) {
    if (fd >= 20 && fd < 36) {
        struct vfd *f = &vfds[fd - 20];
        assert(f->used);
        if (f->kind == 1) {
            uint32_t len = (uint32_t)strlen(cmd_input);
            assert(size > len);
            memcpy(buf, cmd_input, len + 1);
            return (int)(len + 1);
        }
        if (f->kind == 2) {
            if (f->pos >= archive_len) return 0;
            uint32_t rem = archive_len - f->pos;
            uint32_t take = size < rem ? size : rem;
            memcpy(buf, archive + f->pos, take);
            f->pos += take;
            return (int)take;
        }
        if (f->kind == 3) {
            assert(size >= CPC2_HEADER_SIZE);
            memcpy(buf, g_req_buf, CPC2_HEADER_SIZE);
            put_u16le(g_resp_buf + 6, CPC2_KIND_RESPONSE);
            put_u32le(g_resp_buf + 28, results[commands[command_count - 1]]);
            return CPC2_HEADER_SIZE;
        }
        if (f->kind == 4) {
            struct vfile *vf = &vfiles[f->vidx];
            if (f->pos >= vf->len) return 0;
            uint32_t rem = vf->len - f->pos;
            uint32_t take = size < rem ? size : rem;
            memcpy(buf, vf->data + f->pos, take);
            f->pos += take;
            return (int)take;
        }
    }
    return -1;
}

int mock_write(int fd, const void *buf, uint32_t size) {
    if (fd >= 20 && fd < 36) {
        struct vfd *f = &vfds[fd - 20];
        assert(f->used);
        if (f->kind == 3) {
            assert(command_count < 16);
            commands[command_count++] = get_u32le((const uint8_t *)buf + 16);
            return (int)size;
        }
        if (f->kind == 4 && f->writable) {
            struct vfile *vf = &vfiles[f->vidx];
            assert(f->pos + size <= MAX_VFILE_DATA);
            memcpy(vf->data + f->pos, buf, size);
            f->pos += size;
            if (f->pos > vf->len) vf->len = f->pos;
            return (int)size;
        }
    }
    return (int)size;
}
int mock_close(int fd) {
    if (fd >= 20 && fd < 36) vfds[fd - 20].used = 0;
    return 0;
}
int mock_mkdir(const char *p, int m) { (void)p; (void)m; return 0; }
int mock_unlink(const char *p) {
    if (unlink_count < MAX_UNLINKS) {
        c_strcpy_n(unlinked_paths[unlink_count++], sizeof(unlinked_paths[0]), p);
    }
    if (mass_mode) {
        int idx = find_vfile(p);
        if (idx >= 0) vfiles[idx].used = 0;
    }
    return 0;
}
int mock_rename(const char *oldp, const char *newp) {
    if (mass_mode) {
        int oi = find_vfile(oldp);
        if (oi < 0) return -1;
        int ni = find_vfile(newp);
        if (ni >= 0 && ni != oi) vfiles[ni].used = 0;
        c_strcpy_n(vfiles[oi].path, sizeof(vfiles[oi].path), newp);
        return 0;
    }
    return 0;
}
int mock_fsync(int fd) { (void)fd; return 0; }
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

static uint32_t append_tar_entry(uint8_t *buf, uint32_t off, uint32_t cap,
                                 const char *name, uint8_t typeflag,
                                 const uint8_t *data, uint32_t size) {
    assert(off + 512u <= cap);
    uint8_t *hdr = buf + off;
    memset(hdr, 0, 512u);
    assert(strlen(name) < 100u);
    memcpy(hdr, name, strlen(name));
    snprintf((char *)(hdr + 100), 8, "%07o", 0644);
    snprintf((char *)(hdr + 124), 12, "%011o", size);
    hdr[156] = typeflag;
    memcpy(hdr + 257, "ustar", 5);
    memcpy(hdr + 263, "00", 2);
    off += 512u;
    if (size > 0u && data) {
        assert(off + size <= cap);
        memcpy(buf + off, data, size);
        off += size;
    }
    uint32_t pad = (512u - (size & 511u)) & 511u;
    if (pad > 0u) {
        assert(off + pad <= cap);
        memset(buf + off, 0, pad);
        off += pad;
    }
    return off;
}

static uint32_t finish_tar(uint8_t *buf, uint32_t off, uint32_t cap) {
    assert(off + 1024u <= cap);
    memset(buf + off, 0, 1024u);
    return off + 1024u;
}

static void assert_vfile_eq(const char *path, const char *expected) {
    int idx = find_vfile(path);
    assert(idx >= 0);
    uint32_t elen = (uint32_t)strlen(expected);
    assert(vfiles[idx].len == elen);
    assert(memcmp(vfiles[idx].data, expected, elen) == 0);
}

static void assert_no_extracted_files(void) {
    for (int i = 0; i < MAX_VFILES; ++i) {
        if (!vfiles[i].used) continue;
        assert(!c_starts_with(vfiles[i].path, CANOPUS_DIR "/m."));
        assert(!c_starts_with(vfiles[i].path, INBOX_DIR));
        assert(!strstr(vfiles[i].path, ".."));
        assert(!strstr(vfiles[i].path, "evil"));
    }
}

static void test_mass_install(void) {
    const char *manifest_v1 =
        "{\n"
        "  \"dest_dir\": \"/data/canopus/m.demo_mod\",\n"
        "  \"dest_subdir\": \"m.demo_mod\",\n"
        "  \"file_count\": 3,\n"
        "  \"files\": [\n"
        "    {\"kind\": \"resource\", \"name\": \"icon.bin\", \"rel_path\": \"m.demo_mod/icon.bin\", \"sha256\": \"aa\", \"size\": 8},\n"
        "    {\"kind\": \"elf\", \"name\": \"module.elf\", \"rel_path\": \"m.demo_mod/module.elf\", \"sha256\": \"bb\", \"size\": 11},\n"
        "    {\"kind\": \"cmi\", \"name\": \"" TARGET_ID ".cmi\", \"rel_path\": \"m.demo_mod/" TARGET_ID ".cmi\", \"sha256\": \"cc\", \"size\": 9}\n"
        "  ],\n"
        "  \"module_id\": \"demo_mod\",\n"
        "  \"schema\": 1,\n"
        "  \"staging_dir\": \"/data/mass\",\n"
        "  \"target_id\": \"" TARGET_ID "\",\n"
        "  \"total_bytes\": 28,\n"
        "  \"version\": \"1.2.3\"\n"
        "}\n";
    const char *elf_data = "ELF_PAYLOAD";
    const char *cmi_data = "CMI_BYTES";
    const char *icon_data = "ICONDATA";
    const char *shasums = "aa  m.demo_mod/icon.bin\n";
    const char *store_files_in = "icon.bin\n";

    /* Validator checks for MASS bundle filenames */
    assert(is_safe_mass_filename("demo_mod-1.2.3.mass.tar"));
    assert(!is_safe_mass_filename("../evil.mass.tar"));
    assert(!is_safe_mass_filename("sub/mod.mass.tar"));
    assert(!is_safe_mass_filename("demo_mod.mass.tar.part"));
    assert(!is_safe_mass_filename("demo_mod.mass.tar.tmp"));
    assert(!is_safe_mass_filename(""));

    mass_mode = 1;
    mock_mass_path = MASS_DIR_PREFIX "demo_mod-1.2.3.mass.tar";

    /* 1. Invalid bundle filenames rejected cleanly */
    const char *bad_cmds[] = {
        "mass_install ../evil.mass.tar\n",
        "mass_install a/b.mass.tar\n",
        "mass_install demo_mod.mass.tar.part\n",
        "mass_install demo_mod.mass.tar.tmp\n",
        "mass_install \n",
    };
    for (uint32_t i = 0; i < sizeof(bad_cmds) / sizeof(bad_cmds[0]); ++i) {
        reset_vfs();
        command_count = 0;
        cmd_input = bad_cmds[i];
        process_install_cmd();
        assert(command_count == 0);
        assert(strstr(g_json_buf, "\"last_ok\":false"));
        assert(strstr(g_json_buf, "\"last_rc\":-1"));
        assert(strstr(g_json_buf, "\"last_msg\":\"invalid_cmd\""));
        assert_no_extracted_files();
    }

    /* 2. Valid MASS USTAR bundle */
    reset_vfs();
    memset(archive, 0, sizeof(archive));
    uint32_t off = 0u;
    off = append_tar_entry(archive, off, sizeof(archive), "manifest.json", '0',
                           (const uint8_t *)manifest_v1, (uint32_t)strlen(manifest_v1));
    off = append_tar_entry(archive, off, sizeof(archive), "SHA256SUMS", '0',
                           (const uint8_t *)shasums, (uint32_t)strlen(shasums));
    off = append_tar_entry(archive, off, sizeof(archive), "m.demo_mod/.store_files", '0',
                           (const uint8_t *)store_files_in, (uint32_t)strlen(store_files_in));
    off = append_tar_entry(archive, off, sizeof(archive), "m.demo_mod/icon.bin", '0',
                           (const uint8_t *)icon_data, (uint32_t)strlen(icon_data));
    off = append_tar_entry(archive, off, sizeof(archive), "m.demo_mod/module.elf", '0',
                           (const uint8_t *)elf_data, (uint32_t)strlen(elf_data));
    off = append_tar_entry(archive, off, sizeof(archive), "m.demo_mod/" TARGET_ID ".cmi", '0',
                           (const uint8_t *)cmi_data, (uint32_t)strlen(cmi_data));
    archive_len = finish_tar(archive, off, sizeof(archive));

    command_count = 0;
    results[CMD_INSTALL] = RESULT_COMPLETED;
    results[CMD_ENABLE] = RESULT_COMPLETED;
    results[CMD_ACTIVATE] = RESULT_COMPLETED;
    results[CMD_NATIVE_STAGE] = RESULT_COMPLETED;
    cmd_input = "mass_install demo_mod-1.2.3.mass.tar\n";
    process_install_cmd();

    assert_vfile_eq(CANOPUS_DIR "/m.demo_mod/module.elf", elf_data);
    assert_vfile_eq(CANOPUS_DIR "/m.demo_mod/" TARGET_ID ".cmi", cmi_data);
    assert_vfile_eq(CANOPUS_DIR "/m.demo_mod/icon.bin", icon_data);
    assert_vfile_eq(CANOPUS_DIR "/m.demo_mod/.store_files",
                    "icon.bin\nmodule.elf\n" TARGET_ID ".cmi\n");
    assert_vfile_eq(INBOX_DIR "demo_mod.ko.next", elf_data);
    assert_vfile_eq(INBOX_DIR "demo_mod.cmi.next", cmi_data);

    assert(command_count == 5);
    assert(commands[0] == CMD_INSTALL);
    assert(commands[1] == CMD_ENABLE);
    assert(commands[2] == CMD_ACTIVATE);
    assert(commands[3] == CMD_NATIVE_STAGE);
    assert(commands[4] == CMD_NATIVE_STAGE);
    assert(find_installed_idx("demo_mod") >= 0);
    assert(was_unlinked(MASS_DIR_PREFIX "demo_mod-1.2.3.mass.tar"));

    int db_idx = find_vfile(INSTALLED_DB_PATH);
    assert(db_idx >= 0);
    assert(strstr((const char *)vfiles[db_idx].data, "demo_mod 1.2.3\n"));
    assert(strstr(g_json_buf, "\"last_id\":\"demo_mod\""));
    assert(strstr(g_json_buf, "\"last_ver\":\"1.2.3\""));
    assert(strstr(g_json_buf, "\"last_ok\":true"));
    assert(strstr(g_json_buf, "\"last_msg\":\"installed\""));

    /* 3. Malicious path traversal entry (../evil) rejected without any writes */
    reset_vfs();
    memset(archive, 0, sizeof(archive));
    off = 0u;
    off = append_tar_entry(archive, off, sizeof(archive), "manifest.json", '0',
                           (const uint8_t *)manifest_v1, (uint32_t)strlen(manifest_v1));
    off = append_tar_entry(archive, off, sizeof(archive), "m.demo_mod/module.elf", '0',
                           (const uint8_t *)elf_data, (uint32_t)strlen(elf_data));
    off = append_tar_entry(archive, off, sizeof(archive), "../evil", '0',
                           (const uint8_t *)"BAD", 3u);
    archive_len = finish_tar(archive, off, sizeof(archive));

    command_count = 0;
    process_install_cmd();
    assert(command_count == 0);
    assert(strstr(g_json_buf, "\"last_ok\":false"));
    assert(strstr(g_json_buf, "\"last_msg\":\"mass_unpack_failed\""));
    assert_no_extracted_files();

    /* 4. Wrong module prefix (m.other_mod/module.elf) rejected without any writes */
    reset_vfs();
    memset(archive, 0, sizeof(archive));
    off = 0u;
    off = append_tar_entry(archive, off, sizeof(archive), "manifest.json", '0',
                           (const uint8_t *)manifest_v1, (uint32_t)strlen(manifest_v1));
    off = append_tar_entry(archive, off, sizeof(archive), "m.other_mod/module.elf", '0',
                           (const uint8_t *)elf_data, (uint32_t)strlen(elf_data));
    archive_len = finish_tar(archive, off, sizeof(archive));

    command_count = 0;
    process_install_cmd();
    assert(command_count == 0);
    assert(strstr(g_json_buf, "\"last_ok\":false"));
    assert(strstr(g_json_buf, "\"last_msg\":\"mass_unpack_failed\""));
    assert_no_extracted_files();

    /* 5. Symlink entry rejected without any writes */
    reset_vfs();
    memset(archive, 0, sizeof(archive));
    off = 0u;
    off = append_tar_entry(archive, off, sizeof(archive), "manifest.json", '0',
                           (const uint8_t *)manifest_v1, (uint32_t)strlen(manifest_v1));
    off = append_tar_entry(archive, off, sizeof(archive), "m.demo_mod/link.bin", '2',
                           NULL, 0u);
    archive_len = finish_tar(archive, off, sizeof(archive));

    command_count = 0;
    process_install_cmd();
    assert(command_count == 0);
    assert(strstr(g_json_buf, "\"last_ok\":false"));
    assert(strstr(g_json_buf, "\"last_msg\":\"mass_unpack_failed\""));
    assert_no_extracted_files();

    /* 6. Unsupported manifest schema (schema: 2) rejected */
    const char *manifest_v2 =
        "{\"schema\":2,\"module_id\":\"demo_mod\",\"version\":\"1.2.3\"}\n";
    reset_vfs();
    memset(archive, 0, sizeof(archive));
    off = 0u;
    off = append_tar_entry(archive, off, sizeof(archive), "manifest.json", '0',
                           (const uint8_t *)manifest_v2, (uint32_t)strlen(manifest_v2));
    archive_len = finish_tar(archive, off, sizeof(archive));

    command_count = 0;
    process_install_cmd();
    assert(command_count == 0);
    assert(strstr(g_json_buf, "\"last_ok\":false"));
    assert(strstr(g_json_buf, "\"last_msg\":\"mass_unpack_failed\""));
    assert_no_extracted_files();

    mass_mode = 0;
    mock_mass_path = NULL;
    archive_len = 2560u;
}

static void seed_vfile_bytes(const char *path, const uint8_t *data, uint32_t len) {
    int idx = find_vfile(path);
    if (idx < 0) {
        for (int i = 0; i < MAX_VFILES; ++i) {
            if (!vfiles[i].used) {
                idx = i;
                vfiles[i].used = 1;
                c_strcpy_n(vfiles[i].path, sizeof(vfiles[i].path), path);
                break;
            }
        }
    }
    assert(idx >= 0 && len <= MAX_VFILE_DATA);
    memcpy(vfiles[idx].data, data, len);
    vfiles[idx].len = len;
}

static void test_ota_stage_and_clear(void) {
    /* 1) Verify FIPS 180-4 SHA-256 test vector ("abc") */
    struct bridge_sha256_ctx ctx;
    char hex[65];
    bridge_sha256_init(&ctx);
    bridge_sha256_update(&ctx, (const uint8_t *)"abc", 3u);
    bridge_sha256_final_hex(&ctx, hex);
    assert(c_streq(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));

    /* 2) Prepare VFS with /quickapp/.fw_version and a valid synthetic ZIP payload */
    mass_mode = 1;
    reset_vfs();
    g_fw_ver_loaded = 0;
    const char *fw_txt = "tag=v2.0.9\nvariant=os4\n";
    seed_vfile_bytes(FW_VERSION_PATH, (const uint8_t *)fw_txt, (uint32_t)strlen(fw_txt));
    const char *rev_txt = "abcdef1234567890\n";
    seed_vfile_bytes(FW_ROM_REV_PATH, (const uint8_t *)rev_txt, (uint32_t)strlen(rev_txt));

    const uint8_t zip_payload[] = {0x50, 0x4b, 0x03, 0x04, 0x14, 0x00, 0x00, 0x00, 'O', 'T', 'A', '!'};
    bridge_sha256_init(&ctx);
    bridge_sha256_update(&ctx, zip_payload, (uint32_t)sizeof(zip_payload));
    bridge_sha256_final_hex(&ctx, hex);

    /* 2a) Reject bad SHA-256 without creating /data/ota/ota.zip */
    seed_vfile_bytes(STAGE_DIR "ota_stage.zip", zip_payload, (uint32_t)sizeof(zip_payload));
    cmd_input = "ota_stage req101 0000000000000000000000000000000000000000000000000000000000000000 12 ota_stage.zip\n";
    process_install_cmd();
    assert(strstr(g_json_buf, "\"last_msg\":\"ota_sha_mismatch\""));
    assert(strstr(g_json_buf, "\"last_ver\":\"req101\""));
    assert(strstr(g_json_buf, "\"fw_tag\":\"v2.0.9\""));
    assert(strstr(g_json_buf, "\"fw_variant\":\"os4\""));
    assert(strstr(g_json_buf, "\"ota_staged\":false"));
    assert(find_vfile(OTA_ZIP_PATH) < 0);
    assert(was_unlinked(STAGE_DIR "ota_stage.zip"));

    /* 2b) Reject non-ZIP magic */
    const uint8_t bad_zip[] = {'N', 'O', 'T', 'Z', 'I', 'P', '1', '2'};
    seed_vfile_bytes(STAGE_DIR "ota_stage.zip", bad_zip, (uint32_t)sizeof(bad_zip));
    cmd_input = "ota_stage req102 0000000000000000000000000000000000000000000000000000000000000000 8 ota_stage.zip\n";
    process_install_cmd();
    assert(strstr(g_json_buf, "\"last_msg\":\"ota_bad_zip\""));

    /* 2c) Accept valid ZIP + matching SHA-256 and stage into /data/ota/ota.zip */
    char ok_cmd[160];
    snprintf(ok_cmd, sizeof(ok_cmd), "ota_stage req103 %s %u ota_stage.zip\n", hex, (unsigned)sizeof(zip_payload));
    seed_vfile_bytes(STAGE_DIR "ota_stage.zip", zip_payload, (uint32_t)sizeof(zip_payload));
    cmd_input = ok_cmd;
    process_install_cmd();
    assert(strstr(g_json_buf, "\"last_msg\":\"ota_staged_reboot\""));
    assert(strstr(g_json_buf, "\"last_ver\":\"req103\""));
    assert(strstr(g_json_buf, "\"reboot_required\":true"));
    assert(strstr(g_json_buf, "\"ota_staged\":true"));
    int ota_idx = find_vfile(OTA_ZIP_PATH);
    assert(ota_idx >= 0 && vfiles[ota_idx].len == sizeof(zip_payload));
    assert(memcmp(vfiles[ota_idx].data, zip_payload, sizeof(zip_payload)) == 0);

    /* 2d) ota_clear removes /data/ota/ota.zip and flips ota_staged to false */
    cmd_input = "ota_clear\n";
    process_install_cmd();
    assert(strstr(g_json_buf, "\"last_msg\":\"ota_cleared\""));
    assert(strstr(g_json_buf, "\"ota_staged\":false"));
    assert(was_unlinked(OTA_ZIP_PATH));

    mass_mode = 0;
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
    test_mass_install();
    test_ota_stage_and_clear();
    printf("test_store_bridge: all tests passed\n");
    return 0;
}
