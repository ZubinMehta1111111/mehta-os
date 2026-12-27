#include "arch.h"
#include "io.h"
#include "proc.h"

static volatile uint32_t g_ticks = 0;
static uint32_t g_freq = 100;

static void pit_irq(registers_t *regs) {
    (void)regs;
    g_ticks++;
    proc_tick();
}

void pit_init(uint32_t freq_hz) {
    if (freq_hz == 0) freq_hz = 100;
    g_freq = freq_hz;
    uint32_t divisor = 1193182 / freq_hz;
    if (divisor > 65535) divisor = 65535;

    irq_install_handler(0, pit_irq);
    outb(0x43, 0x36);
    outb(0x40, (uint8_t)(divisor & 0xFF));
    outb(0x40, (uint8_t)((divisor >> 8) & 0xFF));
}

uint32_t pit_ticks(void) {
    return g_ticks;
}

uint32_t pit_uptime_ms(void) {
    return (g_ticks * 1000) / g_freq;
}

uint32_t pit_uptime_sec(void) {
    return g_ticks / g_freq;
}
