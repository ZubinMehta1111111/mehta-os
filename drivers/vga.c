#include "vga.h"
#include "io.h"

#define VGA_WIDTH        80
#define VGA_HEIGHT       25
#define VGA_VIEW_TOP     1
#define VGA_VIEW_BOTTOM  23
#define VGA_FOOTER_ROW   24
#define VGA_MEMORY       ((volatile uint16_t *)0xB8000)

static size_t  vga_row = VGA_VIEW_TOP;
static size_t  vga_col = 0;
static uint8_t vga_attr = (VGA_BLACK << 4) | VGA_LIGHT_GREY;

static inline uint16_t vga_entry(char c, uint8_t attr) {
    return (uint16_t)((uint8_t)c) | ((uint16_t)attr << 8);
}

static void vga_update_cursor(void) {
    uint16_t pos = (uint16_t)(vga_row * VGA_WIDTH + vga_col);
    outb(0x3D4, 0x0F);
    outb(0x3D5, (uint8_t)(pos & 0xFF));
    outb(0x3D4, 0x0E);
    outb(0x3D5, (uint8_t)((pos >> 8) & 0xFF));
}

static void vga_scroll(void) {
    for (size_t r = VGA_VIEW_TOP; r < VGA_VIEW_BOTTOM; r++) {
        for (size_t c = 0; c < VGA_WIDTH; c++) {
            VGA_MEMORY[r * VGA_WIDTH + c] = VGA_MEMORY[(r + 1) * VGA_WIDTH + c];
        }
    }
    uint16_t blank = vga_entry(' ', vga_attr);
    for (size_t c = 0; c < VGA_WIDTH; c++) {
        VGA_MEMORY[VGA_VIEW_BOTTOM * VGA_WIDTH + c] = blank;
    }
    vga_row = VGA_VIEW_BOTTOM;
}

void vga_set_color(uint8_t fg, uint8_t bg) {
    vga_attr = (uint8_t)((bg << 4) | (fg & 0x0F));
}

void vga_set_status_bar(const char *text) {
    uint8_t bar_attr = (uint8_t)((VGA_BLUE << 4) | VGA_WHITE);
    size_t i = 0;
    for (; i < VGA_WIDTH && text && text[i]; i++) {
        VGA_MEMORY[i] = vga_entry(text[i], bar_attr);
    }
    for (; i < VGA_WIDTH; i++) {
        VGA_MEMORY[i] = vga_entry(' ', bar_attr);
    }
}

void vga_set_footer_bar(const char *text) {
    uint8_t bar_attr = (uint8_t)((VGA_BLACK << 4) | VGA_DARK_GREY);
    size_t base = VGA_FOOTER_ROW * VGA_WIDTH;
    size_t i = 0;
    for (; i < VGA_WIDTH && text && text[i]; i++) {
        VGA_MEMORY[base + i] = vga_entry(text[i], bar_attr);
    }
    for (; i < VGA_WIDTH; i++) {
        VGA_MEMORY[base + i] = vga_entry(' ', bar_attr);
    }
}

void vga_clear(void) {
    uint16_t blank = vga_entry(' ', (VGA_BLACK << 4) | VGA_LIGHT_GREY);
    for (size_t r = VGA_VIEW_TOP; r <= VGA_VIEW_BOTTOM; r++) {
        for (size_t c = 0; c < VGA_WIDTH; c++) {
            VGA_MEMORY[r * VGA_WIDTH + c] = blank;
        }
    }
    vga_row = VGA_VIEW_TOP;
    vga_col = 0;
    vga_update_cursor();
}

void vga_init(void) {
    vga_set_color(VGA_LIGHT_GREY, VGA_BLACK);
    vga_set_status_bar(" MEHTA OS v0.2.0 | x86-32 | Booting... ");
    vga_set_footer_bar(" [help] [uname] [mem] [ps] [ls] [selftest] [abi status] [clear] [halt] ");
    vga_clear();
}

void vga_putc(char c) {
    if (c == '\r') {
        return;
    }
    if (c == '\n') {
        vga_col = 0;
        vga_row++;
        if (vga_row > VGA_VIEW_BOTTOM) {
            vga_scroll();
        }
        vga_update_cursor();
        return;
    }
    if (c == '\b') {
        if (vga_col > 0) {
            vga_col--;
            VGA_MEMORY[vga_row * VGA_WIDTH + vga_col] = vga_entry(' ', vga_attr);
            vga_update_cursor();
        }
        return;
    }
    if (c == '\t') {
        size_t next = (vga_col + 4) & ~(size_t)3;
        while (vga_col < next && vga_col < VGA_WIDTH) {
            VGA_MEMORY[vga_row * VGA_WIDTH + vga_col] = vga_entry(' ', vga_attr);
            vga_col++;
        }
    } else {
        VGA_MEMORY[vga_row * VGA_WIDTH + vga_col] = vga_entry(c, vga_attr);
        vga_col++;
    }
    if (vga_col >= VGA_WIDTH) {
        vga_col = 0;
        vga_row++;
        if (vga_row > VGA_VIEW_BOTTOM) {
            vga_scroll();
        }
    }
    vga_update_cursor();
}

void vga_puts(const char *s) {
    if (!s) return;
    while (*s) {
        vga_putc(*s++);
    }
}
