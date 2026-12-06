#ifndef IRQ_H
#define IRQ_H

#include "idt.h"

#include <stdint.h>

typedef void (*irq_handler_t)(registers_t* regs);

int irq_install_handler(uint8_t irq, irq_handler_t handler);
void irq_handler(registers_t* regs);

#endif
