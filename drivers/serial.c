#include "serial.h"
#include "io.h"

#include <stddef.h>
#include <stdint.h>

#define COM1_PORT 0x3F8

static uint32_t irq_save_disable(void) {
    uint32_t flags;
    __asm__ volatile ("pushfl; popl %0; cli"
                      : "=r"(flags)
                      :
                      : "memory", "cc");
    return flags;
}

static void irq_restore(uint32_t flags) {
    __asm__ volatile ("pushl %0; popfl"
                      :
                      : "r"(flags)
                      : "memory", "cc");
}

int serial_init(void) {
    outb(COM1_PORT + 1, 0x00);
    outb(COM1_PORT + 3, 0x80);
    outb(COM1_PORT + 0, 0x03);
    outb(COM1_PORT + 1, 0x00);
    outb(COM1_PORT + 3, 0x03);
    outb(COM1_PORT + 2, 0xC7);
    outb(COM1_PORT + 4, 0x0B);
    outb(COM1_PORT + 4, 0x1E);
    outb(COM1_PORT + 0, 0xAE);

    if (inb(COM1_PORT + 0) != 0xAE) {
        return -1;
    }

    outb(COM1_PORT + 4, 0x0F);
    return 0;
}

static int is_transmit_empty(void) {
    return inb(COM1_PORT + 5) & 0x20;
}

void serial_write_char(char c) {
    uint32_t flags = irq_save_disable();

    if (c == '\n') {
        serial_write_char('\r');
    }
    while (!is_transmit_empty()) {
    }
    outb(COM1_PORT, (uint8_t)c);
    irq_restore(flags);
}

void serial_write(const char* str) {
    uint32_t flags = irq_save_disable();
    for (size_t i = 0; str[i] != '\0'; i++) {
        serial_write_char(str[i]);
    }
    irq_restore(flags);
}

void serial_write_hex(uint32_t value) {
    static const char digits[] = "0123456789ABCDEF";
    char buffer[11] = "0x00000000";

    for (size_t i = 0; i < 8; i++) {
        unsigned int shift = (unsigned int)((7U - i) * 4U);
        buffer[i + 2U] = digits[(value >> shift) & 0x0FU];
    }
    serial_write(buffer);
}
