#include "gdt.h"

#include <stdint.h>

struct gdt_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t base_middle;
    uint8_t access;
    uint8_t granularity;
    uint8_t base_high;
} __attribute__((packed));

struct gdt_pointer {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

struct tss_entry {
    uint32_t prev_tss;
    uint32_t esp0;
    uint32_t ss0;
    uint32_t esp1;
    uint32_t ss1;
    uint32_t esp2;
    uint32_t ss2;
    uint32_t cr3;
    uint32_t eip;
    uint32_t eflags;
    uint32_t eax;
    uint32_t ecx;
    uint32_t edx;
    uint32_t ebx;
    uint32_t esp;
    uint32_t ebp;
    uint32_t esi;
    uint32_t edi;
    uint32_t es;
    uint32_t cs;
    uint32_t ss;
    uint32_t ds;
    uint32_t fs;
    uint32_t gs;
    uint32_t ldtr;
    uint16_t trap;
    uint16_t iopb;
} __attribute__((packed));

extern void gdt_flush(uint32_t gdt_pointer);

static struct gdt_entry gdt[6];
static struct gdt_pointer gdt_ptr;
static struct tss_entry tss;

_Static_assert(sizeof(struct tss_entry) == 104, "invalid 32-bit TSS size");

static void gdt_set_entry(unsigned int index, uint32_t base, uint32_t limit,
                          uint8_t access, uint8_t granularity) {
    gdt[index].base_low = (uint16_t)(base & 0xFFFF);
    gdt[index].base_middle = (uint8_t)((base >> 16) & 0xFF);
    gdt[index].base_high = (uint8_t)((base >> 24) & 0xFF);
    gdt[index].limit_low = (uint16_t)(limit & 0xFFFF);
    gdt[index].granularity = (uint8_t)((limit >> 16) & 0x0F);
    gdt[index].granularity |= granularity & 0xF0;
    gdt[index].access = access;
}

void gdt_init(void) {
    tss.ss0 = SEG_KERNEL_DATA;
    tss.iopb = sizeof(tss);
    gdt_ptr.limit = (uint16_t)(sizeof(gdt) - 1);
    gdt_ptr.base = (uint32_t)(uintptr_t)&gdt;

    gdt_set_entry(0, 0, 0, 0, 0);                     /* Null descriptor */
    gdt_set_entry(1, 0, 0xFFFFFFFF, 0x9A, 0xCF);      /* Kernel code (ring 0) */
    gdt_set_entry(2, 0, 0xFFFFFFFF, 0x92, 0xCF);      /* Kernel data (ring 0) */
    gdt_set_entry(3, 0, 0xFFFFFFFF, 0xFA, 0xCF);      /* User code (ring 3) */
    gdt_set_entry(4, 0, 0xFFFFFFFF, 0xF2, 0xCF);      /* User data (ring 3) */
    gdt_set_entry(5, (uint32_t)(uintptr_t)&tss,
                  sizeof(tss) - 1U, 0x89, 0x00);      /* TSS */

    gdt_flush((uint32_t)(uintptr_t)&gdt_ptr);
}

void gdt_set_kernel_stack(uint32_t esp0) {
    tss.ss0 = SEG_KERNEL_DATA;
    tss.esp0 = esp0;
}
