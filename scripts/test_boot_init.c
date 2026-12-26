/* Host-only boot initializer tests. No watch, WASM runtime or filesystem access. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define open mock_open
#define read mock_read
#define write mock_write
#define close mock_close
#define main boot_init_main
#include "../debug_bridge/cpc_boot_init.c"
#undef main

static const char *mock_db_in;
static unsigned mock_db_off;
static char mock_db_bak[UNINSTALL_DB_BUF_CAP];
static char mock_db_written[UNINSTALL_DB_BUF_CAP];
static unsigned mock_bak_writes, mock_db_writes;

int mock_open(const char *path, int flags, void *mode) {
    (void)mode;
    if (strcmp(path, UNINSTALL_DB_PATH) == 0 && (flags & O_WRONLY)) {
        mock_db_written[0] = '\0';
        mock_db_writes++;
        return 21;
    }
    if (strcmp(path, UNINSTALL_DB_BAK_PATH) == 0 && (flags & O_WRONLY)) {
        mock_db_bak[0] = '\0';
        mock_bak_writes++;
        return 22;
    }
    if (strcmp(path, UNINSTALL_DB_PATH) == 0 && mock_db_in != NULL) {
        mock_db_off = 0;
        return 20;
    }
    return -1;
}

int mock_read(int fd, void *buf, uint32_t count) {
    if (fd == 20 && mock_db_in != NULL) {
        uint32_t len = (uint32_t)strlen(mock_db_in);
        if (mock_db_off >= len) return 0;
        uint32_t rem = len - mock_db_off;
        if (rem > count) rem = count;
        memcpy(buf, mock_db_in + mock_db_off, rem);
        mock_db_off += rem;
        return (int)rem;
    }
    return 0;
}

int mock_write(int fd, const void *buf, uint32_t count) {
    if (fd == 21 && count < sizeof(mock_db_written)) {
        memcpy(mock_db_written, buf, count);
        mock_db_written[count] = '\0';
    } else if (fd == 22 && count < sizeof(mock_db_bak)) {
        memcpy(mock_db_bak, buf, count);
        mock_db_bak[count] = '\0';
    }
    return (int)count;
}

int mock_close(int fd) {
    (void)fd;
    return 0;
}

static void check_strip(const char *input, int expected_rc, const char *expected_out) {
    char out[UNINSTALL_DB_BUF_CAP];
    uint32_t out_len = 0;
    memset(out, 0xAA, sizeof(out));
    int rc = strip_manager_from_json(input, (uint32_t)strlen(input), out, &out_len);
    assert(rc == expected_rc);
    if (expected_rc == 1) {
        assert(out_len == strlen(expected_out));
        assert(strcmp(out, expected_out) == 0);
    }
}

static void test_strip_manager_from_json(void) {
    /* Absent */
    check_strip("[]", 0, NULL);
    check_strip("[{\"pkg\":\"com.example.app\"}]", 0, NULL);
    check_strip("[\"com.example.a\",\"com.example.b\"]", 0, NULL);

    /* Object array: first, middle, last, sole */
    check_strip(
        "[{\"pkg\":\"com.canopus.manager\",\"ts\":1},{\"pkg\":\"com.other\",\"ts\":2}]",
        1,
        "[{\"pkg\":\"com.other\",\"ts\":2}]");
    check_strip(
        "[{\"pkg\":\"com.a\"},{\"pkg\":\"com.canopus.manager\"},{\"pkg\":\"com.b\"}]",
        1,
        "[{\"pkg\":\"com.a\"},{\"pkg\":\"com.b\"}]");
    check_strip(
        "[{\"pkg\":\"com.a\"},{\"pkg\":\"com.canopus.manager\"}]",
        1,
        "[{\"pkg\":\"com.a\"}]");
    check_strip(
        "[{\"pkg\":\"com.canopus.manager\"}]",
        1,
        "[]");

    /* String array: first, middle, last, sole */
    check_strip(
        "[\"com.canopus.manager\",\"com.other\"]",
        1,
        "[\"com.other\"]");
    check_strip(
        "[\"com.a\",\"com.canopus.manager\",\"com.b\"]",
        1,
        "[\"com.a\",\"com.b\"]");
    check_strip(
        "[\"com.a\",\"com.canopus.manager\"]",
        1,
        "[\"com.a\"]");
    check_strip(
        "[\"com.canopus.manager\"]",
        1,
        "[]");

    /* Pretty-printed whitespace around trailing comma */
    check_strip(
        "[\n  {\"pkg\":\"com.canopus.manager\"} ,\n  {\"pkg\":\"com.other\"}\n]",
        1,
        "[\n  \n  {\"pkg\":\"com.other\"}\n]");

    /* Malformed JSON: unclosed enclosing object */
    check_strip("[{\"pkg\":\"com.canopus.manager\"", -1, NULL);
}

static void test_guard_uninstall_db(void) {
    /* Absent file: no writes */
    mock_db_in = NULL;
    mock_bak_writes = mock_db_writes = 0;
    guard_uninstall_db();
    assert(mock_bak_writes == 0 && mock_db_writes == 0);

    /* Clean file: no writes */
    mock_db_in = "[{\"pkg\":\"com.other\"}]";
    mock_bak_writes = mock_db_writes = 0;
    guard_uninstall_db();
    assert(mock_bak_writes == 0 && mock_db_writes == 0);

    /* Unrecognized / malformed file: no writes */
    mock_db_in = "[{\"pkg\":\"com.canopus.manager\"";
    mock_bak_writes = mock_db_writes = 0;
    guard_uninstall_db();
    assert(mock_bak_writes == 0 && mock_db_writes == 0);

    /* Manager present: backup original and write stripped copy */
    mock_db_in = "[{\"pkg\":\"com.a\"},{\"pkg\":\"com.canopus.manager\"}]";
    mock_bak_writes = mock_db_writes = 0;
    guard_uninstall_db();
    assert(mock_bak_writes == 1 && mock_db_writes == 1);
    assert(strcmp(mock_db_bak, mock_db_in) == 0);
    assert(strcmp(mock_db_written, "[{\"pkg\":\"com.a\"}]") == 0);
}

int main(void) {
    test_strip_manager_from_json();
    test_guard_uninstall_db();
    printf("test_boot_init: all tests passed\n");
    return 0;
}
