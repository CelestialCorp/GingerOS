#include "pit.h"

#include "io.h"
#include "irq.h"
#include "pic.h"
#include "task.h"

#define PIT_BASE_FREQ 1193182U
#define PIT_CHANNEL0  0x40
#define PIT_COMMAND   0x43

static volatile uint32_t ticks;

static void pit_irq_handler(registers_t* regs) {
    (void)regs;
    ticks++;
    task_timer_tick();
}

int pit_init(uint32_t frequency) {
    uint32_t divisor;

    if (frequency == 0 || irq_install_handler(0, pit_irq_handler) != 0) {
        return -1;
    }

    divisor = PIT_BASE_FREQ / frequency;
    if (divisor < 1) {
        divisor = 1;
    } else if (divisor > 65535) {
        divisor = 65535;
    }

    outb(PIT_COMMAND, 0x36);
    outb(PIT_CHANNEL0, (uint8_t)(divisor & 0xFF));
    outb(PIT_CHANNEL0, (uint8_t)((divisor >> 8) & 0xFF));

    pic_clear_mask(0);
    return 0;
}

uint32_t pit_get_ticks(void) {
    uint32_t flags;
    uint32_t ticks_snapshot;

    __asm__ volatile ("pushfl; popl %0; cli"
                      : "=r"(flags)
                      :
                      : "memory");
    ticks_snapshot = ticks;
    __asm__ volatile ("pushl %0; popfl"
                      :
                      : "r"(flags)
                      : "memory", "cc");

    return ticks_snapshot;
}
