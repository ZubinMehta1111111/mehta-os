#ifndef MEHTA_ARCH_H
#define MEHTA_ARCH_H

#include "types.h"

typedef struct registers {
    uint32_t ds;
    uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;
    uint32_t int_no, err_code;
    uint32_t eip, cs, eflags, useresp, ss;
} registers_t;

typedef void (*irq_handler_t)(registers_t *regs);

void gdt_init(void);
void idt_init(void);
void irq_install_handler(uint8_t irq, irq_handler_t handler);

void pit_init(uint32_t freq_hz);
uint32_t pit_ticks(void);
uint32_t pit_uptime_ms(void);
uint32_t pit_uptime_sec(void);

#endif
