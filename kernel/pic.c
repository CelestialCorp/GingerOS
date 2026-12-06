#include "pic.h"

#include "io.h"

#define PIC_MASTER_COMMAND 0x20
#define PIC_MASTER_DATA    0x21
#define PIC_SLAVE_COMMAND  0xA0
#define PIC_SLAVE_DATA     0xA1

void pic_init(void) {
    outb(PIC_MASTER_COMMAND, 0x11);
    io_wait();
    outb(PIC_SLAVE_COMMAND, 0x11);
    io_wait();
    outb(PIC_MASTER_DATA, 0x20);
    io_wait();
    outb(PIC_SLAVE_DATA, 0x28);
    io_wait();
    outb(PIC_MASTER_DATA, 0x04);
    io_wait();
    outb(PIC_SLAVE_DATA, 0x02);
    io_wait();
    outb(PIC_MASTER_DATA, 0x01);
    io_wait();
    outb(PIC_SLAVE_DATA, 0x01);
    io_wait();

    outb(PIC_MASTER_DATA, 0xFF);
    outb(PIC_SLAVE_DATA, 0xFF);
}

void pic_set_mask(uint8_t irq) {
    uint16_t port;
    uint8_t mask;

    if (irq < 8) {
        port = PIC_MASTER_DATA;
    } else if (irq < 16) {
        irq = (uint8_t)(irq - 8);
        port = PIC_SLAVE_DATA;
    } else {
        return;
    }

    mask = inb(port);
    outb(port, (uint8_t)(mask | (uint8_t)(1U << irq)));
}

void pic_clear_mask(uint8_t irq) {
    uint16_t port;
    uint8_t mask;

    if (irq < 8) {
        port = PIC_MASTER_DATA;
    } else if (irq < 16) {
        irq = (uint8_t)(irq - 8);
        port = PIC_SLAVE_DATA;
        pic_clear_mask(2);
    } else {
        return;
    }

    mask = inb(port);
    outb(port, (uint8_t)(mask & (uint8_t)~(1U << irq)));
}

void pic_send_eoi(uint8_t irq) {
    if (irq >= 8) {
        outb(PIC_SLAVE_COMMAND, 0x20);
    }
    outb(PIC_MASTER_COMMAND, 0x20);
}
