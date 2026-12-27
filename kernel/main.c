#include "types.h"
#include "arch.h"
#include "vga.h"
#include "serial.h"
#include "keyboard.h"
#include "console.h"
#include "paging.h"
#include "mm.h"
#include "proc.h"
#include "ata.h"
#include "vfs.h"
#include "ai.h"
#include "frontend_abi.h"
#include "shell.h"

extern void console_refresh_bars(void);

static void boot_ok(const char *subsystem, const char *detail) {
    console_set_color(VGA_WHITE, VGA_BLACK);
    kprintf("  [ ");
    console_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    kprintf("OK");
    console_set_color(VGA_WHITE, VGA_BLACK);
    kprintf(" ] ");
    console_set_color(VGA_LIGHT_GREY, VGA_BLACK);
    kprintf("%-18s %s\n", subsystem, detail);
}

void kernel_main(uint32_t magic, uint32_t mb_info) {
    (void)mb_info;

    console_init();

    console_set_color(VGA_LIGHT_CYAN, VGA_BLACK);
    kprintf("===========================================================================\n");
    kprintf("  __  __  _____  _   _  _____  _      _         ___    ____\n");
    kprintf(" |  \\/  || ____|| | | ||_   _|/ \\    / \\       / _ \\  / ___|\n");
    kprintf(" | |\\/| ||  _|  | |_| |  | | / _ \\  / _ \\     | | | | \\___ \\\n");
    kprintf(" | |  | || |___ |  _  |  | |/ ___ \\/ ___ \\    | |_| |  ___) |\n");
    kprintf(" |_|  |_||_____||_| |_|  |_/_/   \\_\\_/   \\_\\    \\___/  |____/   v%s (%s)\n",
            MEHTA_OS_VERSION, MEHTA_OS_ARCH);
    kprintf("===========================================================================\n");
    console_set_color(VGA_LIGHT_GREY, VGA_BLACK);

    boot_ok("Multiboot", (magic == 0x2BADB002u) ? "magic 0x2BADB002 verified" : "direct boot");

    gdt_init();
    idt_init();
    boot_ok("GDT / IDT / PIC", "32-bit flat segments, 256-entry IDT, IRQ0-15 remapped");

    paging_init();
    boot_ok("x86 Paging", "16 MB identity map active, page 0 unmapped (NULL guard)");

    mm_init();
    boot_ok("Heap Allocator", "256 KB free-list heap with coalescing & guards");

    proc_init();
    boot_ok("Process Manager", "task table online (init, shell, sysmon)");

    static const vfs_block_ops_t g_ata_vfs_ops = {
        .name          = "ata",
        .sector_count  = ata_sector_count,
        .read_sectors  = ata_read_sectors,
        .write_sectors = ata_write_sectors
    };
    if (ata_init()) {
        vfs_attach_block_device(&g_ata_vfs_ops);
        boot_ok("ATA PIO Disk", "primary master LBA28 detected (persistent storage)");
    } else {
        vfs_attach_block_device(NULL);
    }

    vfs_init();
    if (vfs_is_persistent()) {
        boot_ok("Persistent VFS", "mounted / on ata (MehtaFS v1)");
    } else {
        boot_ok("In-Memory VFS", "mounted / on ramfs (no ATA disk attached)");
    }

    ai_set_clock(pit_uptime_ms);
    if (ai_init()) {
        boot_ok("Kernel AI Engine", "64 KB tensor arena, 3 int32 models mounted in /models");
    } else {
        kprintf("  [WARN] Kernel AI Engine: could not create all /models manifests\n");
    }

    pit_init(100);
    boot_ok("PIT Timer", "100 Hz system clock active");

    keyboard_init();
    boot_ok("PS/2 + Serial", "IRQ1 keyboard + COM1 115200 8N1 dual console");

    abi_context_t abi_ctx = {
        .get_uptime_ms = pit_uptime_ms,
        .get_ticks     = pit_ticks
    };
    abi_init(&abi_ctx);
    boot_ok("Front-End ABI", "v1.3 NDJSON contract ready (use 'abi status')");

    proc_sched_enable();
    boot_ok("Preemptive Sched", "round-robin kernel threads on 100 Hz PIT IRQ0");

    /* Enable hardware interrupts */
    __asm__ volatile ("sti");

    console_refresh_bars();
    console_set_color(VGA_YELLOW, VGA_BLACK);
    kprintf("\nMehta OS booted cleanly. Type 'help' or 'selftest' to begin.\n\n");
    console_set_color(VGA_LIGHT_GREY, VGA_BLACK);

    shell_run();
}
