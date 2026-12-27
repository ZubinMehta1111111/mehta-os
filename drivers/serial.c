#include "serial.h"
#include "io.h"

static bool g_serial_ok = false;

void serial_init(void) {
    outb(SERIAL_COM1_BASE + 1, 0x00); /* Disable interrupts */
    outb(SERIAL_COM1_BASE + 3, 0x80); /* Enable DLAB */
    outb(SERIAL_COM1_BASE + 0, 0x01); /* 115200 baud lo */
    outb(SERIAL_COM1_BASE + 1, 0x00); /* 115200 baud hi */
    outb(SERIAL_COM1_BASE + 3, 0x03); /* 8 bits, no parity, 1 stop */
    outb(SERIAL_COM1_BASE + 2, 0xC7); /* Enable FIFO, clear, 14-byte threshold */
    outb(SERIAL_COM1_BASE + 4, 0x0B); /* IRQs enabled, RTS/DSR set */

    /* Loopback self-test */
    outb(SERIAL_COM1_BASE + 4, 0x1E);
    outb(SERIAL_COM1_BASE + 0, 0xAE);
    if (inb(SERIAL_COM1_BASE + 0) != 0xAE) {
        g_serial_ok = false;
        return;
    }

    /* Normal operation */
    outb(SERIAL_COM1_BASE + 4, 0x0F);
    g_serial_ok = true;
}

bool serial_ready(void) {
    return g_serial_ok;
}

void serial_putc(char c) {
    if (!g_serial_ok) return;
    if (c == '\n') {
        while ((inb(SERIAL_COM1_BASE + 5) & 0x20) == 0) {}
        outb(SERIAL_COM1_BASE, '\r');
    }
    while ((inb(SERIAL_COM1_BASE + 5) & 0x20) == 0) {}
    outb(SERIAL_COM1_BASE, (uint8_t)c);
}

void serial_puts(const char *s) {
    if (!s || !g_serial_ok) return;
    while (*s) {
        serial_putc(*s++);
    }
}

int serial_try_getchar(void) {
    if (!g_serial_ok) return -1;
    if ((inb(SERIAL_COM1_BASE + 5) & 0x01) == 0) {
        return -1;
    }
    return (int)(uint8_t)inb(SERIAL_COM1_BASE);
}
