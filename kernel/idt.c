#include "idt.h"

#include "serial.h"
#include "task.h"
#include "vga.h"

#include <stddef.h>
#include <stdint.h>

struct idt_entry {
    uint16_t base_low;
    uint16_t selector;
    uint8_t zero;
    uint8_t flags;
    uint16_t base_high;
} __attribute__((packed));

struct idt_pointer {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

typedef void (*isr_stub_t)(void);

extern void isr0(void);
extern void isr1(void);
extern void isr2(void);
extern void isr3(void);
extern void isr4(void);
extern void isr5(void);
extern void isr6(void);
extern void isr7(void);
extern void isr8(void);
extern void isr9(void);
extern void isr10(void);
extern void isr11(void);
extern void isr12(void);
extern void isr13(void);
extern void isr14(void);
extern void isr15(void);
extern void isr16(void);
extern void isr17(void);
extern void isr18(void);
extern void isr19(void);
extern void isr20(void);
extern void isr21(void);
extern void isr22(void);
extern void isr23(void);
extern void isr24(void);
extern void isr25(void);
extern void isr26(void);
extern void isr27(void);
extern void isr28(void);
extern void isr29(void);
extern void isr30(void);
extern void isr31(void);
extern void irq0(void);
extern void irq1(void);
extern void irq2(void);
extern void irq3(void);
extern void irq4(void);
extern void irq5(void);
extern void irq6(void);
extern void irq7(void);
extern void irq8(void);
extern void irq9(void);
extern void irq10(void);
extern void irq11(void);
extern void irq12(void);
extern void irq13(void);
extern void irq14(void);
extern void irq15(void);
extern void syscall_stub(void);

static struct idt_entry idt[129];
static struct idt_pointer idt_ptr;

static isr_stub_t const exception_stubs[32] = {
    isr0,  isr1,  isr2,  isr3,  isr4,  isr5,  isr6,  isr7,
    isr8,  isr9,  isr10, isr11, isr12, isr13, isr14, isr15,
    isr16, isr17, isr18, isr19, isr20, isr21, isr22, isr23,
    isr24, isr25, isr26, isr27, isr28, isr29, isr30, isr31
};

static isr_stub_t const irq_stubs[16] = {
    irq0, irq1, irq2, irq3, irq4, irq5, irq6, irq7,
    irq8, irq9, irq10, irq11, irq12, irq13, irq14, irq15
};

static const char* const exception_names[32] = {
    "Division by zero", "Debug", "Non-maskable interrupt", "Breakpoint",
    "Overflow", "Bound range exceeded", "Invalid opcode",
    "Device not available", "Double fault", "Coprocessor segment overrun",
    "Invalid TSS", "Segment not present", "Stack-segment fault",
    "General protection fault", "Page fault", "Reserved",
    "x87 floating-point exception", "Alignment check", "Machine check",
    "SIMD floating-point exception", "Virtualization exception",
    "Control protection exception", "Reserved", "Reserved", "Reserved",
    "Reserved", "Reserved", "Reserved", "Hypervisor injection exception",
    "VMM communication exception", "Security exception", "Reserved"
};

static void idt_set_gate(uint8_t vector, uint32_t base) {
    idt[vector].base_low = (uint16_t)(base & 0xFFFF);
    idt[vector].base_high = (uint16_t)((base >> 16) & 0xFFFF);
    idt[vector].selector = 0x08;
    idt[vector].zero = 0;
    idt[vector].flags = 0x8E;
}
void idt_init(void) {
    idt_ptr.limit = (uint16_t)(sizeof(idt) - 1);
    idt_ptr.base = (uint32_t)(uintptr_t)&idt;

    for (uint8_t vector = 0; vector < 32; vector++) {
        idt_set_gate(vector, (uint32_t)(uintptr_t)exception_stubs[vector]);
    }

    for (uint8_t irq = 0; irq < 16; irq++) {
        idt_set_gate((uint8_t)(irq + 32),
                     (uint32_t)(uintptr_t)irq_stubs[irq]);
    }

    idt_set_gate(0x80, (uint32_t)(uintptr_t)syscall_stub);
    idt[0x80].flags = 0xEE;

    __asm__ volatile ("lidt %0" : : "m"(idt_ptr));
}


__attribute__((noreturn)) void panic(const char *msg, registers_t *regs) {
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
    uint32_t *ebp = regs ? (uint32_t *)regs->ebp : NULL;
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
__attribute__((noreturn)) void isr_handler(registers_t* regs) {
    uint32_t fault_address = 0;

    __asm__ volatile ("cli");

    if (regs == NULL || regs->int_no >= 32) {
        panic("Invalid exception frame", regs);
    }

    if ((regs->cs & 3U) == 3U && task_is_user_mode()) {
        if (regs->int_no == 14) {
            __asm__ volatile ("mov %%cr2, %0" : "=r"(fault_address));
        }
        task_handle_user_exception(regs->int_no, regs->err_code,
                                   fault_address);
    }

    /* Call panic with the exception message and register context */
    panic(exception_names[regs->int_no], regs);
}
