#include "heap.h"

#include "paging.h"
#include "pmm.h"

#include <stdint.h>

#define HEAP_START 0x01000000U
#define HEAP_LIMIT 0x04000000U
#define HEAP_ALIGNMENT 8U
#define HEAP_SPLIT_MINIMUM 16U

typedef struct heap_block {
    size_t size;
    int is_free;
    struct heap_block* next;
    struct heap_block* prev;
} __attribute__((aligned(HEAP_ALIGNMENT))) heap_block_t;

static uint32_t heap_curr_end = HEAP_START;
static heap_block_t* heap_head;
static heap_block_t* heap_tail;

static uint32_t irq_save_disable(void) {
    uint32_t flags;
    __asm__ volatile ("pushfl; popl %0; cli"
                      : "=r"(flags)
                      :
                      : "memory", "cc");
    return flags;
}

static void irq_restore(uint32_t flags) {
    __asm__ volatile ("pushl %0; popfl"
                      :
                      : "r"(flags)
                      : "memory", "cc");
}

int heap_init(void) {
    uint32_t flags = irq_save_disable();

    if (!paging_is_enabled()) {
        irq_restore(flags);
        return -1;
    }

    heap_curr_end = HEAP_START;
    heap_head = NULL;
    heap_tail = NULL;
    irq_restore(flags);
    return 0;
}

int heap_get_stats(size_t* allocated_bytes, size_t* free_bytes) {
    uint32_t flags;
    size_t allocated = 0;
    size_t available = 0;

    if (allocated_bytes == NULL || free_bytes == NULL) {
        return -1;
    }

    flags = irq_save_disable();
    for (heap_block_t* block = heap_head; block != NULL; block = block->next) {
        if (block->is_free) {
            available += block->size;
        } else {
            allocated += block->size;
        }
    }
    irq_restore(flags);

    *allocated_bytes = allocated;
    *free_bytes = available;
    return 0;
}

static int heap_expand(void) {
    uint32_t phys_addr;
    heap_block_t* block;

    if (heap_curr_end > HEAP_LIMIT - PAGE_SIZE) {
        return -1;
    }

    phys_addr = pmm_alloc_frame();
    if (phys_addr == 0) {
        return -1;
    }
    if (paging_map_page(heap_curr_end, phys_addr, PAGE_RW) != 0) {
        pmm_free_frame(phys_addr);
        return -1;
    }

    if (heap_tail != NULL && heap_tail->is_free) {
        heap_tail->size += PAGE_SIZE;
    } else {
        block = (heap_block_t*)(uintptr_t)heap_curr_end;
        block->size = PAGE_SIZE - sizeof(*block);
        block->is_free = 1;
        block->next = NULL;
        block->prev = heap_tail;
        if (heap_tail != NULL) {
            heap_tail->next = block;
        } else {
            heap_head = block;
        }
        heap_tail = block;
    }

    heap_curr_end += PAGE_SIZE;
    return 0;
}

static void split_block(heap_block_t* block, size_t size) {
    size_t remaining = block->size - size;

    if (remaining < sizeof(*block) + HEAP_SPLIT_MINIMUM) {
        return;
    }

    heap_block_t* remainder =
        (heap_block_t*)((uint8_t*)(block + 1) + size);
    remainder->size = remaining - sizeof(*remainder);
    remainder->is_free = 1;
    remainder->next = block->next;
    remainder->prev = block;
    if (remainder->next != NULL) {
        remainder->next->prev = remainder;
    } else {
        heap_tail = remainder;
    }

    block->size = size;
    block->next = remainder;
}

void* kmalloc(size_t size) {
    uint32_t flags;
    heap_block_t* block;
    size_t aligned_size;

    if (size == 0 || size > (size_t)-1 - (HEAP_ALIGNMENT - 1U)) {
        return NULL;
    }
    flags = irq_save_disable();
    aligned_size = (size + HEAP_ALIGNMENT - 1U) &
                   ~(size_t)(HEAP_ALIGNMENT - 1U);

    for (;;) {
        for (block = heap_head; block != NULL; block = block->next) {
            if (block->is_free && block->size >= aligned_size) {
                split_block(block, aligned_size);
                block->is_free = 0;
                irq_restore(flags);
                return (void*)(block + 1);
            }
        }

        if (heap_expand() != 0) {
            irq_restore(flags);
            return NULL;
        }
    }
}

void kfree(void* ptr) {
    uint32_t flags;
    heap_block_t* block;

    if (ptr == NULL) {
        return;
    }

    flags = irq_save_disable();
    if ((uintptr_t)ptr < HEAP_START + sizeof(*block) ||
        (uintptr_t)ptr >= heap_curr_end) {
        irq_restore(flags);
        return;
    }

    block = (heap_block_t*)ptr - 1;
    if (block->is_free != 0) {
        irq_restore(flags);
        return;
    }
    block->is_free = 1;

    if (block->next != NULL && block->next->is_free) {
        heap_block_t* next = block->next;
        block->size += sizeof(*next) + next->size;
        block->next = next->next;
        if (block->next != NULL) {
            block->next->prev = block;
        } else {
            heap_tail = block;
        }
    }

    if (block->prev != NULL && block->prev->is_free) {
        heap_block_t* prev = block->prev;
        prev->size += sizeof(*block) + block->size;
        prev->next = block->next;
        if (prev->next != NULL) {
            prev->next->prev = prev;
        } else {
            heap_tail = prev;
        }
    }

    irq_restore(flags);
}

void* kzalloc(size_t size) {
    uint8_t* memory = kmalloc(size);
    if (memory == NULL) {
        return NULL;
    }

    for (size_t i = 0; i < size; i++) {
        memory[i] = 0;
    }
    return memory;
}
