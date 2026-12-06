#include "irq.h"

#include "pic.h"

#include <stddef.h>

static irq_handler_t irq_handlers[16];

int irq_install_handler(uint8_t irq, irq_handler_t handler) {
    if (irq >= 16 || handler == NULL) {
        return -1;
    }

    irq_handlers[irq] = handler;
    return 0;
}

void irq_handler(registers_t* regs) {
    uint32_t irq = regs->int_no;

    if (irq < 16) {
        pic_send_eoi((uint8_t)irq);
    }

    if (irq < 16 && irq_handlers[irq] != NULL) {
        irq_handlers[irq](regs);
    }
}
