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

extern void gdt_flush(uint32_t gdt_pointer);

static struct gdt_entry gdt[5];
static struct gdt_pointer gdt_ptr;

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
    gdt_ptr.limit = (uint16_t)(sizeof(gdt) - 1);
    gdt_ptr.base = (uint32_t)(uintptr_t)&gdt;

    gdt_set_entry(0, 0, 0, 0, 0);                     /* Null descriptor */
    gdt_set_entry(1, 0, 0xFFFFFFFF, 0x9A, 0xCF);      /* Kernel code (ring 0) */
    gdt_set_entry(2, 0, 0xFFFFFFFF, 0x92, 0xCF);      /* Kernel data (ring 0) */
    gdt_set_entry(3, 0, 0xFFFFFFFF, 0xFA, 0xCF);      /* User code (ring 3) */
    gdt_set_entry(4, 0, 0xFFFFFFFF, 0xF2, 0xCF);      /* User data (ring 3) */

    gdt_flush((uint32_t)(uintptr_t)&gdt_ptr);
}
