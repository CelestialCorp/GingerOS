#include "idt.h"
#include "serial.h"
#include "vga.h"
#include <stddef.h>
#include <stdint.h>

void panic(const char *msg, registers_t *regs) {
    serial_write("PANIC: ");
    serial_write(msg);
    serial_write("\n\n");

    vga_clear(0x0C);
    vga_write("PANIC: ", 0x0C);
    vga_write(msg, 0x0C);
    vga_write("\n\n", 0x0C);

    if (regs) {
        serial_write("Registers dump:\n");
        serial_write("EAX: ");
        serial_write_hex(regs->eax);
        serial_write("\n");
        serial_write("EBX: ");
        serial_write_hex(regs->ebx);
        serial_write("\n");
        serial_write("ECX: ");
        serial_write_hex(regs->ecx);
        serial_write("\n");
        serial_write("EDX: ");
        serial_write_hex(regs->edx);
        serial_write("\n");
        serial_write("ESI: ");
        serial_write_hex(regs->esi);
        serial_write("\n");
        serial_write("EDI: ");
        serial_write_hex(regs->edi);
        serial_write("\n");
        serial_write("EBP: ");
        serial_write_hex(regs->ebp);
        serial_write("\n");
        serial_write("ESP: ");
        serial_write_hex(regs->esp);
        serial_write("\n");
        serial_write("EIP: ");
        serial_write_hex(regs->eip);
        serial_write("\n");
        serial_write("CS: ");
        serial_write_hex(regs->cs);
        serial_write("\n");
        serial_write("EFLAGS: ");
        serial_write_hex(regs->eflags);
        serial_write("\n");
        serial_write("Int: ");
        serial_write_hex(regs->int_no);
        serial_write("\n");
        if (regs->err_code != 0) {
            serial_write("Err: ");
            serial_write_hex(regs->err_code);
            serial_write("\n");
        }
    }

    serial_write("Stack trace:\n");
    uint32_t *ebp = (uint32_t *)regs->ebp;
    for (int i = 0; i < 8 && ebp; i++) {
        uint32_t *args = ebp + 1;
        serial_write("  [0x");
        serial_write_hex((uint32_t)ebp);
        serial_write("] EIP=0x");
        serial_write_hex(args[1]);
        serial_write("\n");
        ebp = (uint32_t *)args[0];
    }

    serial_write("System halted.\n");
    for (;;) {
        __asm__ volatile("hlt");
    }
}
