#include "idt.h"

#include "serial.h"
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

static void log_text(const char* text) {
    serial_write(text);
    vga_write(text, 0x0C);
}

static void log_hex32(uint32_t value) {
    static const char digits[] = "0123456789ABCDEF";
    char buffer[11] = "0x00000000";

    for (size_t i = 0; i < 8; i++) {
        unsigned int shift = (unsigned int)((7 - i) * 4);
        buffer[i + 2] = digits[(value >> shift) & 0x0F];
    }

    serial_write(buffer);
    vga_write(buffer, 0x0E);
}

static void log_register(const char* name, uint32_t value) {
    log_text(name);
    log_hex32(value);
    log_text("\n");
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

void isr_handler(registers_t* regs) {
    __asm__ volatile ("cli");

    log_text("\n[EXCEPTION] CPU exception\nVector: ");
    log_hex32(regs->int_no);
    log_text(" ");
    log_text(exception_names[regs->int_no]);
    log_text("\n");

    log_register("Error: ", regs->err_code);
    log_register("EIP: ", regs->eip);
    log_register("EAX: ", regs->eax);
    log_register("EBX: ", regs->ebx);
    log_register("ECX: ", regs->ecx);
    log_register("EDX: ", regs->edx);
    log_register("ESI: ", regs->esi);
    log_register("EDI: ", regs->edi);
    log_register("EBP: ", regs->ebp);
    log_register("ESP: ", regs->esp);
    log_register("CS: ", regs->cs);
    log_register("EFLAGS: ", regs->eflags);
    log_text("System halted.\n");

    for (;;) {
        __asm__ volatile ("hlt");
    }
}
