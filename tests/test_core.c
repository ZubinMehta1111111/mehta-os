#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

#include "types.h"
#include "kstring.h"
#include "mm.h"
#include "proc.h"
#include "vfs.h"
#include "frontend_abi.h"
#include "ai.h"

static uint32_t mock_uptime_ms(void) { return 12345; }
static uint32_t mock_ticks(void)     { return 1234; }

static void test_mm(void) {
    printf("[TEST] mm: heap allocator, coalescing, double-free, OOM...\n");
    static uint8_t buf[4096];
    mm_init_buffer(buf, sizeof(buf));

    mem_stats_t s0;
    mm_get_stats(&s0);
    assert(s0.total_bytes == 4096);
    assert(s0.active_allocs == 0);
    assert(s0.block_count == 1);

    assert(kmalloc(0) == NULL);

    uint8_t *a = (uint8_t *)kmalloc(128);
    uint8_t *b = (uint8_t *)kmalloc(256);
    uint8_t *c = (uint8_t *)kmalloc(512);
    assert(a && b && c);
    memset(a, 0x11, 128);
    memset(b, 0x22, 256);
    memset(c, 0x33, 512);
    assert(a[0] == 0x11 && a[127] == 0x11);
    assert(b[0] == 0x22 && b[255] == 0x22);
    assert(c[0] == 0x33 && c[511] == 0x33);

    /* OOM must return NULL without panicking */
    assert(kmalloc(100000) == NULL);

    /* Invalid frees: NULL, stack pointer, interior pointer */
    int stack_var = 42;
    assert(kfree(NULL) == false);
    assert(kfree(&stack_var) == false);
    assert(kfree(a + 8) == false);

    /* Free and double-free detection */
    assert(kfree(b) == true);
    assert(kfree(b) == false);

    /* Coalescing back to 1 block when all freed */
    assert(kfree(a) == true);
    assert(kfree(c) == true);

    mem_stats_t s1;
    mm_get_stats(&s1);
    assert(s1.active_allocs == 0);
    assert(s1.total_allocs == 3);
    assert(s1.total_frees == 3);
    assert(s1.invalid_frees == 4);
    assert(s1.block_count == 1);

    /* Re-allocate nearly the entire heap after coalescing */
    void *big = kmalloc(3800);
    assert(big != NULL);
    assert(kfree(big) == true);
    printf("  PASS: mm\n");
}

static void test_proc(void) {
    printf("[TEST] proc: task table, spawn, tick, kill, PID 1 guard...\n");
    proc_init();
    assert(proc_count() == 3);

    proc_tick();
    proc_tick();

    proc_info_t list[PROC_MAX_TASKS];
    size_t n = proc_list(list, PROC_MAX_TASKS);
    assert(n == 3);
    assert(list[0].pid == 1 && strcmp(list[0].name, "init") == 0 && list[0].ticks == 2);
    assert(list[1].pid == 2 && strcmp(list[1].name, "shell") == 0 && list[1].ticks == 2);
    assert(list[2].pid == 3 && strcmp(list[2].name, "sysmon") == 0 && list[2].ticks == 0);

    assert(proc_kill(1) == false);
    assert(proc_kill(9999) == false);

    int32_t pid = proc_spawn("worker", PROC_READY, 4);
    assert(pid > 3);
    assert(proc_count() == 4);
    assert(proc_kill((uint32_t)pid) == true);
    assert(proc_count() == 3);

    assert(proc_spawn("", PROC_READY, 1) == -1);
    assert(proc_spawn(NULL, PROC_READY, 1) == -1);

    int spawned = 0;
    while (proc_spawn("fill", PROC_SLEEPING, 5) > 0) spawned++;
    assert(proc_count() == PROC_MAX_TASKS);
    assert(spawned == PROC_MAX_TASKS - 3);
    assert(proc_spawn("overflow", PROC_READY, 5) == -1);
    printf("  PASS: proc\n");
}

static void test_vfs(void) {
    printf("[TEST] vfs: CRUD, error codes, traversal & bounds checks...\n");
    vfs_init();

    char buf[VFS_DATA_MAX];
    size_t len = 0;
    assert(vfs_read("/etc/version", buf, sizeof(buf), &len) == VFS_OK);
    assert(strstr(buf, "Mehta OS") != NULL);

    /* Path traversal & invalid path rejection */
    assert(vfs_read("etc/version", buf, sizeof(buf), &len) == VFS_ERR_INVALID);
    assert(vfs_read("/etc/../etc/version", buf, sizeof(buf), &len) == VFS_ERR_INVALID);
    assert(vfs_read("/etc/./version", buf, sizeof(buf), &len) == VFS_ERR_INVALID);
    assert(vfs_read("/etc//version", buf, sizeof(buf), &len) == VFS_ERR_INVALID);
    assert(vfs_mkdir("/../escape") == VFS_ERR_INVALID);

    /* Overlong path rejection */
    char longpath[VFS_PATH_MAX + 16];
    longpath[0] = '/';
    memset(longpath + 1, 'a', sizeof(longpath) - 2);
    longpath[sizeof(longpath) - 1] = '\0';
    assert(vfs_mkdir(longpath) == VFS_ERR_INVALID);
    assert(vfs_write(longpath, "x", 1) == VFS_ERR_INVALID);

    /* Directory & file CRUD */
    assert(vfs_mkdir("/home/zubin") == VFS_OK);
    assert(vfs_mkdir("/home/zubin") == VFS_ERR_EXISTS);
    assert(vfs_mkdir("/missing/sub") == VFS_ERR_NOTFOUND);

    assert(vfs_write("/home/zubin/note.txt", "hello world", 11) == VFS_OK);
    assert(vfs_read("/home/zubin/note.txt", buf, sizeof(buf), &len) == VFS_OK);
    assert(len == 11 && strcmp(buf, "hello world") == 0);

    assert(vfs_write("/home/zubin/note.txt", "updated", 7) == VFS_OK);
    assert(vfs_read("/home/zubin/note.txt", buf, sizeof(buf), &len) == VFS_OK);
    assert(len == 7 && strcmp(buf, "updated") == 0);

    char bigdata[VFS_DATA_MAX + 10];
    memset(bigdata, 'Z', sizeof(bigdata));
    assert(vfs_write("/home/zubin/big.bin", bigdata, VFS_DATA_MAX) == VFS_ERR_TOOBIG);

    assert(vfs_write("/home/zubin", "x", 1) == VFS_ERR_ISDIR);
    assert(vfs_read("/home/zubin", buf, sizeof(buf), &len) == VFS_ERR_ISDIR);
    assert(vfs_rm("/home/zubin") == VFS_ERR_NOTEMPTY);
    assert(vfs_rm("/") == VFS_ERR_INVALID);

    vfs_stat_t st;
    assert(vfs_stat("/home/zubin/note.txt", &st) == VFS_OK);
    assert(st.type == VFS_FILE && st.size == 7);

    vfs_stat_t entries[16];
    int n = vfs_ls("/home/zubin", entries, 16);
    assert(n == 1 && strcmp(entries[0].path, "/home/zubin/note.txt") == 0);
    assert(vfs_ls("/home/zubin/note.txt", entries, 16) == VFS_ERR_NOTDIR);

    assert(vfs_rm("/home/zubin/note.txt") == VFS_OK);
    assert(vfs_rm("/home/zubin") == VFS_OK);
    assert(vfs_stat("/home/zubin", &st) == VFS_ERR_NOTFOUND);
    printf("  PASS: vfs\n");
}

static void test_abi(void) {
    printf("[TEST] frontend_abi: NDJSON responses & error codes...\n");
    mm_init();
    proc_init();
    vfs_init();
    abi_context_t ctx = { mock_uptime_ms, mock_ticks };
    abi_init(&ctx);

    char resp[ABI_MAX_RESP];

    abi_handle_command("ping", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":true") != NULL);
    assert(strstr(resp, "\"pong\":true") != NULL);

    abi_handle_command("status", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":true") != NULL);
    assert(strstr(resp, "\"os\":\"Mehta OS\"") != NULL);
    assert(strstr(resp, "\"uptime_ms\":12345") != NULL);

    abi_handle_command("mem", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":true") != NULL);
    assert(strstr(resp, "\"total\":") != NULL);

    abi_handle_command("ps", resp, sizeof(resp));
    assert(strstr(resp, "\"name\":\"init\"") != NULL);

    abi_handle_command("write /tmp/abi.txt hello_abi", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":true") != NULL);

    abi_handle_command("cat /tmp/abi.txt", resp, sizeof(resp));
    assert(strstr(resp, "\"content\":\"hello_abi\"") != NULL);

    abi_handle_command("rm /tmp/abi.txt", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":true") != NULL);

    abi_handle_command("cat /no_such_file", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":false") != NULL);
    assert(strstr(resp, "\"code\":\"ENOENT\"") != NULL);

    abi_handle_command("cat /etc/../etc/motd", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":false") != NULL);
    assert(strstr(resp, "\"code\":\"EINVAL\"") != NULL);

    abi_handle_command("bogus_cmd", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":false") != NULL);
    assert(strstr(resp, "\"code\":\"EINVAL\"") != NULL);

    abi_handle_command("events", resp, sizeof(resp));
    assert(strstr(resp, "\"kind\":\"boot\"") != NULL);
    assert(strstr(resp, "\"kind\":\"vfs.write\"") != NULL);
    printf("  PASS: frontend_abi\n");
}


static void test_abi_v11(void) {
    printf("[TEST] frontend_abi_v11: spawn/kill, multiline write, 1023B cat, storage, hardening...\n");
    mm_init();
    proc_init();
    vfs_init();
    abi_context_t ctx = { mock_uptime_ms, mock_ticks };
    abi_init(&ctx);

    char resp[ABI_MAX_RESP];

    /* Guard against NULL or undersized response buffers */
    assert(abi_handle_command("ping", NULL, sizeof(resp)) == -1);
    assert(abi_handle_command("ping", resp, 32) == -1);
    assert(abi_handle_command(NULL, resp, sizeof(resp)) > 0);
    assert(strstr(resp, "\"code\":\"EINVAL\"") != NULL);

    /* ABI version & capabilities */
    abi_handle_command("status", resp, sizeof(resp));
    assert(strstr(resp, "\"abi\":\"1.3\"") != NULL);
    assert(strstr(resp, "\"capabilities\":") != NULL);
    assert(strstr(resp, "\"spawn\"") != NULL && strstr(resp, "\"storage\"") != NULL);

    /* fmt_err JSON escaping on quotes & backslashes in cmd */
    abi_handle_command("bad\"cmd", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":false") != NULL);
    assert(strstr(resp, "\"cmd\":\"bad\\\"cmd\"") != NULL);
    abi_handle_command("bad\\cmd", resp, sizeof(resp));
    assert(strstr(resp, "\"cmd\":\"bad\\\\cmd\"") != NULL);

    /* Overlong path must return EINVAL (never silently clip) */
    char longcmd[VFS_PATH_MAX + 64];
    strcpy(longcmd, "stat /");
    memset(longcmd + 6, 'a', VFS_PATH_MAX + 16);
    longcmd[6 + VFS_PATH_MAX + 16] = '\0';
    abi_handle_command(longcmd, resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":false") != NULL && strstr(resp, "\"code\":\"EINVAL\"") != NULL);

    /* Protected PIDs 1 & 2 */
    abi_handle_command("ps", resp, sizeof(resp));
    assert(strstr(resp, "\"protected\":true") != NULL);
    abi_handle_command("kill 1", resp, sizeof(resp));
    assert(strstr(resp, "\"code\":\"EPERM\"") != NULL);
    abi_handle_command("kill 2", resp, sizeof(resp));
    assert(strstr(resp, "\"code\":\"EPERM\"") != NULL);

    /* spawn / kill lifecycle + double-kill ENOENT + invalid name */
    abi_handle_command("spawn bad\"name 2", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":false") != NULL && strstr(resp, "\"code\":\"EINVAL\"") != NULL);
    abi_handle_command("spawn worker_u 3", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":true") != NULL && strstr(resp, "\"pid\":4") != NULL);
    abi_handle_command("kill 4", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":true") != NULL);
    abi_handle_command("kill 4", resp, sizeof(resp));
    assert(strstr(resp, "\"code\":\"ENOENT\"") != NULL);

    /* Multiline write unescaping + round-trip cat */
    abi_handle_command("write /tmp/ml.txt a\\nb\\t\\\"q\\\"\\\\z", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":true") != NULL);
    abi_handle_command("cat /tmp/ml.txt", resp, sizeof(resp));
    assert(strstr(resp, "\"content\":\"a\\nb\\t\\\"q\\\"\\\\z\"") != NULL);
    abi_handle_command("rm /tmp/ml.txt", resp, sizeof(resp));

    /* Exact 1023 B write/cat + 1024 B EFBIG */
    char w1023[1060];
    strcpy(w1023, "write /tmp/full.txt ");
    memset(w1023 + 20, 'A', 1023);
    w1023[20 + 1023] = '\0';
    abi_handle_command(w1023, resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":true") != NULL && strstr(resp, "\"bytes\":1023") != NULL);
    abi_handle_command("cat /tmp/full.txt", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":true") != NULL && strstr(resp, "\"size\":1023") != NULL);
    abi_handle_command("rm /tmp/full.txt", resp, sizeof(resp));

    char w1024[1064];
    strcpy(w1024, "write /tmp/over.txt ");
    memset(w1024 + 20, 'B', 1024);
    w1024[20 + 1024] = '\0';
    abi_handle_command(w1024, resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":false") != NULL && strstr(resp, "\"code\":\"EFBIG\"") != NULL);

    /* storage status */
    abi_handle_command("storage", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":true") != NULL && strstr(resp, "\"backend\":\"ramfs\"") != NULL);
    assert(strstr(resp, "\"max_file_bytes\":1023") != NULL);

    /* Event ring wraparound past ABI_MAX_EVENTS */
    for (int i = 0; i < ABI_MAX_EVENTS + 8; i++) {
        abi_handle_command("write /tmp/evwrap.txt x", resp, sizeof(resp));
        assert(strstr(resp, "\"ok\":true") != NULL);
    }
    abi_handle_command("events", resp, sizeof(resp));
    assert(strstr(resp, "\"ok\":true") != NULL && strstr(resp, "\"kind\":\"vfs.write\"") != NULL);
    abi_handle_command("rm /tmp/evwrap.txt", resp, sizeof(resp));

    printf("  PASS: frontend_abi_v11\n");
}


#define MOCK_DISK_SECTORS 256u
static uint8_t g_mock_disk[MOCK_DISK_SECTORS * 512u];

static uint32_t mock_disk_sectors(void) { return MOCK_DISK_SECTORS; }
static bool mock_disk_read(uint32_t lba, uint8_t count, void *buf) {
    if (lba + count > MOCK_DISK_SECTORS) return false;
    memcpy(buf, g_mock_disk + lba * 512u, (size_t)count * 512u);
    return true;
}
static bool mock_disk_write(uint32_t lba, uint8_t count, const void *buf) {
    if (lba + count > MOCK_DISK_SECTORS) return false;
    memcpy(g_mock_disk + lba * 512u, buf, (size_t)count * 512u);
    return true;
}

static void test_vfs_persistence(void) {
    printf("[TEST] vfs_persistence: MehtaFS v1 format, reboot reload, rm persistence, corruption recovery...\n");
    memset(g_mock_disk, 0, sizeof(g_mock_disk));

    static const vfs_block_ops_t mock_ops = {
        .name          = "ata",
        .sector_count  = mock_disk_sectors,
        .read_sectors  = mock_disk_read,
        .write_sectors = mock_disk_write
    };

    /* First boot on blank disk: auto-formats and flips to persistent ata */
    vfs_attach_block_device(&mock_ops);
    vfs_init();
    assert(vfs_is_persistent() == true);
    assert(strcmp(vfs_backend_name(), "ata") == 0);

    char resp[ABI_MAX_RESP];
    abi_handle_command("storage", resp, sizeof(resp));
    assert(strstr(resp, "\"backend\":\"ata\"") != NULL);
    assert(strstr(resp, "\"persistent\":true") != NULL);

    /* Create directory, write multiline file, create & delete temp file */
    assert(vfs_mkdir("/home/docs") == VFS_OK);
    const char *payload = "line1\nline2\tquoted=\"ok\"\n";
    assert(vfs_write("/home/docs/persist.txt", payload, strlen(payload)) == VFS_OK);
    assert(vfs_write("/tmp/ephemeral.txt", "gone", 4) == VFS_OK);
    assert(vfs_rm("/tmp/ephemeral.txt") == VFS_OK);

    /* Simulate reboot: re-run vfs_init() against the same backing disk */
    vfs_init();
    assert(vfs_is_persistent() == true);

    char buf[VFS_DATA_MAX];
    size_t rlen = 0;
    assert(vfs_read("/home/docs/persist.txt", buf, sizeof(buf), &rlen) == VFS_OK);
    assert(rlen == strlen(payload) && strcmp(buf, payload) == 0);
    assert(vfs_read("/tmp/ephemeral.txt", buf, sizeof(buf), &rlen) == VFS_ERR_NOTFOUND);

    /* Corrupt superblock CRC -> clean re-format to defaults without crashing */
    g_mock_disk[0] ^= 0xFFu;
    vfs_init();
    assert(vfs_is_persistent() == true);
    assert(vfs_read("/home/docs/persist.txt", buf, sizeof(buf), &rlen) == VFS_ERR_NOTFOUND);
    assert(vfs_read("/etc/version", buf, sizeof(buf), &rlen) == VFS_OK);

    /* Detach block device -> clean fallback to ramfs */
    vfs_attach_block_device(NULL);
    vfs_init();
    assert(vfs_is_persistent() == false);
    assert(strcmp(vfs_backend_name(), "ramfs") == 0);
    abi_handle_command("storage", resp, sizeof(resp));
    assert(strstr(resp, "\"backend\":\"ramfs\"") != NULL);
    assert(strstr(resp, "\"persistent\":false") != NULL);

    printf("  PASS: vfs_persistence\n");
}


static uint32_t v12_time = 1000;
static int      v12_fail_lba = -1;
static uint32_t v12_written = 0;
static uint32_t v12_calls = 0;
static uint32_t v12_last_lba = 0;
static uint8_t  v12_seen[MOCK_DISK_SECTORS];
static char     v12_resp[ABI_MAX_RESP];

static uint32_t v12_clock(void) { return v12_time; }

static bool v12_write(uint32_t lba, uint8_t count, const void *buf) {
    v12_calls++;
    if (v12_fail_lba >= 0 && (uint32_t)v12_fail_lba == lba) return false;
    if (!mock_disk_write(lba, count, buf)) return false;
    v12_written += count;
    v12_last_lba = lba;
    for (uint32_t i = 0; i < count; i++) v12_seen[lba + i]++;
    return true;
}

static const vfs_block_ops_t v12_ops = {
    .name = "ata",
    .sector_count = mock_disk_sectors,
    .read_sectors = mock_disk_read,
    .write_sectors = v12_write
};

static void v12_cmd(const char *cmd) {
    assert(abi_handle_command(cmd, v12_resp, sizeof(v12_resp)) > 0);
    assert(strstr(v12_resp, "\"abi\":\"1.3\"") != NULL);

    /* Verify that every response has balanced JSON objects and arrays. */
    char stack[32];
    size_t depth = 0;
    bool quoted = false, escaped = false;
    for (const char *c = v12_resp; *c; c++) {
        if (quoted) {
            if (escaped) escaped = false;
            else if (*c == '\\') escaped = true;
            else if (*c == '"') quoted = false;
        } else if (*c == '"') {
            quoted = true;
        } else if (*c == '{' || *c == '[') {
            assert(depth < sizeof(stack));
            stack[depth++] = *c;
        } else if (*c == '}' || *c == ']') {
            assert(depth > 0);
            char open = stack[--depth];
            assert((*c == '}' && open == '{') || (*c == ']' && open == '['));
        }
    }
    assert(depth == 0 && !quoted);
}

static void v12_expect(const char *text) {
    if (!strstr(v12_resp, text)) {
        fprintf(stderr, "Expected %s in %s\n", text, v12_resp);
        assert(0);
    }
}

static void v12_reset_counts(void) {
    v12_written = 0;
    v12_calls = 0;
    v12_last_lba = 999;
    memset(v12_seen, 0, sizeof(v12_seen));
}

static uint32_t v12_disk_generation(void) {
    uint32_t gen;
    memcpy(&gen, g_mock_disk + 12, sizeof(gen));
    return gen;
}

static void v12_expect_dirty(void) {
    v12_cmd("storage");
    v12_expect("\"backend\":\"ata\"");
    v12_expect("\"dirty\":true");
    v12_expect("\"last_error\":\"EIO\"");
    v12_cmd("status");
    v12_expect("\"storage\":{\"backend\":\"ata\",\"persistent\":true,\"dirty\":true}");
}

static void test_abi_v12(void) {
    printf("[TEST] frontend_abi_v12: persistence status, full sync, ramfs no-op, EIO recovery...\n");
    abi_context_t ctx = { v12_clock, mock_ticks };
    abi_init(&ctx);
    v12_fail_lba = -1;
    v12_time = 1000;

    /* No disk: ramfs and graceful no-op */
    vfs_attach_block_device(NULL);
    vfs_init();
    v12_reset_counts();
    v12_cmd("status");
    v12_expect("\"capabilities\":[\"spawn\",\"kill\",\"write_unescape\",\"cat_1024\",\"storage\",\"sync\",\"ai\"]");
    v12_expect("\"storage\":{\"backend\":\"ramfs\",\"persistent\":false,\"dirty\":false}");
    v12_cmd("storage");
    v12_expect("\"backend\":\"ramfs\",\"persistent\":false,\"writable\":true");
    v12_expect("\"nodes_used\":");
    v12_expect("\"nodes_max\":48");
    v12_expect("\"bytes_used\":");
    v12_expect("\"max_file_bytes\":1023");
    v12_expect("\"fs\":\"ramfs\",\"generation\":0,\"dirty\":false,\"last_sync_ms\":0,\"sectors_total\":0,\"last_error\":\"\"");
    v12_cmd("sync");
    assert(strcmp(v12_resp,
        "{\"ok\":true,\"abi\":\"1.3\",\"cmd\":\"sync\",\"data\":{\"backend\":\"ramfs\",\"flushed\":false,\"generation\":0,\"sectors_written\":0,\"sync_ms\":0}}") == 0);
    v12_cmd("events");
    v12_expect("\"kind\":\"vfs.sync\",\"detail\":\"ramfs\"");
    assert(v12_calls == 0);

    /* ATA: initial state */
    memset(g_mock_disk, 0, sizeof(g_mock_disk));
    memset(g_mock_disk + 145u * 512u, 0xA5, (MOCK_DISK_SECTORS - 145u) * 512u);
    vfs_attach_block_device(&v12_ops);
    vfs_init();
    v12_cmd("status");
    v12_expect("\"storage\":{\"backend\":\"ata\",\"persistent\":true,\"dirty\":false}");
    v12_cmd("storage");
    v12_expect("\"backend\":\"ata\",\"persistent\":true,\"writable\":true");
    v12_expect("\"nodes_used\":");
    v12_expect("\"nodes_max\":48");
    v12_expect("\"bytes_used\":");
    v12_expect("\"max_file_bytes\":1023");
    v12_expect("\"fs\":\"mehtafs-v1\",\"generation\":1,\"dirty\":false,\"last_sync_ms\":0,\"sectors_total\":145,\"last_error\":\"\"");

    /* Write-through mutations record the injected clock */
    vfs_stats_t st;
    v12_time = 1100;
    assert(vfs_mkdir("/home/v12") == VFS_OK);
    vfs_get_stats(&st);
    assert(st.last_sync_ms == 1100);
    v12_time = 1200;
    assert(vfs_write("/home/v12/file", "saved", 5) == VFS_OK);
    vfs_get_stats(&st);
    assert(st.last_sync_ms == 1200);
    v12_time = 1300;
    assert(vfs_rm("/home/v12/file") == VFS_OK);
    vfs_get_stats(&st);
    assert(st.last_sync_ms == 1300);
    assert(vfs_write("/home/v12/file", "saved", 5) == VFS_OK);

    /* Invalid arguments must not write */
    v12_reset_counts();
    v12_cmd("sync extra");
    v12_expect("\"ok\":false");
    v12_expect("\"code\":\"EINVAL\"");
    assert(v12_calls == 0);

    /* Full sync writes every slot exactly once, then the superblock */
    uint32_t before = v12_disk_generation();
    v12_time = 2000;
    v12_cmd("sync");
    char expected[256];
    snprintf(expected, sizeof(expected),
             "{\"ok\":true,\"abi\":\"1.3\",\"cmd\":\"sync\",\"data\":{\"backend\":\"ata\",\"flushed\":true,\"generation\":%u,\"sectors_written\":145,\"sync_ms\":2000}}",
             (unsigned)(before + 1u));
    assert(strcmp(v12_resp, expected) == 0);
    assert(v12_written == 145 && v12_last_lba == 0);
    for (uint32_t i = 0; i < 145; i++) assert(v12_seen[i] == 1);
    for (size_t i = 145u * 512u; i < sizeof(g_mock_disk); i++) assert(g_mock_disk[i] == 0xA5);
    assert(v12_disk_generation() == before + 1u);
    v12_cmd("storage");
    v12_expect("\"dirty\":false,\"last_sync_ms\":2000,\"sectors_total\":145,\"last_error\":\"\"");
    v12_cmd("events");
    v12_expect("\"kind\":\"vfs.sync\",\"detail\":\"ata\"");

    /* Reload preserves generation and data, but resets per-boot timestamp */
    vfs_init();
    vfs_get_stats(&st);
    assert(st.persistent && st.generation == before + 1u && st.last_sync_ms == 0);
    char data[32];
    size_t len = 0;
    assert(vfs_read("/home/v12/file", data, sizeof(data), &len) == VFS_OK);
    assert(strcmp(data, "saved") == 0);

    /* Failures on the first node, last node, and superblock */
    const int fail_points[] = { 1, 142, 0 };
    for (size_t i = 0; i < sizeof(fail_points) / sizeof(fail_points[0]); i++) {
        v12_time = 3000 + (uint32_t)i;
        v12_cmd("sync");
        v12_expect("\"ok\":true");
        vfs_stats_t clean;
        vfs_get_stats(&clean);

        v12_fail_lba = fail_points[i];
        v12_time = 4000 + (uint32_t)i;
        v12_cmd("sync");
        assert(strcmp(v12_resp,
            "{\"ok\":false,\"abi\":\"1.3\",\"cmd\":\"sync\",\"error\":{\"code\":\"EIO\",\"message\":\"disk sync failed\"}}") == 0);
        v12_expect_dirty();
        vfs_get_stats(&st);
        assert(st.generation == clean.generation);
        assert(st.last_sync_ms == clean.last_sync_ms);

        /* A retry while the disk is still failing remains an error */
        v12_cmd("sync");
        v12_expect("\"code\":\"EIO\"");
        v12_fail_lba = -1;
        v12_time = 5000 + (uint32_t)i;
        v12_cmd("sync");
        v12_expect("\"flushed\":true");
        vfs_get_stats(&st);
        assert(!st.dirty && strcmp(st.last_error, "") == 0);
        assert(st.generation == clean.generation + 1u && st.last_sync_ms == v12_time);
    }

    /* Failed write-through mutations are reported and recovered by a full write */
    const char *mutations[] = { "write /home/v12/file changed", "mkdir /home/v12/sub", "rm /home/v12/sub" };
    for (size_t i = 0; i < sizeof(mutations) / sizeof(mutations[0]); i++) {
        v12_fail_lba = 0;
        v12_cmd(mutations[i]);
        v12_expect("\"ok\":true"); /* in-memory mutation still succeeds */
        v12_expect_dirty();
        v12_fail_lba = -1;
        v12_reset_counts();
        if (i == 0) {
            v12_cmd("write /home/v12/other x");
            assert(v12_written == 145);
        } else {
            v12_cmd("sync");
        }
        vfs_get_stats(&st);
        assert(st.persistent && !st.dirty && strcmp(st.last_error, "") == 0);
    }
    vfs_init();
    assert(vfs_read("/home/v12/file", data, sizeof(data), &len) == VFS_OK);
    assert(strcmp(data, "changed") == 0);

    /* Direct VFS call without a clock uses the supplied timestamp */
    vfs_set_clock(NULL);
    vfs_sync_result_t result;
    assert(vfs_sync(7777, &result) == VFS_OK);
    assert(result.flushed && result.sectors_written == 145 && result.sync_ms == 7777);
    vfs_get_stats(&st);
    assert(st.last_sync_ms == 7777);
    assert(vfs_sync(8888, NULL) == VFS_OK);

    /* Initial format failure is reported, and sync can retry it */
    memset(g_mock_disk, 0, 512);
    v12_fail_lba = 1;
    vfs_init();
    v12_cmd("storage");
    v12_expect("\"backend\":\"ramfs\"");
    v12_expect("\"last_error\":\"EIO\"");
    v12_cmd("sync");
    v12_expect("\"code\":\"EIO\"");
    v12_fail_lba = -1;
    v12_cmd("sync");
    v12_expect("\"backend\":\"ata\",\"flushed\":true");

    vfs_attach_block_device(NULL);
    vfs_init();
    abi_context_t restore = { mock_uptime_ms, mock_ticks };
    abi_init(&restore);
    printf("  PASS: frontend_abi_v12\n");
}

static void dummy_kthread(void *arg) { (void)arg; }

static void test_proc_scheduler(void) {
    printf("[TEST] proc_sched: round-robin preemption, disable/enable nesting, kthread frames...\n");
    proc_init();
    proc_sched_enable();

    int32_t wpid = proc_spawn_kthread("kwork", dummy_kthread, NULL, 4);
    assert(wpid == 4);

    /* Simulate IRQ0 context switches with fake saved register frames */
    uint8_t fake_frame[64];
    memset(fake_frame, 0, sizeof(fake_frame));
    struct registers *shell_frame = (struct registers *)fake_frame;

    /* Preemption disabled -> must NOT switch */
    proc_preempt_disable();
    struct registers *r0 = proc_schedule(shell_frame);
    assert(r0 == shell_frame);
    proc_preempt_enable();

    /* Switch 1: shell (PID 2) -> sysmon (PID 3) */
    struct registers *r1 = proc_schedule(shell_frame);
    assert(r1 != shell_frame && r1 != NULL);
    proc_sched_stats_t st;
    proc_get_sched_stats(&st);
    assert(st.enabled == true && st.current_pid == 3 && st.context_switches == 1);

    /* Switch 2: sysmon (PID 3) -> kwork (PID 4) */
    struct registers *r2 = proc_schedule(r1);
    assert(r2 != r1 && r2 != shell_frame);
    proc_get_sched_stats(&st);
    assert(st.current_pid == 4 && st.context_switches == 2);

    /* Switch 3: kwork (PID 4) -> back to shell (PID 2) */
    struct registers *r3 = proc_schedule(r2);
    assert(r3 == shell_frame);
    proc_get_sched_stats(&st);
    assert(st.current_pid == 2 && st.context_switches == 3);

    /* Cleanly kill kwork while shell is active */
    assert(proc_kill((uint32_t)wpid) == true);
    printf("  PASS: proc_sched\n");
}

static char ai_resp[ABI_MAX_RESP];
static uint32_t ai_test_time;

static uint32_t ai_test_clock(void) {
    ai_test_time += 5;
    return ai_test_time;
}

static void ai_cmd(const char *cmd, const char *expected) {
    assert(abi_handle_command(cmd, ai_resp, sizeof(ai_resp)) > 0);
    if (!strstr(ai_resp, expected) || !strstr(ai_resp, "\"abi\":\"1.3\"")) {
        fprintf(stderr, "Command: %s\nExpected: %s\nActual: %s\n", cmd, expected, ai_resp);
        assert(0);
    }
}

static void test_ai(void) {
    printf("[TEST] ai: integer tensors, model inference, arena bounds, ABI v1.3...\n");
    vfs_attach_block_device(NULL);
    vfs_init();
    abi_context_t ctx = { ai_test_clock, mock_ticks };
    ai_test_time = 0;
    abi_init(&ctx);

    size_t initial_nodes = vfs_node_count();
    assert(ai_init());
    assert(vfs_node_count() == initial_nodes + 4);

    ai_stats_t st, before;
    ai_get_stats(&st);
    assert(st.ready && st.models_loaded == 3);
    assert(st.arena_bytes_total == AI_ARENA_BYTES);
    assert(st.arena_bytes_used > 0 && st.arena_bytes_used < AI_ARENA_BYTES);
    assert(st.jobs_completed == 0 && st.ops_executed == 0 && st.total_macs == 0);
    uint32_t resident = st.arena_bytes_used;

    const int32_t a[6] = { 1, 2, 3, 4, 5, 6 };
    const int32_t b[6] = { 7, 8, 9, 10, 11, 12 };
    int32_t out[4] = { 99, 99, 99, 99 };
    assert(ai_matmul_i32(a, b, out, 2, 3, 2));
    assert(out[0] == 58 && out[1] == 64 && out[2] == 139 && out[3] == 154);
    ai_get_stats(&st);
    assert(st.total_macs == 12 && st.ops_executed == 1);

    assert(!ai_matmul_i32(NULL, b, out, 2, 3, 2));
    assert(!ai_matmul_i32(a, NULL, out, 2, 3, 2));
    assert(!ai_matmul_i32(a, b, NULL, 2, 3, 2));
    assert(!ai_matmul_i32(a, b, out, 0, 3, 2));
    assert(!ai_matmul_i32(a, b, out, 2, 0, 2));
    assert(!ai_matmul_i32(a, b, out, 2, 3, 0));
    assert(!ai_matmul_i32(a, b, out, AI_MAX_DIM + 1, 1, 1));
    assert(!ai_matmul_i32(a, b, out, 1, AI_MAX_DIM + 1, 1));
    assert(!ai_matmul_i32(a, b, out, 1, 1, AI_MAX_DIM + 1));
    assert(!ai_matmul_i32(a, b, out, UINT32_MAX, UINT32_MAX, UINT32_MAX));
    assert(out[0] == 58 && out[1] == 64 && out[2] == 139 && out[3] == 154);

    const int32_t x[4] = { -5, 0, 7, INT32_MAX };
    const int32_t y[4] = { 2, -3, 1, 1 };
    int32_t v[4];
    assert(ai_vec_add_i32(x, y, v, 4));
    assert(v[0] == -3 && v[1] == -3 && v[2] == 8 && v[3] == INT32_MAX);
    uint32_t idx = 99;
    assert(ai_argmax_i32(v, 3, &idx) && idx == 2);
    assert(ai_relu_i32(v, 4));
    assert(v[0] == 0 && v[1] == 0 && v[2] == 8 && v[3] == INT32_MAX);
    const int32_t ties[3] = { -4, -2, -2 };
    assert(ai_argmax_i32(ties, 3, &idx) && idx == 1);
    assert(!ai_vec_add_i32(NULL, y, v, 1));
    assert(!ai_vec_add_i32(x, NULL, v, 1));
    assert(!ai_vec_add_i32(x, y, NULL, 1));
    assert(!ai_vec_add_i32(x, y, v, 0));
    assert(!ai_vec_add_i32(x, y, v, AI_MAX_VECTOR + 1));
    assert(!ai_relu_i32(NULL, 1));
    assert(!ai_relu_i32(v, 0));
    assert(!ai_relu_i32(v, AI_MAX_VECTOR + 1));
    assert(!ai_argmax_i32(NULL, 1, &idx));
    assert(!ai_argmax_i32(v, 1, NULL));
    assert(!ai_argmax_i32(v, 0, &idx));
    assert(!ai_argmax_i32(v, AI_MAX_VECTOR + 1, &idx));
    ai_get_stats(&st);
    assert(st.ops_executed == 5 && st.total_macs == 12);

    static ai_result_t r;
    const char *xor_in[4] = { "0,0", "0,1", "1,0", "1,1" };
    const int32_t xor_out[4] = { 0, 1, 1, 0 };
    for (uint32_t i = 0; i < 4; i++) {
        assert(ai_run("tiny-mlp-xor", xor_in[i], &r) == AI_OK);
        assert(r.value_count == 1 && r.values[0] == xor_out[i]);
        assert(r.macs == 6 && r.latency_ms == 5 && r.job_id == i + 1);
    }

    assert(ai_run("tiny-linear-classifier", "0,0,0,0", &r) == AI_OK);
    assert(r.class_index == 0 && strcmp(r.label, "low") == 0);
    assert(r.values[0] == 5120 && r.values[1] == 0 && r.values[2] == -10240);
    assert(ai_run("tiny-linear-classifier", "10,20,30,40", &r) == AI_OK);
    assert(r.class_index == 1 && strcmp(r.label, "normal") == 0);
    assert(r.values[0] == -1280 && r.values[1] == 0 && r.values[2] == -3840);
    assert(ai_run("tiny-linear-classifier", "100,100,100,100", &r) == AI_OK);
    assert(r.class_index == 2 && strcmp(r.label, "high") == 0);
    assert(r.values[0] == -20480 && r.values[1] == 0 && r.values[2] == 15360);
    assert(r.macs == 12);

    assert(ai_run("tiny-bigram-lm", "mehta", &r) == AI_OK);
    assert(strcmp(r.text, " wise.") == 0 && r.macs == 1536);
    assert(ai_run("tiny-bigram-lm", "hello", &r) == AI_OK);
    assert(strcmp(r.text, " wise.") == 0);
    assert(ai_run("tiny-bigram-lm", "kernel", &r) == AI_OK);
    assert(strcmp(r.text, "o wise.") == 0);

    ai_cmd("ai status", "\"ready\":true");
    ai_cmd("ai status", "\"arena_total\":65536,\"models_loaded\":3,\"jobs_completed\":10,\"last_job_ms\":5,\"total_macs\":4936");
    ai_cmd("ai models", "\"name\":\"tiny-mlp-xor\",\"kind\":\"mlp\",\"params\":9,\"input_dim\":2,\"output_dim\":1,\"path\":\"/models/tiny-mlp-xor\"");
    ai_cmd("ai models", "\"name\":\"tiny-linear-classifier\",\"kind\":\"linear\",\"params\":15,\"input_dim\":4,\"output_dim\":3");
    ai_cmd("ai models", "\"name\":\"tiny-bigram-lm\",\"kind\":\"bigram-lm\",\"params\":256,\"input_dim\":1,\"output_dim\":16");
    ai_cmd("ai run tiny-mlp-xor 1,0", "\"output\":1,\"latency_ms\":5,\"macs\":6,\"job_id\":11");
    ai_cmd("events", "\"kind\":\"ai.job\",\"detail\":\"tiny-mlp-xor\"");
    ai_cmd("ai run tiny-linear-classifier 10, 20, 30, 40", "\"output\":{\"label\":\"normal\",\"index\":1,\"scores\":[-1280,0,-3840]}");
    ai_cmd("ai run tiny-bigram-lm hello", "\"output\":\" wise.\"");
    ai_cmd("status", "\"capabilities\":[\"spawn\",\"kill\",\"write_unescape\",\"cat_1024\",\"storage\",\"sync\",\"ai\"]");

    char summary[160];
    snprintf(summary, sizeof(summary),
             "\"ai\":{\"models_loaded\":3,\"jobs_completed\":13,\"arena_used\":%u,\"arena_total\":65536}",
             (unsigned)resident);
    ai_cmd("status", summary);

    ai_get_stats(&before);
    ai_cmd("ai bench", "\"dim\":16,\"macs\":2097152,\"latency_ms\":5,\"kmacs_per_sec\":419430");
    ai_get_stats(&st);
    assert(st.total_macs == before.total_macs + 2097152);
    assert(st.ops_executed == before.ops_executed + AI_BENCH_ITERATIONS);
    assert(st.jobs_completed == before.jobs_completed);
    assert(st.arena_bytes_used == resident);

    ai_bench_result_t b1, b2;
    assert(ai_bench(&b1) == AI_OK && ai_bench(&b2) == AI_OK);
    assert(b1.checksum == b2.checksum && b1.macs == b2.macs);

    ai_get_stats(&before);
    const char *invalid[] = {
        "ai", "ai unknown", "ai status extra", "ai models extra", "ai bench extra",
        "ai run", "ai run tiny-mlp-xor", "ai run tiny-linear-classifier",
        "ai run tiny-bigram-lm", "ai run tiny-mlp-xor 0", "ai run tiny-mlp-xor 0,",
        "ai run tiny-mlp-xor ,1", "ai run tiny-mlp-xor 0,1,1",
        "ai run tiny-mlp-xor 0,,1", "ai run tiny-mlp-xor 2,1",
        "ai run tiny-mlp-xor 0,x", "ai run tiny-mlp-xor 0.0,1",
        "ai run tiny-linear-classifier 1,2,3",
        "ai run tiny-linear-classifier 1,2,3,4,5",
        "ai run tiny-linear-classifier 2147483648,0,0,0",
        "ai run tiny-linear-classifier -2147483649,0,0,0",
        "ai run tiny-bigram-lm hello!",
        "ai run tiny-bigram-lm aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        ai_cmd(invalid[i], "\"code\":\"EINVAL\"");
        assert(strstr(ai_resp, "\"ok\":false") != NULL);
    }
    ai_cmd("ai run missing 0,1", "\"code\":\"ENOENT\"");
    ai_cmd("ai run missing", "\"code\":\"ENOENT\"");
    ai_cmd("ai run aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa 1", "\"code\":\"ENOENT\"");
    assert(ai_run("", "0,1", &r) == AI_EINVAL);
    assert(ai_run(NULL, "0,1", &r) == AI_EINVAL);
    assert(ai_run("tiny-mlp-xor", NULL, &r) == AI_EINVAL);
    assert(ai_run("tiny-mlp-xor", "0,1", NULL) == AI_EINVAL);
    ai_get_stats(&st);
    assert(st.jobs_completed == before.jobs_completed && st.total_macs == before.total_macs);
    assert(st.ops_executed == before.ops_executed);

    assert(ai_run("tiny-linear-classifier", "2147483647,2147483647,2147483647,2147483647", &r) == AI_OK);
    assert(strcmp(r.label, "high") == 0);

    /* Exhaust the arena and verify graceful failure and recovery. */
    assert(ai_arena_alloc(0) == NULL);
    assert(ai_arena_alloc(AI_ARENA_BYTES + 1) == NULL);
    assert(ai_arena_alloc(AI_ARENA_BYTES - resident) != NULL);
    assert(ai_arena_alloc(1) == NULL);
    assert(ai_run("tiny-mlp-xor", "0,1", &r) == AI_ENOMEM);
    assert(ai_bench(&b1) == AI_ENOMEM);
    ai_get_stats(&st);
    assert(st.arena_bytes_used == AI_ARENA_BYTES);

    /* Persistent manifests: preserve edits and avoid rewriting on reboot. */
    memset(g_mock_disk, 0, sizeof(g_mock_disk));
    vfs_attach_block_device(&v12_ops);
    v12_fail_lba = -1;
    vfs_init();
    assert(ai_init());
    static char manifest[VFS_DATA_MAX];
    size_t len = 0;
    assert(vfs_read("/models/tiny-mlp-xor", manifest, sizeof(manifest), &len) == VFS_OK);
    assert(strstr(manifest, "kind=mlp") != NULL);
    assert(vfs_write("/models/tiny-mlp-xor", "custom", 6) == VFS_OK);
    vfs_stats_t vs1, vs2;
    vfs_get_stats(&vs1);
    vfs_init();
    assert(ai_init());
    vfs_get_stats(&vs2);
    assert(vs1.generation == vs2.generation);
    assert(vfs_read("/models/tiny-mlp-xor", manifest, sizeof(manifest), &len) == VFS_OK);
    assert(strcmp(manifest, "custom") == 0);

    /* A conflicting user path is preserved and does not disable inference. */
    vfs_attach_block_device(NULL);
    vfs_init();
    assert(vfs_write("/models", "user file", 9) == VFS_OK);
    assert(!ai_init());
    assert(vfs_read("/models", manifest, sizeof(manifest), &len) == VFS_OK);
    assert(strcmp(manifest, "user file") == 0);
    assert(ai_run("tiny-mlp-xor", "1,1", &r) == AI_OK && r.values[0] == 0);

    vfs_init();
    abi_context_t restore = { mock_uptime_ms, mock_ticks };
    abi_init(&restore);
    assert(ai_init());
    printf("  PASS: ai\n");
}

int main(void) {
    printf("=== Mehta OS Host Unit Tests ===\n");
    test_mm();
    test_proc();
    test_vfs();
    test_abi();
    test_abi_v11();
    test_vfs_persistence();
    test_proc_scheduler();
    test_abi_v12();
    test_ai();
    printf("=== ALL HOST UNIT TESTS PASSED (9/9 suites) ===\n");
    return 0;
}
