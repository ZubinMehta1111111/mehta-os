#include "arch.h"
#include "io.h"
#include "console.h"
#include "vga.h"
#include "kstring.h"
#include "paging.h"
#include "proc.h"

struct idt_entry {
    uint16_t base_low;
    uint16_t sel;
    uint8_t  zero;
    uint8_t  flags;
    uint16_t base_high;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

static struct idt_entry idt[256];
static struct idt_ptr   idtp;
static irq_handler_t    irq_handlers[16];

extern void idt_load(uint32_t idt_ptr_addr);

extern void isr0(void);  extern void isr1(void);  extern void isr2(void);  extern void isr3(void);
extern void isr4(void);  extern void isr5(void);  extern void isr6(void);  extern void isr7(void);
extern void isr8(void);  extern void isr9(void);  extern void isr10(void); extern void isr11(void);
extern void isr12(void); extern void isr13(void); extern void isr14(void); extern void isr15(void);
extern void isr16(void); extern void isr17(void); extern void isr18(void); extern void isr19(void);
extern void isr20(void); extern void isr21(void); extern void isr22(void); extern void isr23(void);
extern void isr24(void); extern void isr25(void); extern void isr26(void); extern void isr27(void);
extern void isr28(void); extern void isr29(void); extern void isr30(void); extern void isr31(void);

extern void irq0(void);  extern void irq1(void);  extern void irq2(void);  extern void irq3(void);
extern void irq4(void);  extern void irq5(void);  extern void irq6(void);  extern void irq7(void);
extern void irq8(void);  extern void irq9(void);  extern void irq10(void); extern void irq11(void);
extern void irq12(void); extern void irq13(void); extern void irq14(void); extern void irq15(void);

static void idt_set_gate(uint8_t num, uint32_t base, uint16_t sel, uint8_t flags) {
    idt[num].base_low  = (uint16_t)(base & 0xFFFF);
    idt[num].sel       = sel;
    idt[num].zero      = 0;
    idt[num].flags     = flags;
    idt[num].base_high = (uint16_t)((base >> 16) & 0xFFFF);
}

static void pic_remap(void) {
    outb(0x20, 0x11); io_wait();
    outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait(); /* Master offset 32 */
    outb(0xA1, 0x28); io_wait(); /* Slave offset 40  */
    outb(0x21, 0x04); io_wait();
    outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait();
    outb(0xA1, 0x01); io_wait();
    /* Unmask IRQ0 (PIT) and IRQ1 (Keyboard), mask others initially */
    outb(0x21, 0xFC);
    outb(0xA1, 0xFF);
}

void idt_init(void) {
    kmemset(idt, 0, sizeof(idt));
    kmemset(irq_handlers, 0, sizeof(irq_handlers));

    pic_remap();

    void (*isrs[32])(void) = {
        isr0, isr1, isr2, isr3, isr4, isr5, isr6, isr7,
        isr8, isr9, isr10, isr11, isr12, isr13, isr14, isr15,
        isr16, isr17, isr18, isr19, isr20, isr21, isr22, isr23,
        isr24, isr25, isr26, isr27, isr28, isr29, isr30, isr31
    };
    for (uint8_t i = 0; i < 32; i++) {
        idt_set_gate(i, (uint32_t)(uintptr_t)isrs[i], 0x08, 0x8E);
    }

    void (*irqs[16])(void) = {
        irq0, irq1, irq2, irq3, irq4, irq5, irq6, irq7,
        irq8, irq9, irq10, irq11, irq12, irq13, irq14, irq15
    };
    for (uint8_t i = 0; i < 16; i++) {
        idt_set_gate((uint8_t)(32 + i), (uint32_t)(uintptr_t)irqs[i], 0x08, 0x8E);
    }

    idtp.limit = (uint16_t)(sizeof(idt) - 1);
    idtp.base  = (uint32_t)(uintptr_t)&idt[0];
    idt_load((uint32_t)(uintptr_t)&idtp);
}

void irq_install_handler(uint8_t irq, irq_handler_t handler) {
    if (irq < 16) {
        irq_handlers[irq] = handler;
    }
}

void isr_handler(registers_t *regs) {
    console_set_color(VGA_LIGHT_RED, VGA_BLACK);
    if (regs->int_no == 14) {
        uint32_t cr2 = paging_read_cr2();
        kprintf("\n[KERNEL PANIC] Page Fault (#PF) at 0x%x (eip=0x%x, err=0x%x: %s %s %s)\n",
                cr2, regs->eip, regs->err_code,
                (regs->err_code & 0x1u) ? "prot" : "unmapped",
                (regs->err_code & 0x2u) ? "write" : "read",
                (regs->err_code & 0x4u) ? "user" : "kernel");
    } else {
        kprintf("\n[KERNEL PANIC] CPU Exception #%u (err=0x%x, eip=0x%x)\n",
                regs->int_no, regs->err_code, regs->eip);
    }
    for (;;) {
        __asm__ volatile ("cli; hlt");
    }
}

registers_t *irq_handler(registers_t *regs) {
    uint8_t irq = (uint8_t)(regs->int_no - 32);
    if (irq < 16 && irq_handlers[irq]) {
        irq_handlers[irq](regs);
    }
    if (irq >= 8) {
        outb(0xA0, 0x20);
    }
    outb(0x20, 0x20);
    if (irq == 0) {
        return proc_schedule(regs);
    }
    return regs;
}
