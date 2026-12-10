#ifndef PAGING_H
#define PAGING_H

#include <stddef.h>
#include <stdint.h>

#define PAGE_PRESENT 0x001U
#define PAGE_RW      0x002U
#define PAGE_USER    0x004U
#define PAGE_SIZE    4096U
#define KERNEL_DIRECT_MAP_BASE 0xC0000000U
#define KERNEL_DIRECT_MAP_PHYS_LIMIT 0x3FC00000U
#define USER_CODE_BASE  0x40000000U
#define USER_STACK_TOP  0xC0000000U

int paging_init(void);
int paging_map_page(uint32_t virt_addr, uint32_t phys_addr, uint32_t flags);
int paging_is_enabled(void);
int paging_is_mapped(uint32_t virt_addr);
uint32_t paging_get_directory(void);
uint32_t paging_create_user_directory(void);
int paging_map_user_page(uint32_t directory, uint32_t virt_addr,
                         uint32_t phys_addr, uint32_t flags);
void paging_free_user_directory(uint32_t directory);
void paging_switch_directory(uint32_t directory);
int paging_is_user_mapped(uint32_t virt_addr);
int paging_directory_user_access(uint32_t directory, uint32_t virt_addr,
                                 int write_access);

#endif
