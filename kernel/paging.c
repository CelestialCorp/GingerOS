#include "paging.h"

#include "pmm.h"

#include <stddef.h>
#include <stdint.h>

#define PAGE_DIRECTORY_ENTRIES 1024U
#define PAGE_TABLE_ENTRIES     1024U
#define PAGE_DIRECTORY_SHIFT   22U
#define PAGE_TABLE_SHIFT       12U
#define PAGE_TABLE_RECURSIVE_BASE 0xFFC00000U
#define PAGE_DIRECTORY_RECURSIVE  0xFFFFF000U
#define PAGE_DIRECTORY_RECURSIVE_INDEX 1023U
#define PAGE_DIRECTORY_SPAN (1U << PAGE_DIRECTORY_SHIFT)
#define BOOTSTRAP_IDENTITY_END 0x00400000U

static uint32_t page_directory[PAGE_DIRECTORY_ENTRIES]
    __attribute__((aligned(PAGE_SIZE)));
static volatile int paging_active;

extern uint8_t _kernel_end[];
extern void paging_load_directory_enable(uint32_t phys_addr);
extern void paging_invlpg(uint32_t virt_addr);

static uint32_t align_up_page_directory(uint32_t addr) {
    return (addr + PAGE_DIRECTORY_SPAN - 1U) & ~(PAGE_DIRECTORY_SPAN - 1U);
}

static uint32_t* get_page_table(uint32_t directory_index, uint32_t pde) {
    if (paging_active) {
        return (uint32_t*)(uintptr_t)(PAGE_TABLE_RECURSIVE_BASE +
                                     directory_index * PAGE_SIZE);
    }

    return (uint32_t*)(uintptr_t)(pde & 0xFFFFF000U);
}

int paging_init(void) {
    uint32_t identity_end = (uint32_t)(uintptr_t)_kernel_end;
    uint32_t bitmap_end = pmm_get_bitmap_end();
    uint32_t directory_count;

    if (bitmap_end > identity_end) {
        identity_end = bitmap_end;
    }
    if (identity_end < BOOTSTRAP_IDENTITY_END) {
        identity_end = BOOTSTRAP_IDENTITY_END;
    }
    identity_end = align_up_page_directory(identity_end);

    if (identity_end >= PAGE_TABLE_RECURSIVE_BASE) {
        return -1;
    }

    directory_count = identity_end / PAGE_DIRECTORY_SPAN;
    for (uint32_t i = 0; i < PAGE_DIRECTORY_ENTRIES; i++) {
        page_directory[i] = 0;
    }

    for (uint32_t directory_index = 0;
         directory_index < directory_count; directory_index++) {
        uint32_t table_phys = pmm_alloc_frame();
        uint32_t* table;

        if (table_phys == 0) {
            return -1;
        }

        table = (uint32_t*)(uintptr_t)table_phys;
        for (uint32_t entry = 0; entry < PAGE_TABLE_ENTRIES; entry++) {
            uint32_t phys_addr =
                directory_index * PAGE_DIRECTORY_SPAN +
                entry * PAGE_SIZE;
            table[entry] = phys_addr < identity_end
                               ? phys_addr | PAGE_PRESENT | PAGE_RW
                               : 0;
        }

        page_directory[directory_index] =
            table_phys | PAGE_PRESENT | PAGE_RW;
    }

    page_directory[PAGE_DIRECTORY_RECURSIVE_INDEX] =
        (uint32_t)(uintptr_t)page_directory | PAGE_PRESENT | PAGE_RW;
    paging_load_directory_enable((uint32_t)(uintptr_t)page_directory);
    paging_active = 1;
    return 0;
}

int paging_map_page(uint32_t virt_addr, uint32_t phys_addr, uint32_t flags) {
    uint32_t directory_index = virt_addr >> PAGE_DIRECTORY_SHIFT;
    uint32_t table_index = (virt_addr >> PAGE_TABLE_SHIFT) & 0x3FFU;
    uint32_t pde;
    uint32_t* table;

    if (directory_index == PAGE_DIRECTORY_RECURSIVE_INDEX) {
        return -1;
    }

    pde = page_directory[directory_index];
    if ((pde & PAGE_PRESENT) == 0) {
        uint32_t table_phys = pmm_alloc_frame();
        if (table_phys == 0) {
            return -1;
        }

        pde = table_phys | PAGE_PRESENT | PAGE_RW;
        page_directory[directory_index] = pde;
        table = get_page_table(directory_index, pde);
        for (uint32_t i = 0; i < PAGE_TABLE_ENTRIES; i++) {
            table[i] = 0;
        }
    } else {
        table = get_page_table(directory_index, pde);
    }

    table[table_index] =
        (phys_addr & 0xFFFFF000U) | (flags & 0xFFFU) | PAGE_PRESENT;
    paging_invlpg(virt_addr);
    return 0;
}

int paging_is_enabled(void) {
    uint32_t cr0;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    return (cr0 & 0x80000000U) != 0;
}

int paging_is_mapped(uint32_t virt_addr) {
    uint32_t directory_index = virt_addr >> PAGE_DIRECTORY_SHIFT;
    uint32_t table_index = (virt_addr >> PAGE_TABLE_SHIFT) & 0x3FFU;
    uint32_t pde;
    uint32_t* table;

    if (!paging_active ||
        directory_index == PAGE_DIRECTORY_RECURSIVE_INDEX) {
        return 0;
    }

    pde = page_directory[directory_index];
    if ((pde & PAGE_PRESENT) == 0) {
        return 0;
    }

    table = get_page_table(directory_index, pde);
    return (table[table_index] & PAGE_PRESENT) != 0;
}

int paging_is_user_mapped(uint32_t virt_addr) {
    uint32_t directory_index = virt_addr >> PAGE_DIRECTORY_SHIFT;
    uint32_t table_index = (virt_addr >> PAGE_TABLE_SHIFT) & 0x3FFU;
    uint32_t* directory;
    uint32_t pde;
    uint32_t* table;

    if (!paging_active ||
        directory_index == PAGE_DIRECTORY_RECURSIVE_INDEX) {
        return 0;
    }

    directory = (uint32_t*)(uintptr_t)PAGE_DIRECTORY_RECURSIVE;
    pde = directory[directory_index];
    if ((pde & PAGE_PRESENT) == 0) {
        return 0;
    }
    table = (uint32_t*)(uintptr_t)(PAGE_TABLE_RECURSIVE_BASE +
                                    directory_index * PAGE_SIZE);
    return ((table[table_index] & (PAGE_PRESENT | PAGE_USER)) ==
            (PAGE_PRESENT | PAGE_USER));
}

static int paging_map_page_in_directory(uint32_t* directory,
                                        uint32_t virt_addr,
                                        uint32_t phys_addr,
                                        uint32_t flags) {
    uint32_t directory_index = virt_addr >> PAGE_DIRECTORY_SHIFT;
    uint32_t table_index = (virt_addr >> PAGE_TABLE_SHIFT) & 0x3FFU;
    uint32_t pde;

    if (directory_index == PAGE_DIRECTORY_RECURSIVE_INDEX) {
        return -1;
    }

    pde = directory[directory_index];
    if ((pde & PAGE_PRESENT) == 0) {
        uint32_t table_phys = pmm_alloc_frame();
        uint32_t* table;
        if (table_phys == 0) {
            return -1;
        }
        directory[directory_index] =
            table_phys | PAGE_PRESENT | PAGE_RW | PAGE_USER;
        table = (uint32_t*)(uintptr_t)table_phys;
        for (uint32_t i = 0; i < PAGE_TABLE_ENTRIES; i++) {
            table[i] = 0;
        }
        table[table_index] =
            (phys_addr & 0xFFFFF000U) | (flags & 0xFFFU) | PAGE_PRESENT;
    } else {
        uint32_t* table = (uint32_t*)(uintptr_t)(pde & 0xFFFFF000U);
        table[table_index] =
            (phys_addr & 0xFFFFF000U) | (flags & 0xFFFU) | PAGE_PRESENT;
    }
    return 0;
}

uint32_t paging_create_user_directory(uint32_t entry,
                                      uint32_t user_stack,
                                      size_t stack_size) {
    uint32_t directory_phys = pmm_alloc_frame();
    uint32_t* directory;
    uint32_t end;

    if (directory_phys == 0) {
        return 0;
    }

    directory = (uint32_t*)(uintptr_t)directory_phys;
    for (uint32_t i = 0; i < PAGE_DIRECTORY_ENTRIES; i++) {
        directory[i] = 0;
    }

    for (uint32_t directory_index = 0;
         directory_index < PAGE_DIRECTORY_RECURSIVE_INDEX;
         directory_index++) {
        uint32_t pde = page_directory[directory_index];
        uint32_t table_phys;
        uint32_t* source_table;
        uint32_t* target_table;

        if ((pde & PAGE_PRESENT) == 0) {
            continue;
        }

        table_phys = pmm_alloc_frame();
        if (table_phys == 0) {
            paging_free_user_directory(directory_phys);
            return 0;
        }

        source_table = get_page_table(directory_index, pde);
        target_table = (uint32_t*)(uintptr_t)table_phys;
        for (uint32_t table_index = 0;
             table_index < PAGE_TABLE_ENTRIES; table_index++) {
            uint32_t pte = source_table[table_index];
            if ((pte & PAGE_PRESENT) != 0) {
                target_table[table_index] =
                    (pte & ~PAGE_USER) | (pte & 0xFFFU);
            } else {
                target_table[table_index] = 0;
            }
        }

        directory[directory_index] =
            table_phys | PAGE_PRESENT | PAGE_RW | PAGE_USER;
    }

    directory[PAGE_DIRECTORY_RECURSIVE_INDEX] =
        directory_phys | PAGE_PRESENT | PAGE_RW;

    {
        uint32_t page = entry & ~(PAGE_SIZE - 1U);
        if (paging_map_page_in_directory(directory, page,
                                         page, PAGE_USER | PAGE_RW) != 0) {
            paging_free_user_directory(directory_phys);
            return 0;
        }
    }

    {
        uint32_t page = user_stack & ~(PAGE_SIZE - 1U);
        end = user_stack + stack_size;
        while (page < end) {
            if (paging_map_page_in_directory(directory, page, page,
                                             PAGE_USER | PAGE_RW) != 0) {
                paging_free_user_directory(directory_phys);
                return 0;
            }
            page += PAGE_SIZE;
        }
    }

    return directory_phys;
}

uint32_t paging_get_directory(void) {
    uint32_t cr3;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(cr3));
    return cr3 & 0xFFFFF000U;
}

void paging_free_user_directory(uint32_t directory) {
    uint32_t* dir = (uint32_t*)(uintptr_t)directory;

    if (directory == 0 ||
        directory == (uint32_t)(uintptr_t)page_directory) {
        return;
    }

    for (uint32_t i = 0; i < PAGE_DIRECTORY_RECURSIVE_INDEX; i++) {
        uint32_t pde = dir[i];
        if ((pde & PAGE_PRESENT) != 0) {
            pmm_free_frame(pde & 0xFFFFF000U);
        }
    }
    pmm_free_frame(directory);
}

void paging_switch_directory(uint32_t directory) {
    __asm__ volatile ("mov %0, %%cr3"
                      :
                      : "r"(directory & 0xFFFFF000U)
                      : "memory");
}
