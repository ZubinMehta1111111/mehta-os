#include "console.h"
#include "vga.h"
#include "serial.h"
#include "keyboard.h"
#include "kstring.h"
#include "arch.h"
#include "mm.h"
#include "proc.h"
#include <stdarg.h>

static uint32_t last_bar_sec = 0xFFFFFFFFu;

void console_refresh_bars(void) {
    mem_stats_t ms;
    mm_get_stats(&ms);
    char bar[81];
    uint32_t up = pit_uptime_sec();
    last_bar_sec = up;
    ksnprintf(bar, sizeof(bar),
              " MEHTA OS v%s | Up:%us | Heap:%u/%uKB | Procs:%u | COM1+PS/2 ",
              MEHTA_OS_VERSION,
              up,
              (uint32_t)(ms.used_bytes / 1024),
              (uint32_t)(ms.total_bytes / 1024),
              (uint32_t)proc_count());
    vga_set_status_bar(bar);
    vga_set_footer_bar(" [help] [uname] [mem] [ps] [ls] [selftest] [abi status] [clear] [halt] ");
}

void console_init(void) {
    vga_init();
    serial_init();
}

void console_clear(void) {
    vga_clear();
    console_refresh_bars();
}

void console_set_color(uint8_t fg, uint8_t bg) {
    vga_set_color(fg, bg);
}

void console_putc(char c) {
    vga_putc(c);
    serial_putc(c);
}

void console_puts(const char *s) {
    if (!s) return;
    while (*s) {
        console_putc(*s++);
    }
}

void kprintf(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    console_puts(buf);
}

char console_getchar(void) {
    for (;;) {
        int c = keyboard_try_getchar();
        if (c >= 0) return (char)c;

        c = serial_try_getchar();
        if (c >= 0) return (char)c;

        uint32_t now = pit_uptime_sec();
        if (now != last_bar_sec) {
            console_refresh_bars();
        }

        __asm__ volatile ("hlt");
    }
}

size_t console_readline(char *buf, size_t max_len) {
    size_t len = 0;
    bool last_was_cr = false;

    if (!buf || max_len == 0) return 0;

    for (;;) {
        char c = console_getchar();

        if (c == '\n' && last_was_cr) {
            last_was_cr = false;
            continue;
        }
        last_was_cr = false;

        if (c == '\r' || c == '\n') {
            if (c == '\r') last_was_cr = true;
            console_putc('\n');
            buf[len] = '\0';
            return len;
        }

        if (c == '\b' || (uint8_t)c == 0x7F) {
            if (len > 0) {
                len--;
                console_putc('\b');
                serial_putc(' ');
                serial_putc('\b');
            }
            continue;
        }

        if (c >= 32 && c <= 126 && len + 1 < max_len) {
            buf[len++] = c;
            console_putc(c);
        }
    }
}
