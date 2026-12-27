#ifndef MEHTA_SERIAL_H
#define MEHTA_SERIAL_H

#include "types.h"

#define SERIAL_COM1_BASE 0x3F8

void serial_init(void);
bool serial_ready(void);
void serial_putc(char c);
void serial_puts(const char *s);
int  serial_try_getchar(void);

#endif
