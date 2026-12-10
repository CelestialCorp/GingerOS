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
#define KERNEL_HEAP_START 0x01000000U
#define KERNEL_HEAP_LIMIT 0x04000000U

static uint32_t page_directory[PAGE_DIRECTORY_ENTRIES]
    __attribute__((aligned(PAGE_SIZE)));
static volatile int paging_active;

extern void paging_load_directory_enable(uint32_t phys_addr);
extern void paging_invlpg(uint32_t virt_addr);
extern uint8_t _kernel_end[];

static void* physical_pointer(uint32_t phys_addr) {
    if (paging_active) {
        return (void*)(uintptr_t)(KERNEL_DIRECT_MAP_BASE + phys_addr);
    }
    return (void*)(uintptr_t)phys_addr;
}

static void release_bootstrap_tables(void) {
    for (uint32_t i = 0; i < PAGE_DIRECTORY_RECURSIVE_INDEX; i++) {
        if ((page_directory[i] & PAGE_PRESENT) != 0) {
            pmm_free_frame(page_directory[i] & 0xFFFFF000U);
            page_directory[i] = 0;
        }
    }
}

static uint32_t align_up_page_directory(uint32_t addr) {
    return (addr + PAGE_DIRECTORY_SPAN - 1U) & ~(PAGE_DIRECTORY_SPAN - 1U);
}

int paging_init(void) {
    uint64_t memory_end =
        (uint64_t)pmm_get_total_frames() * PAGE_SIZE;
    uint32_t identity_end;
    uint32_t direct_map_end;
    uint32_t identity_directory_count;
    uint32_t direct_directory_count;
    uint32_t heap_directory_start = KERNEL_HEAP_START >> PAGE_DIRECTORY_SHIFT;
    uint32_t heap_directory_end =
        (KERNEL_HEAP_LIMIT - 1U) >> PAGE_DIRECTORY_SHIFT;

    if (memory_end == 0) {
        return -1;
    }
    identity_end = (uint32_t)(uintptr_t)_kernel_end;
    if (identity_end < pmm_get_bitmap_end()) {
        identity_end = pmm_get_bitmap_end();
    }
    if (identity_end < BOOTSTRAP_IDENTITY_END) {
        identity_end = BOOTSTRAP_IDENTITY_END;
    }
    identity_end = align_up_page_directory(identity_end);
    direct_map_end = memory_end > KERNEL_DIRECT_MAP_PHYS_LIMIT
                         ? KERNEL_DIRECT_MAP_PHYS_LIMIT
                         : (uint32_t)memory_end;

    identity_directory_count =
        (identity_end + PAGE_DIRECTORY_SPAN - 1U) / PAGE_DIRECTORY_SPAN;
    direct_directory_count =
        (direct_map_end + PAGE_DIRECTORY_SPAN - 1U) / PAGE_DIRECTORY_SPAN;
    for (uint32_t i = 0; i < PAGE_DIRECTORY_ENTRIES; i++) {
        page_directory[i] = 0;
    }

    for (uint32_t directory_index = 0;
         directory_index < identity_directory_count; directory_index++) {
        uint32_t table_phys =
            pmm_alloc_frame_below(KERNEL_DIRECT_MAP_PHYS_LIMIT);
        uint32_t* table;

        if (table_phys == 0) {
            release_bootstrap_tables();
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

    for (uint32_t offset = 0; offset < direct_directory_count; offset++) {
        uint32_t directory_index =
            (KERNEL_DIRECT_MAP_BASE >> PAGE_DIRECTORY_SHIFT) + offset;
        uint32_t table_phys =
            pmm_alloc_frame_below(KERNEL_DIRECT_MAP_PHYS_LIMIT);
        uint32_t* table;

        if (table_phys == 0) {
            release_bootstrap_tables();
            return -1;
        }

        table = (uint32_t*)(uintptr_t)table_phys;
        for (uint32_t entry = 0; entry < PAGE_TABLE_ENTRIES; entry++) {
            uint32_t phys_addr =
                offset * PAGE_DIRECTORY_SPAN + entry * PAGE_SIZE;
            table[entry] = phys_addr < direct_map_end
                               ? phys_addr | PAGE_PRESENT | PAGE_RW
                               : 0;
        }

        page_directory[directory_index] =
            table_phys | PAGE_PRESENT | PAGE_RW;
    }

    for (uint32_t directory_index = heap_directory_start;
         directory_index <= heap_directory_end; directory_index++) {
        uint32_t table_phys;
        uint32_t* table;

        if ((page_directory[directory_index] & PAGE_PRESENT) != 0) {
            continue;
        }
        table_phys = pmm_alloc_frame_below(KERNEL_DIRECT_MAP_PHYS_LIMIT);
        if (table_phys == 0) {
            release_bootstrap_tables();
            return -1;
        }
        table = (uint32_t*)(uintptr_t)table_phys;
        for (uint32_t i = 0; i < PAGE_TABLE_ENTRIES; i++) {
            table[i] = 0;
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
        if (paging_get_directory() !=
            (uint32_t)(uintptr_t)page_directory) {
            return -1;
        }
        uint32_t table_phys =
            pmm_alloc_frame_below(KERNEL_DIRECT_MAP_PHYS_LIMIT);
        if (table_phys == 0) {
            return -1;
        }

        pde = table_phys | PAGE_PRESENT | PAGE_RW;
        page_directory[directory_index] = pde;
        table = (uint32_t*)physical_pointer(pde & 0xFFFFF000U);
        for (uint32_t i = 0; i < PAGE_TABLE_ENTRIES; i++) {
            table[i] = 0;
        }
    } else {
        table = (uint32_t*)physical_pointer(pde & 0xFFFFF000U);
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

    table = (uint32_t*)physical_pointer(pde & 0xFFFFF000U);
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
    if ((pde & (PAGE_PRESENT | PAGE_USER)) !=
        (PAGE_PRESENT | PAGE_USER)) {
        return 0;
    }
    table = (uint32_t*)(uintptr_t)(PAGE_TABLE_RECURSIVE_BASE +
                                    directory_index * PAGE_SIZE);
    return ((table[table_index] & (PAGE_PRESENT | PAGE_USER)) ==
            (PAGE_PRESENT | PAGE_USER));
}

uint32_t paging_create_user_directory(void) {
    uint32_t directory_phys =
        pmm_alloc_frame_below(KERNEL_DIRECT_MAP_PHYS_LIMIT);
    uint32_t* directory;

    if (directory_phys == 0) {
        return 0;
    }

    directory = (uint32_t*)physical_pointer(directory_phys);
    for (uint32_t i = 0; i < PAGE_DIRECTORY_ENTRIES; i++) {
        directory[i] = 0;
    }

    for (uint32_t directory_index = 0;
         directory_index < PAGE_DIRECTORY_RECURSIVE_INDEX;
         directory_index++) {
        uint32_t pde = page_directory[directory_index];

        if ((pde & PAGE_PRESENT) == 0) {
            continue;
        }

        directory[directory_index] = pde | PAGE_USER;
    }

    directory[PAGE_DIRECTORY_RECURSIVE_INDEX] =
        directory_phys | PAGE_PRESENT | PAGE_RW;
    return directory_phys;
}

int paging_map_user_page(uint32_t directory_phys, uint32_t virt_addr,
                         uint32_t phys_addr, uint32_t flags) {
    uint32_t* directory;
    uint32_t directory_index = virt_addr >> PAGE_DIRECTORY_SHIFT;
    uint32_t table_index = (virt_addr >> PAGE_TABLE_SHIFT) & 0x3FFU;
    uint32_t pde;
    uint32_t* table;

    if (directory_phys == 0 || virt_addr >= USER_STACK_TOP ||
        (virt_addr & (PAGE_SIZE - 1U)) != 0 ||
        (phys_addr & (PAGE_SIZE - 1U)) != 0 ||
        (flags & PAGE_USER) == 0 ||
        directory_index == PAGE_DIRECTORY_RECURSIVE_INDEX) {
        return -1;
    }

    directory = (uint32_t*)physical_pointer(directory_phys);
    pde = directory[directory_index];
    if ((pde & PAGE_PRESENT) == 0) {
        uint32_t table_phys =
            pmm_alloc_frame_below(KERNEL_DIRECT_MAP_PHYS_LIMIT);
        if (table_phys == 0) {
            return -1;
        }
        pde = table_phys | PAGE_PRESENT | PAGE_RW | PAGE_USER;
        directory[directory_index] = pde;
        table = (uint32_t*)physical_pointer(table_phys);
        for (uint32_t i = 0; i < PAGE_TABLE_ENTRIES; i++) {
            table[i] = 0;
        }
    } else {
        if ((page_directory[directory_index] & PAGE_PRESENT) != 0 &&
            (page_directory[directory_index] & 0xFFFFF000U) ==
                (pde & 0xFFFFF000U)) {
            return -1;
        }
        table = (uint32_t*)physical_pointer(pde & 0xFFFFF000U);
        if ((table[table_index] & PAGE_PRESENT) != 0) {
            return -1;
        }
        directory[directory_index] =
            pde | PAGE_PRESENT | PAGE_RW | PAGE_USER;
    }
    table[table_index] =
        phys_addr | (flags & 0xFFFU) | PAGE_PRESENT;
    return 0;
}

int paging_directory_user_access(uint32_t directory_phys,
                                 uint32_t virt_addr, int write_access) {
    uint32_t* directory;
    uint32_t pde;
    uint32_t pte;
    uint32_t directory_index = virt_addr >> PAGE_DIRECTORY_SHIFT;
    uint32_t table_index = (virt_addr >> PAGE_TABLE_SHIFT) & 0x3FFU;
    uint32_t* table;

    if (directory_phys == 0 || virt_addr >= USER_STACK_TOP ||
        directory_index == PAGE_DIRECTORY_RECURSIVE_INDEX) {
        return 0;
    }

    directory = (uint32_t*)physical_pointer(directory_phys);
    pde = directory[directory_index];
    if ((pde & (PAGE_PRESENT | PAGE_USER)) !=
        (PAGE_PRESENT | PAGE_USER)) {
        return 0;
    }

    table = (uint32_t*)physical_pointer(pde & 0xFFFFF000U);
    pte = table[table_index];
    if ((pte & (PAGE_PRESENT | PAGE_USER)) !=
        (PAGE_PRESENT | PAGE_USER)) {
        return 0;
    }
    if (write_access &&
        ((pde & PAGE_RW) == 0 || (pte & PAGE_RW) == 0)) {
        return 0;
    }
    return 1;
}

uint32_t paging_get_directory(void) {
    uint32_t cr3;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(cr3));
    return cr3 & 0xFFFFF000U;
}

void paging_free_user_directory(uint32_t directory) {
    uint32_t* dir = (uint32_t*)physical_pointer(directory);

    if (directory == 0 ||
        directory == (uint32_t)(uintptr_t)page_directory ||
        (paging_active && paging_get_directory() == directory)) {
        return;
    }

    for (uint32_t i = 0; i < PAGE_DIRECTORY_RECURSIVE_INDEX; i++) {
        uint32_t pde = dir[i];
        if ((pde & PAGE_PRESENT) != 0 &&
            ((page_directory[i] & PAGE_PRESENT) == 0 ||
             (page_directory[i] & 0xFFFFF000U) !=
                 (pde & 0xFFFFF000U))) {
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
