#ifndef PMM_H
#define PMM_H

#include <stdint.h>

int pmm_init(uint32_t magic, uint32_t mb_info_addr);
int pmm_memory_map_self_test(void);
uint32_t pmm_alloc_frame(void);
uint32_t pmm_alloc_frame_below(uint32_t max_addr);
/* Frees only an aligned frame currently owned by the PMM allocator. */
void pmm_free_frame(uint32_t phys_addr);
uint32_t pmm_get_total_frames(void);
uint32_t pmm_get_free_frames(void);
uint32_t pmm_get_bitmap_start(void);
uint32_t pmm_get_bitmap_end(void);

#endif
