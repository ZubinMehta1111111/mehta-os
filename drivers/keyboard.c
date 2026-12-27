#include "keyboard.h"
#include "arch.h"
#include "io.h"

#define KBD_BUF_SIZE 128

static volatile char     kbd_buf[KBD_BUF_SIZE];
static volatile uint32_t kbd_head = 0;
static volatile uint32_t kbd_tail = 0;
static bool              kbd_shift = false;
static bool              kbd_caps  = false;

static const char scancode_lower[128] = {
    0,  27, '1','2','3','4','5','6','7','8','9','0','-','=','\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n',
    0,  'a','s','d','f','g','h','j','k','l',';','\'','`',
    0,  '\\','z','x','c','v','b','n','m',',','.','/', 0,
    '*', 0,  ' ', 0
};

static const char scancode_upper[128] = {
    0,  27, '!','@','#','$','%','^','&','*','(',')','_','+','\b',
    '\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n',
    0,  'A','S','D','F','G','H','J','K','L',':','"','~',
    0,  '|','Z','X','C','V','B','N','M','<','>','?', 0,
    '*', 0,  ' ', 0
};

static void kbd_push(char c) {
    uint32_t next = (kbd_head + 1) % KBD_BUF_SIZE;
    if (next != kbd_tail) {
        kbd_buf[kbd_head] = c;
        kbd_head = next;
    }
}

static void keyboard_irq(registers_t *regs) {
    (void)regs;
    uint8_t sc = inb(0x60);

    if (sc == 0x2A || sc == 0x36) { kbd_shift = true;  return; }
    if (sc == 0xAA || sc == 0xB6) { kbd_shift = false; return; }
    if (sc == 0x3A)               { kbd_caps = !kbd_caps; return; }

    /* Ignore key releases */
    if (sc & 0x80) return;

    if (sc < 128) {
        char c = kbd_shift ? scancode_upper[sc] : scancode_lower[sc];
        if (kbd_caps && c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        } else if (kbd_caps && c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        if (c != 0) {
            kbd_push(c);
        }
    }
}

void keyboard_init(void) {
    kbd_head = 0;
    kbd_tail = 0;
    kbd_shift = false;
    kbd_caps = false;
    irq_install_handler(1, keyboard_irq);
}

int keyboard_try_getchar(void) {
    if (kbd_head == kbd_tail) return -1;
    char c = kbd_buf[kbd_tail];
    kbd_tail = (kbd_tail + 1) % KBD_BUF_SIZE;
    return (int)(uint8_t)c;
}
