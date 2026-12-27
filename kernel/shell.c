#include "shell.h"
#include "console.h"
#include "vga.h"
#include "arch.h"
#include "io.h"
#include "kstring.h"
#include "paging.h"
#include "mm.h"
#include "proc.h"
#include "vfs.h"
#include "frontend_abi.h"

extern void console_refresh_bars(void);

static const char *skip_ws(const char *s) {
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

static size_t read_arg(const char **p, char *out, size_t cap) {
    const char *s = skip_ws(*p);
    size_t n = 0;
    while (*s && *s != ' ' && *s != '\t') {
        if (n + 1 < cap) out[n] = *s;
        n++;
        s++;
    }
    if (cap > 0) out[(n < cap) ? n : (cap - 1)] = '\0';
    *p = s;
    return n;
}

bool shell_run_selftest(void) {
    int passed = 0;
    int failed = 0;

    console_set_color(VGA_LIGHT_CYAN, VGA_BLACK);
    kprintf("=== Mehta OS In-Kernel Self-Test Suite ===\n");
    console_set_color(VGA_LIGHT_GREY, VGA_BLACK);

    /* 1. Heap alloc/write/free + double-free guard + OOM guard */
    void *a = kmalloc(128);
    void *b = kmalloc(256);
    bool t_mm = (a != NULL && b != NULL && a != b);
    if (t_mm) {
        kmemset(a, 0x5A, 128);
        kmemset(b, 0xA5, 256);
        t_mm = (((uint8_t *)a)[0] == 0x5A && ((uint8_t *)b)[255] == 0xA5);
    }
    bool free_a = kfree(a);
    bool dbl_a  = kfree(a); /* must fail */
    bool free_b = kfree(b);
    void *oom   = kmalloc(KERNEL_HEAP_SIZE * 2); /* must return NULL */
    bool t_pg = paging_is_enabled() && !paging_is_mapped(0) && paging_is_mapped(0x00100000u);
    t_mm = t_mm && free_a && !dbl_a && free_b && (oom == NULL) && t_pg;
    kprintf("  [%s] mm: alloc/free, double-free reject, OOM guard\n", t_mm ? "PASS" : "FAIL");
    if (t_mm) passed++; else failed++;

    /* 2. VFS CRUD + path traversal rejection */
    vfs_err_t e1 = vfs_mkdir("/tmp/st");
    vfs_err_t e2 = vfs_write("/tmp/st/f.txt", "mehta_ok", 8);
    char rbuf[32];
    size_t rlen = 0;
    vfs_err_t e3 = vfs_read("/tmp/st/f.txt", rbuf, sizeof(rbuf), &rlen);
    vfs_err_t e4 = vfs_read("/tmp/../etc/motd", rbuf, sizeof(rbuf), &rlen);
    vfs_err_t e5 = vfs_rm("/tmp/st/f.txt");
    vfs_err_t e6 = vfs_rm("/tmp/st");
    bool t_vfs = (e1 == VFS_OK && e2 == VFS_OK && e3 == VFS_OK &&
                  rlen == 8 && kstrcmp(rbuf, "mehta_ok") == 0 &&
                  e4 == VFS_ERR_INVALID && e5 == VFS_OK && e6 == VFS_OK);
    kprintf("  [%s] vfs: mkdir/write/read/rm + traversal guard\n", t_vfs ? "PASS" : "FAIL");
    if (t_vfs) passed++; else failed++;

    /* 3. Process spawn/list/kill */
    int32_t pid = proc_spawn("st_worker", PROC_READY, 5);
    bool t_proc = (pid > 1) && proc_kill((uint32_t)pid) && !proc_kill(1);
    kprintf("  [%s] proc: spawn/kill + PID 1 protection\n", t_proc ? "PASS" : "FAIL");
    if (t_proc) passed++; else failed++;

    /* 4. Front-End ABI structured JSON response */
    static char abuf[ABI_MAX_RESP];
    abi_handle_command("status", abuf, sizeof(abuf));
    bool t_abi_ok = (kstrncmp(abuf, "{\"ok\":true,", 11) == 0);
    abi_handle_command("cat /does_not_exist", abuf, sizeof(abuf));
    bool t_abi_err = (kstrncmp(abuf, "{\"ok\":false,", 12) == 0);
    bool t_abi = t_abi_ok && t_abi_err;
    kprintf("  [%s] abi: NDJSON status + ENOENT error envelope\n", t_abi ? "PASS" : "FAIL");
    if (t_abi) passed++; else failed++;

    console_set_color(failed == 0 ? VGA_LIGHT_GREEN : VGA_LIGHT_RED, VGA_BLACK);
    kprintf("SELFTEST SUMMARY: %d passed, %d failed (%s)\n",
            passed, failed, failed == 0 ? "ALL PASS" : "FAILED");
    console_set_color(VGA_LIGHT_GREY, VGA_BLACK);
    return (failed == 0);
}

static void cmd_halt(void) {
    console_set_color(VGA_YELLOW, VGA_BLACK);
    kprintf("Mehta OS shutting down cleanly. Goodbye!\n");
    outw(0x604, 0x2000); /* QEMU ACPI poweroff */
    outb(0xF4, 0x00);    /* QEMU isa-debug-exit fallback */
    for (;;) {
        __asm__ volatile ("cli; hlt");
    }
}

void shell_run(void) {
    static char line[2048];

    for (;;) {
        console_refresh_bars();
        console_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
        kprintf("mehta> ");
        console_set_color(VGA_LIGHT_GREY, VGA_BLACK);

        size_t len = console_readline(line, sizeof(line));
        if (len == 0) continue;

        const char *p = line;
        char cmd[32];
        if (read_arg(&p, cmd, sizeof(cmd)) == 0) continue;

        if (kstrcmp(cmd, "help") == 0) {
            kprintf("Commands:\n");
            kprintf("  help                Show this help\n");
            kprintf("  uname               Show OS version and architecture\n");
            kprintf("  uptime              Show PIT timer ticks and uptime\n");
            kprintf("  mem                 Show kernel heap statistics\n");
            kprintf("  ps                  List active kernel tasks\n");
            kprintf("  ls [path]           List directory entries (default /)\n");
            kprintf("  cat <path>          Display file contents\n");
            kprintf("  write <path> <text> Write text to a VFS file\n");
            kprintf("  mkdir <path>        Create a VFS directory\n");
            kprintf("  rm <path>           Remove a VFS file or empty directory\n");
            kprintf("  clear               Clear VGA screen\n");
            kprintf("  selftest            Run in-kernel self-test suite\n");
            kprintf("  ai status|models|bench  Show AI status/models or run benchmark\n");
            kprintf("  ai run <model> <input>  Run kernel model inference\n");
            kprintf("  abi <cmd> [args]    Execute structured Front-End ABI command\n");
            kprintf("  halt                Shut down Mehta OS\n");
        } else if (kstrcmp(cmd, "uname") == 0) {
            kprintf("%s %s %s (Multiboot Kernel)\n",
                    MEHTA_OS_NAME, MEHTA_OS_VERSION, MEHTA_OS_ARCH);
        } else if (kstrcmp(cmd, "uptime") == 0) {
            kprintf("Uptime: %u s (%u ms, %u ticks @ 100Hz)\n",
                    pit_uptime_sec(), pit_uptime_ms(), pit_ticks());
        } else if (kstrcmp(cmd, "mem") == 0) {
            mem_stats_t ms;
            mm_get_stats(&ms);
            kprintf("Heap Total : %u bytes (%u KB)\n", (uint32_t)ms.total_bytes, (uint32_t)(ms.total_bytes / 1024));
            kprintf("Heap Used  : %u bytes\n", (uint32_t)ms.used_bytes);
            kprintf("Heap Free  : %u bytes\n", (uint32_t)ms.free_bytes);
            kprintf("Blocks     : %u | Active: %u | Allocs: %u | Frees: %u | InvalidFrees: %u\n",
                    (uint32_t)ms.block_count, (uint32_t)ms.active_allocs,
                    (uint32_t)ms.total_allocs, (uint32_t)ms.total_frees,
                    (uint32_t)ms.invalid_frees);
        } else if (kstrcmp(cmd, "ps") == 0) {
            static proc_info_t list[PROC_MAX_TASKS];
            size_t n = proc_list(list, PROC_MAX_TASKS);
            kprintf("%-5s %-14s %-10s %-8s %-4s\n", "PID", "NAME", "STATE", "TICKS", "PRIO");
            for (size_t i = 0; i < n; i++) {
                kprintf("%-5u %-14s %-10s %-8u %-4u\n",
                        list[i].pid, list[i].name, proc_state_str(list[i].state),
                        list[i].ticks, list[i].priority);
            }
        } else if (kstrcmp(cmd, "ls") == 0) {
            char path[VFS_PATH_MAX];
            if (read_arg(&p, path, sizeof(path)) == 0) kstrcpy(path, "/");
            static vfs_stat_t items[VFS_MAX_NODES];
            int n = vfs_ls(path, items, VFS_MAX_NODES);
            if (n < 0) {
                kprintf("ls: %s: %s\n", path, vfs_strerror((vfs_err_t)n));
            } else if (n == 0) {
                kprintf("(empty)\n");
            } else {
                for (int i = 0; i < n; i++) {
                    kprintf("  %-6s %6u  %s\n",
                            items[i].type == VFS_DIR ? "<DIR>" : "FILE",
                            (uint32_t)items[i].size, items[i].path);
                }
            }
        } else if (kstrcmp(cmd, "cat") == 0) {
            char path[VFS_PATH_MAX];
            if (read_arg(&p, path, sizeof(path)) == 0) {
                kprintf("usage: cat <path>\n");
            } else {
                static char buf[VFS_DATA_MAX];
                size_t rlen = 0;
                vfs_err_t err = vfs_read(path, buf, sizeof(buf), &rlen);
                if (err != VFS_OK) {
                    kprintf("cat: %s: %s\n", path, vfs_strerror(err));
                } else {
                    console_puts(buf);
                    if (rlen == 0 || buf[rlen - 1] != '\n') kprintf("\n");
                }
            }
        } else if (kstrcmp(cmd, "write") == 0) {
            char path[VFS_PATH_MAX];
            if (read_arg(&p, path, sizeof(path)) == 0) {
                kprintf("usage: write <path> <text>\n");
            } else {
                const char *text = skip_ws(p);
                vfs_err_t err = vfs_write(path, text, kstrlen(text));
                if (err != VFS_OK) {
                    kprintf("write: %s: %s\n", path, vfs_strerror(err));
                } else {
                    kprintf("wrote %u bytes to %s\n", (uint32_t)kstrlen(text), path);
                }
            }
        } else if (kstrcmp(cmd, "mkdir") == 0) {
            char path[VFS_PATH_MAX];
            if (read_arg(&p, path, sizeof(path)) == 0) {
                kprintf("usage: mkdir <path>\n");
            } else {
                vfs_err_t err = vfs_mkdir(path);
                if (err != VFS_OK) {
                    kprintf("mkdir: %s: %s\n", path, vfs_strerror(err));
                } else {
                    kprintf("created directory %s\n", path);
                }
            }
        } else if (kstrcmp(cmd, "rm") == 0) {
            char path[VFS_PATH_MAX];
            if (read_arg(&p, path, sizeof(path)) == 0) {
                kprintf("usage: rm <path>\n");
            } else {
                vfs_err_t err = vfs_rm(path);
                if (err != VFS_OK) {
                    kprintf("rm: %s: %s\n", path, vfs_strerror(err));
                } else {
                    kprintf("removed %s\n", path);
                }
            }
        } else if (kstrcmp(cmd, "clear") == 0) {
            console_clear();
        } else if (kstrcmp(cmd, "selftest") == 0) {
            shell_run_selftest();
        } else if (kstrcmp(cmd, "ai") == 0) {
            static char ai_cmd[2048 + 4];
            static char ai_resp[ABI_MAX_RESP];
            ksnprintf(ai_cmd, sizeof(ai_cmd), "ai %s", skip_ws(p));
            abi_handle_command(ai_cmd, ai_resp, sizeof(ai_resp));
            console_puts(ai_resp);
            console_putc('\n');
        } else if (kstrcmp(cmd, "abi") == 0) {
            static char resp[ABI_MAX_RESP];
            abi_handle_command(skip_ws(p), resp, sizeof(resp));
            console_puts(resp);
            console_putc('\n');
        } else if (kstrcmp(cmd, "halt") == 0) {
            cmd_halt();
        } else {
            kprintf("unknown command: %s (type 'help')\n", cmd);
        }
    }
}
