#ifndef PAGING_H
#define PAGING_H

#include <stdint.h>

#define PAGE_PRESENT 0x001U
#define PAGE_RW      0x002U
#define PAGE_SIZE    4096U

int paging_init(void);
int paging_map_page(uint32_t virt_addr, uint32_t phys_addr, uint32_t flags);
int paging_is_enabled(void);
int paging_is_mapped(uint32_t virt_addr);
uint32_t paging_get_directory(void);

#endif
