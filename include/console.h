#ifndef MEHTA_CONSOLE_H
#define MEHTA_CONSOLE_H

#include "types.h"

void console_init(void);
void console_clear(void);
void console_set_color(uint8_t fg, uint8_t bg);
void console_putc(char c);
void console_puts(const char *s);
void kprintf(const char *fmt, ...);
char console_getchar(void);
size_t console_readline(char *buf, size_t max_len);

#endif
