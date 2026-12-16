#include "pmm.h"

#include "multiboot.h"
#include "serial.h"
#include "vga.h"

#include <stddef.h>
#include <stdint.h>

#define FRAME_SIZE 4096U
#define MAX_PHYS_ADDR 0x100000000ULL

typedef void (*mmap_callback_t)(uint64_t start, uint64_t end, uint32_t type);

static uint8_t* frame_bitmap;
static uint8_t* allocation_bitmap;
static uint32_t total_frames;
static uint32_t used_frames;
static uint32_t last_free_frame;
static uint32_t bitmap_end;

extern uint8_t _kernel_start[];
extern uint8_t _kernel_end[];

static void log_text(const char* text) {
    serial_write(text);
    vga_write(text, 0x0A);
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

static void log_hex64(uint64_t value) {
    static const char digits[] = "0123456789ABCDEF";
    char buffer[19] = "0x0000000000000000";

    for (size_t i = 0; i < 16; i++) {
        unsigned int shift = (unsigned int)((15 - i) * 4);
        buffer[i + 2] = digits[(value >> shift) & 0x0F];
    }

    serial_write(buffer);
    vga_write(buffer, 0x0E);
}

static void log_u32(uint32_t value) {
    char buffer[10];
    size_t length = 0;

    if (value == 0) {
        serial_write("0");
        vga_write("0", 0x0E);
        return;
    }

    while (value != 0) {
        buffer[length++] = (char)('0' + (value % 10));
        value /= 10;
    }

    while (length != 0) {
        char digit[2] = {buffer[--length], '\0'};
        serial_write(digit);
        vga_write(digit, 0x0E);
    }
}

static int mmap_walk(uint32_t mb_info_addr, mmap_callback_t callback) {
    const multiboot_info_t* info =
        (const multiboot_info_t*)(uintptr_t)mb_info_addr;
    uint64_t cursor;
    uint64_t map_end;

    if ((info->flags & MULTIBOOT_INFO_MEM_MAP) == 0) {
        return -1;
    }

    cursor = info->mmap_addr;
    map_end = cursor + info->mmap_length;
    if (map_end > MAX_PHYS_ADDR) {
        map_end = MAX_PHYS_ADDR;
    }

    while (cursor + sizeof(uint32_t) <= map_end) {
        const multiboot_mmap_entry_t* entry =
            (const multiboot_mmap_entry_t*)(uintptr_t)(uint32_t)cursor;
        uint64_t entry_size = (uint64_t)entry->size + sizeof(entry->size);
        uint64_t region_end;
        uint64_t region_start = entry->addr;

        if (entry->size < sizeof(*entry) - sizeof(entry->size) ||
            entry_size > map_end - cursor) {
            return -1;
        }

        if (entry->len > UINT64_MAX - region_start) {
            region_end = MAX_PHYS_ADDR;
        } else {
            region_end = region_start + entry->len;
            if (region_end > MAX_PHYS_ADDR) {
                region_end = MAX_PHYS_ADDR;
            }
        }

        if (region_start < MAX_PHYS_ADDR && region_end > region_start) {
            callback(region_start, region_end, entry->type);
        }

        cursor += entry_size;
    }

    return cursor == map_end ? 0 : -1;
}

static uint64_t highest_available_end;

static void reserve_range(uint64_t start, uint64_t end);

static const multiboot_info_t* bitmap_info;

static int ranges_overlap_u64(uint64_t a_start, uint64_t a_end,
                              uint64_t b_start, uint64_t b_end) {
    return a_start < b_end && b_start < a_end;
}

static uint64_t cstring_end(uint32_t address) {
    const volatile char* string;
    uint64_t length = 0;

    if (address == 0) {
        return 0;
    }
    string = (const volatile char*)(uintptr_t)address;
    while (length < 4096U && (uint64_t)address + length < MAX_PHYS_ADDR) {
        length++;
        if (string[length - 1U] == '\0') {
            break;
        }
    }
    return (uint64_t)address + length;
}

static uint64_t highest_boot_data_end(const multiboot_info_t* info,
                                         uint32_t info_addr) {
    uint64_t highest = (uint64_t)info_addr + sizeof(*info);
    uint64_t end;

#define TRACK_END(value) do { \
    uint64_t tracked_end = (value); \
    if (tracked_end <= highest_available_end && tracked_end > highest) { \
        highest = tracked_end; \
    } \
} while (0)

    TRACK_END((uint64_t)info->mmap_addr + info->mmap_length);
    if ((info->flags & MULTIBOOT_INFO_CMDLINE) != 0) {
        TRACK_END(cstring_end(info->cmdline));
    }
    if ((info->flags & MULTIBOOT_INFO_MODULES) != 0 &&
        info->mods_addr != 0 &&
        info->mods_count <= UINT32_MAX / sizeof(multiboot_module_t)) {
        const multiboot_module_t* modules =
            (const multiboot_module_t*)(uintptr_t)info->mods_addr;
        TRACK_END((uint64_t)info->mods_addr +
                  (uint64_t)info->mods_count * sizeof(multiboot_module_t));
        for (uint32_t i = 0; i < info->mods_count; i++) {
            TRACK_END(modules[i].mod_end);
            TRACK_END(cstring_end(modules[i].string));
        }
    }
    if ((info->flags & (MULTIBOOT_INFO_AOUT_SYMS |
                        MULTIBOOT_INFO_ELF_SHDR)) != 0) {
        uint32_t first;
        uint32_t second;
        uint32_t address;
        __builtin_memcpy(&first, &info->syms[0], sizeof(first));
        __builtin_memcpy(&second, &info->syms[4], sizeof(second));
        __builtin_memcpy(&address, &info->syms[8], sizeof(address));
        if ((info->flags & MULTIBOOT_INFO_AOUT_SYMS) != 0) {
            end = (uint64_t)address + first + second;
        } else if (second != 0 && first <= UINT32_MAX / second) {
            end = (uint64_t)address + (uint64_t)first * second;
        } else {
            end = address;
        }
        TRACK_END(end);
    }
    if ((info->flags & MULTIBOOT_INFO_DRIVES) != 0) {
        TRACK_END((uint64_t)info->drives_addr + info->drives_length);
    }
    if ((info->flags & MULTIBOOT_INFO_CONFIG) != 0) {
        TRACK_END((uint64_t)info->config_table + FRAME_SIZE);
    }
    if ((info->flags & MULTIBOOT_INFO_BOOT_LOADER) != 0) {
        TRACK_END(cstring_end(info->boot_loader_name));
    }
    if ((info->flags & MULTIBOOT_INFO_APM) != 0) {
        TRACK_END((uint64_t)info->apm_table + 20U);
    }
    if ((info->flags & MULTIBOOT_INFO_VBE) != 0) {
        TRACK_END((uint64_t)info->vbe_control_info + 512U);
        TRACK_END((uint64_t)info->vbe_mode_info + 256U);
    }
    if ((info->flags & MULTIBOOT_INFO_FRAMEBUFFER) != 0 &&
        info->framebuffer_pitch != 0 && info->framebuffer_height != 0) {
        uint64_t size = (uint64_t)info->framebuffer_pitch *
                        info->framebuffer_height;
        if (size <= MAX_PHYS_ADDR &&
            info->framebuffer_addr <= MAX_PHYS_ADDR - size) {
            TRACK_END(info->framebuffer_addr + size);
        }
    }

#undef TRACK_END
    return highest;
}

static int bitmap_overlaps_boot_data(uint64_t start, uint64_t end) {
    const multiboot_info_t* info = bitmap_info;
    uint64_t data_end;

    if (ranges_overlap_u64(start, end, (uint32_t)(uintptr_t)info,
                           (uint64_t)(uint32_t)(uintptr_t)info + sizeof(*info)) ||
        ranges_overlap_u64(start, end, info->mmap_addr,
                           (uint64_t)info->mmap_addr + info->mmap_length)) {
        return 1;
    }

    if ((info->flags & MULTIBOOT_INFO_CMDLINE) != 0) {
        data_end = cstring_end(info->cmdline);
        if (data_end != 0 &&
            ranges_overlap_u64(start, end, info->cmdline, data_end)) {
            return 1;
        }
    }

    if ((info->flags & MULTIBOOT_INFO_MODULES) != 0 &&
        info->mods_addr != 0 &&
        info->mods_count <= UINT32_MAX / sizeof(multiboot_module_t)) {
        const multiboot_module_t* modules =
            (const multiboot_module_t*)(uintptr_t)info->mods_addr;
        uint64_t descriptors_end = (uint64_t)info->mods_addr +
            (uint64_t)info->mods_count * sizeof(multiboot_module_t);
        if (ranges_overlap_u64(start, end, info->mods_addr, descriptors_end)) {
            return 1;
        }
        for (uint32_t i = 0; i < info->mods_count; i++) {
            if (ranges_overlap_u64(start, end, modules[i].mod_start,
                                   modules[i].mod_end)) {
                return 1;
            }
            data_end = cstring_end(modules[i].string);
            if (data_end != 0 &&
                ranges_overlap_u64(start, end, modules[i].string, data_end)) {
                return 1;
            }
        }
    }

    if ((info->flags & (MULTIBOOT_INFO_AOUT_SYMS |
                        MULTIBOOT_INFO_ELF_SHDR)) != 0) {
        uint32_t first;
        uint32_t second;
        uint32_t address;
        __builtin_memcpy(&first, &info->syms[0], sizeof(first));
        __builtin_memcpy(&second, &info->syms[4], sizeof(second));
        __builtin_memcpy(&address, &info->syms[8], sizeof(address));
        if ((info->flags & MULTIBOOT_INFO_AOUT_SYMS) != 0) {
            data_end = (uint64_t)address + first + second;
        } else if (second != 0 && first <= UINT32_MAX / second) {
            data_end = (uint64_t)address + (uint64_t)first * second;
        } else {
            data_end = address;
        }
        if (data_end > address &&
            ranges_overlap_u64(start, end, address, data_end)) {
            return 1;
        }
    }

    if ((info->flags & MULTIBOOT_INFO_DRIVES) != 0 &&
        ranges_overlap_u64(start, end, info->drives_addr,
                           (uint64_t)info->drives_addr + info->drives_length)) {
        return 1;
    }
    if ((info->flags & MULTIBOOT_INFO_CONFIG) != 0 &&
        ranges_overlap_u64(start, end, info->config_table,
                           (uint64_t)info->config_table + FRAME_SIZE)) {
        return 1;
    }
    if ((info->flags & MULTIBOOT_INFO_BOOT_LOADER) != 0) {
        data_end = cstring_end(info->boot_loader_name);
        if (data_end != 0 &&
            ranges_overlap_u64(start, end, info->boot_loader_name, data_end)) {
            return 1;
        }
    }
    if ((info->flags & MULTIBOOT_INFO_APM) != 0 &&
        ranges_overlap_u64(start, end, info->apm_table,
                           (uint64_t)info->apm_table + 20U)) {
        return 1;
    }
    if ((info->flags & MULTIBOOT_INFO_VBE) != 0 &&
        (ranges_overlap_u64(start, end, info->vbe_control_info,
                            (uint64_t)info->vbe_control_info + 512U) ||
         ranges_overlap_u64(start, end, info->vbe_mode_info,
                            (uint64_t)info->vbe_mode_info + 256U))) {
        return 1;
    }
    if ((info->flags & MULTIBOOT_INFO_FRAMEBUFFER) != 0 &&
        info->framebuffer_pitch != 0 && info->framebuffer_height != 0) {
        uint64_t size = (uint64_t)info->framebuffer_pitch *
                        info->framebuffer_height;
        if (size <= MAX_PHYS_ADDR &&
            info->framebuffer_addr <= MAX_PHYS_ADDR - size &&
            ranges_overlap_u64(start, end, info->framebuffer_addr,
                               info->framebuffer_addr + size)) {
            return 1;
        }
    }

    return 0;
}

static uint64_t bitmap_required_bytes;
static uint64_t bitmap_search_floor;
static uint64_t selected_bitmap_start;
static uint64_t selected_bitmap_end;

static uint64_t align_up_page(uint64_t value) {
    if (value > UINT64_MAX - (FRAME_SIZE - 1U)) {
        return UINT64_MAX;
    }
    return (value + FRAME_SIZE - 1U) & ~(uint64_t)(FRAME_SIZE - 1U);
}

static uint64_t bitmap_candidate_conflict_end;

static void find_bitmap_candidate_conflict(uint64_t start, uint64_t end,
                                           uint32_t type) {
    if (type != MULTIBOOT_MEMORY_AVAILABLE &&
        ranges_overlap_u64(selected_bitmap_start, selected_bitmap_end,
                           start, end) &&
        end > bitmap_candidate_conflict_end) {
        bitmap_candidate_conflict_end = end;
    }
}

static void find_bitmap_region(uint64_t start, uint64_t end,
                               uint32_t type) {
    uint64_t candidate;
    uint64_t previous_start = selected_bitmap_start;
    uint64_t previous_end = selected_bitmap_end;

    if (type != MULTIBOOT_MEMORY_AVAILABLE || end <= bitmap_search_floor) {
        return;
    }

    candidate = align_up_page(start > bitmap_search_floor ?
                              start : bitmap_search_floor);
    if (previous_start != 0 && candidate >= previous_start) {
        return;
    }

    while (candidate != UINT64_MAX &&
           candidate <= UINT32_MAX &&
           bitmap_required_bytes <= UINT64_MAX - candidate) {
        uint64_t candidate_end = align_up_page(
            candidate + bitmap_required_bytes);

        if (candidate_end <= candidate || candidate_end > end ||
            candidate_end > UINT32_MAX) {
            break;
        }

        if (bitmap_overlaps_boot_data(candidate, candidate_end)) {
            if (candidate > UINT64_MAX - FRAME_SIZE) {
                break;
            }
            candidate = align_up_page(candidate + FRAME_SIZE);
            continue;
        }

        selected_bitmap_start = candidate;
        selected_bitmap_end = candidate_end;
        bitmap_candidate_conflict_end = 0;
        if (mmap_walk((uint32_t)(uintptr_t)bitmap_info,
                      find_bitmap_candidate_conflict) != 0) {
            selected_bitmap_start = previous_start;
            selected_bitmap_end = previous_end;
            return;
        }

        if (bitmap_candidate_conflict_end == 0) {
            return;
        }

        candidate = align_up_page(bitmap_candidate_conflict_end);
        if (previous_start != 0 && candidate >= previous_start) {
            break;
        }
    }

    /* A failed region must not erase a valid candidate from an earlier one. */
    selected_bitmap_start = previous_start;
    selected_bitmap_end = previous_end;
}

static void reserve_cstring(uint32_t address) {
    const volatile char* string;
    uint64_t length = 0;

    if (address == 0) {
        return;
    }

    string = (const volatile char*)(uintptr_t)address;
    while (length < 4096U && (uint64_t)address + length < MAX_PHYS_ADDR) {
        length++;
        if (string[length - 1U] == '\0') {
            break;
        }
    }
    reserve_range(address, (uint64_t)address + length);
}

static void reserve_multiboot_payloads(const multiboot_info_t* info) {
    if ((info->flags & MULTIBOOT_INFO_CMDLINE) != 0) {
        reserve_cstring(info->cmdline);
    }

    if ((info->flags & MULTIBOOT_INFO_MODULES) != 0 &&
        info->mods_addr != 0 &&
        info->mods_count <= UINT32_MAX / sizeof(multiboot_module_t)) {
        const multiboot_module_t* modules =
            (const multiboot_module_t*)(uintptr_t)info->mods_addr;
        uint64_t descriptors_size =
            (uint64_t)info->mods_count * sizeof(multiboot_module_t);

        reserve_range(info->mods_addr,
                      (uint64_t)info->mods_addr + descriptors_size);
        for (uint32_t i = 0; i < info->mods_count; i++) {
            if (modules[i].mod_start < modules[i].mod_end) {
                reserve_range(modules[i].mod_start, modules[i].mod_end);
            }
            reserve_cstring(modules[i].string);
        }
    }

    if ((info->flags & MULTIBOOT_INFO_AOUT_SYMS) != 0) {
        uint32_t tabsize;
        uint32_t strsize;
        uint32_t addr;
        __builtin_memcpy(&tabsize, &info->syms[0], sizeof(tabsize));
        __builtin_memcpy(&strsize, &info->syms[4], sizeof(strsize));
        __builtin_memcpy(&addr, &info->syms[8], sizeof(addr));
        reserve_range(addr, (uint64_t)addr + tabsize + strsize);
    }

    if ((info->flags & MULTIBOOT_INFO_ELF_SHDR) != 0) {
        uint32_t count;
        uint32_t size;
        uint32_t addr;
        __builtin_memcpy(&count, &info->syms[0], sizeof(count));
        __builtin_memcpy(&size, &info->syms[4], sizeof(size));
        __builtin_memcpy(&addr, &info->syms[8], sizeof(addr));
        if (size != 0 && count <= UINT32_MAX / size) {
            reserve_range(addr, (uint64_t)addr + (uint64_t)count * size);
        }
    }

    if ((info->flags & MULTIBOOT_INFO_DRIVES) != 0) {
        reserve_range(info->drives_addr,
                      (uint64_t)info->drives_addr + info->drives_length);
    }
    if ((info->flags & MULTIBOOT_INFO_CONFIG) != 0) {
        reserve_range(info->config_table,
                      (uint64_t)info->config_table + FRAME_SIZE);
    }
    if ((info->flags & MULTIBOOT_INFO_BOOT_LOADER) != 0) {
        reserve_cstring(info->boot_loader_name);
    }
    if ((info->flags & MULTIBOOT_INFO_APM) != 0) {
        reserve_range(info->apm_table, (uint64_t)info->apm_table + 20U);
    }
    if ((info->flags & MULTIBOOT_INFO_VBE) != 0) {
        reserve_range(info->vbe_control_info,
                      (uint64_t)info->vbe_control_info + 512U);
        reserve_range(info->vbe_mode_info,
                      (uint64_t)info->vbe_mode_info + 256U);
    }
    if ((info->flags & MULTIBOOT_INFO_FRAMEBUFFER) != 0 &&
        info->framebuffer_pitch != 0 && info->framebuffer_height != 0) {
        uint64_t framebuffer_size =
            (uint64_t)info->framebuffer_pitch * info->framebuffer_height;
        if (framebuffer_size <= MAX_PHYS_ADDR &&
            info->framebuffer_addr <= MAX_PHYS_ADDR - framebuffer_size) {
            reserve_range(info->framebuffer_addr,
                          info->framebuffer_addr + framebuffer_size);
        }
    }
}



static void find_highest_available(uint64_t start, uint64_t end,
                                   uint32_t type) {
    (void)start;
    if (type == MULTIBOOT_MEMORY_AVAILABLE && end > highest_available_end) {
        highest_available_end = end;
    }
}

static int bitmap_is_used(uint32_t frame) {
    return (frame_bitmap[frame >> 3] & (uint8_t)(1U << (frame & 7U))) != 0;
}

static int bitmap_is_allocated(uint32_t frame) {
    return (allocation_bitmap[frame >> 3] &
            (uint8_t)(1U << (frame & 7U))) != 0;
}

static void set_frame_allocated(uint32_t frame) {
    allocation_bitmap[frame >> 3] |= (uint8_t)(1U << (frame & 7U));
}

static void clear_frame_allocated(uint32_t frame) {
    allocation_bitmap[frame >> 3] &= (uint8_t)~(1U << (frame & 7U));
}

static void set_frame_used(uint32_t frame) {
    uint8_t mask = (uint8_t)(1U << (frame & 7U));
    uint8_t* byte = &frame_bitmap[frame >> 3];

    if ((*byte & mask) == 0) {
        *byte |= mask;
        used_frames++;
    }
}

static void set_frame_free(uint32_t frame) {
    uint8_t mask = (uint8_t)(1U << (frame & 7U));
    uint8_t* byte = &frame_bitmap[frame >> 3];

    if ((*byte & mask) != 0) {
        *byte &= (uint8_t)~mask;
        used_frames--;
    }
}

static void mark_reserved_region(uint64_t start, uint64_t end,
                                 uint32_t type) {
    if (type != MULTIBOOT_MEMORY_AVAILABLE) {
        reserve_range(start, end);
    }
}

static void mark_available_region(uint64_t start, uint64_t end,
                                  uint32_t type) {
    uint64_t first_frame;
    uint64_t end_frame;

    if (type != MULTIBOOT_MEMORY_AVAILABLE) {
        return;
    }

    first_frame = (start + FRAME_SIZE - 1U) / FRAME_SIZE;
    end_frame = end / FRAME_SIZE;
    if (end_frame > total_frames) {
        end_frame = total_frames;
    }

    for (uint32_t frame = (uint32_t)first_frame;
         frame < (uint32_t)end_frame; frame++) {
        set_frame_free(frame);
    }
}

static void log_available_region(uint64_t start, uint64_t end,
                                 uint32_t type) {
    if (type != MULTIBOOT_MEMORY_AVAILABLE) {
        return;
    }

    log_text("[PMM] available ");
    log_hex64(start);
    log_text("-");
    log_hex64(end);
    log_text("\n");
}

static void reserve_range(uint64_t start, uint64_t end) {
    uint64_t first_frame;
    uint64_t end_frame;

    if (end > MAX_PHYS_ADDR) {
        end = MAX_PHYS_ADDR;
    }
    if (start >= end) {
        return;
    }

    first_frame = start / FRAME_SIZE;
    end_frame = (end + FRAME_SIZE - 1U) / FRAME_SIZE;
    if (end_frame > total_frames) {
        end_frame = total_frames;
    }

    for (uint32_t frame = (uint32_t)first_frame;
         frame < (uint32_t)end_frame; frame++) {
        set_frame_used(frame);
    }
}

static uint32_t synthetic_available_entries;
static uint32_t synthetic_reserved_entries;
static uint64_t synthetic_available_bytes;

static void count_synthetic_mmap_entry(uint64_t start, uint64_t end,
                                       uint32_t type) {
    if (type == MULTIBOOT_MEMORY_AVAILABLE) {
        synthetic_available_entries++;
        synthetic_available_bytes += end - start;
    } else {
        synthetic_reserved_entries++;
    }
}

int pmm_memory_map_self_test(void) {
    static multiboot_info_t synthetic_info;
    static multiboot_mmap_entry_t synthetic_entries[3];
    uint8_t test_bitmap[2] = {0xFF, 0xFF};
    uint8_t test_allocations[2] = {0, 0};
    uint8_t* saved_bitmap = frame_bitmap;
    uint8_t* saved_allocations = allocation_bitmap;
    uint32_t saved_total_frames = total_frames;
    uint32_t saved_used_frames = used_frames;
    uint32_t saved_last_free_frame = last_free_frame;
    const multiboot_info_t* saved_bitmap_info = bitmap_info;
    uint64_t saved_bitmap_required_bytes = bitmap_required_bytes;
    uint64_t saved_bitmap_search_floor = bitmap_search_floor;
    uint64_t saved_selected_bitmap_start = selected_bitmap_start;
    uint64_t saved_selected_bitmap_end = selected_bitmap_end;
    int result = 0;

    frame_bitmap = test_bitmap;
    allocation_bitmap = test_allocations;
    total_frames = 16;
    used_frames = 16;
    last_free_frame = 0;

    /* Two available ranges leave a deliberate hole at frames 6-8. */
    mark_available_region(0, 6U * FRAME_SIZE,
                          MULTIBOOT_MEMORY_AVAILABLE);
    mark_available_region(9U * FRAME_SIZE, 16U * FRAME_SIZE,
                          MULTIBOOT_MEMORY_AVAILABLE);

    /* A reserved map entry must win even when it overlaps available RAM. */
    mark_reserved_region(3U * FRAME_SIZE, 4U * FRAME_SIZE, 2U);

    /* Simulate a Multiboot module payload inside otherwise available RAM. */
    reserve_range(10U * FRAME_SIZE, 11U * FRAME_SIZE);

    for (uint32_t frame = 0; frame < 16; frame++) {
        int expected_used = frame == 3 || (frame >= 6 && frame <= 8) ||
                            frame == 10;
        if (bitmap_is_used(frame) != expected_used) {
            result = -1;
            break;
        }
    }

    if (used_frames != 5U) {
        result = -1;
    }

    /*
     * Exercise the real Multiboot memory-map parser using complete packed
     * structures stored in the kernel image, not only region callbacks.
     */
    synthetic_info.flags = MULTIBOOT_INFO_MEM_MAP;
    synthetic_info.mmap_addr =
        (uint32_t)(uintptr_t)&synthetic_entries[0];
    synthetic_info.mmap_length = sizeof(synthetic_entries);
    for (uint32_t i = 0; i < 3; i++) {
        synthetic_entries[i].size =
            sizeof(multiboot_mmap_entry_t) - sizeof(uint32_t);
        synthetic_entries[i].addr = (uint64_t)i * 0x10000U;
        synthetic_entries[i].len = 0x8000U;
        synthetic_entries[i].type =
            i == 1 ? 2U : MULTIBOOT_MEMORY_AVAILABLE;
    }

    synthetic_available_entries = 0;
    synthetic_reserved_entries = 0;
    synthetic_available_bytes = 0;
    if (mmap_walk((uint32_t)(uintptr_t)&synthetic_info,
                  count_synthetic_mmap_entry) != 0 ||
        synthetic_available_entries != 2U ||
        synthetic_reserved_entries != 1U ||
        synthetic_available_bytes != 0x10000U) {
        result = -1;
    }

    /* A truncated final entry must be rejected without a partial success. */
    synthetic_info.mmap_length -= 1U;
    if (mmap_walk((uint32_t)(uintptr_t)&synthetic_info,
                  count_synthetic_mmap_entry) == 0) {
        result = -1;
    }

    /*
     * The first otherwise-usable candidate overlaps a reserved map entry.
     * Selection must continue after that entry instead of failing PMM init.
     */
    synthetic_info.mmap_length =
        2U * sizeof(multiboot_mmap_entry_t);
    synthetic_entries[0].size =
        sizeof(multiboot_mmap_entry_t) - sizeof(uint32_t);
    synthetic_entries[0].addr = 0x00200000U;
    synthetic_entries[0].len = 0x10000U;
    synthetic_entries[0].type = MULTIBOOT_MEMORY_AVAILABLE;
    synthetic_entries[1].size =
        sizeof(multiboot_mmap_entry_t) - sizeof(uint32_t);
    synthetic_entries[1].addr = 0x00200000U;
    synthetic_entries[1].len = 0x2000U;
    synthetic_entries[1].type = 2U;

    bitmap_info = &synthetic_info;
    bitmap_search_floor = 0x00200000U;
    bitmap_required_bytes = 0x1000U;
    selected_bitmap_start = 0;
    selected_bitmap_end = 0;
    if (mmap_walk((uint32_t)(uintptr_t)&synthetic_info,
                  find_bitmap_region) != 0 ||
        selected_bitmap_start != 0x00202000U ||
        selected_bitmap_end != 0x00203000U) {
        result = -1;
    }

    bitmap_info = saved_bitmap_info;
    bitmap_required_bytes = saved_bitmap_required_bytes;
    bitmap_search_floor = saved_bitmap_search_floor;
    selected_bitmap_start = saved_selected_bitmap_start;
    selected_bitmap_end = saved_selected_bitmap_end;
    frame_bitmap = saved_bitmap;
    allocation_bitmap = saved_allocations;
    total_frames = saved_total_frames;
    used_frames = saved_used_frames;
    last_free_frame = saved_last_free_frame;
    return result;
}

int pmm_init(uint32_t magic, uint32_t mb_info_addr) {
    const multiboot_info_t* info;
    uint64_t bitmap_bytes;
    uint64_t kernel_start;
    uint64_t kernel_end_addr;
    uint32_t available_before_reserve;

    if (magic != MULTIBOOT_BOOTLOADER_MAGIC || mb_info_addr == 0) {
        return -1;
    }

    info = (const multiboot_info_t*)(uintptr_t)mb_info_addr;
    if ((info->flags & MULTIBOOT_INFO_MEM_MAP) == 0) {
        return -1;
    }

    highest_available_end = 0;
    if (mmap_walk(mb_info_addr, find_highest_available) != 0 ||
        highest_available_end == 0) {
        return -1;
    }

    total_frames = (uint32_t)(highest_available_end / FRAME_SIZE);
    if (total_frames == 0) {
        return -1;
    }

    bitmap_bytes = ((uint64_t)total_frames + 7U) / 8U;
    bitmap_required_bytes = bitmap_bytes * 2U;
    bitmap_search_floor = align_up_page(highest_boot_data_end(
        info, mb_info_addr) > (uint64_t)(uintptr_t)_kernel_end ?
        highest_boot_data_end(info, mb_info_addr) :
        (uint64_t)(uintptr_t)_kernel_end);
    selected_bitmap_start = 0;
    selected_bitmap_end = 0;
    bitmap_info = info;
    if (bitmap_search_floor == UINT64_MAX ||
        mmap_walk(mb_info_addr, find_bitmap_region) != 0 ||
        selected_bitmap_start == 0 ||
        selected_bitmap_end <= selected_bitmap_start) {
        return -1;
    }

    bitmap_end = (uint32_t)selected_bitmap_end;
    frame_bitmap = (uint8_t*)(uintptr_t)(uint32_t)selected_bitmap_start;
    allocation_bitmap = frame_bitmap + bitmap_bytes;
    for (uint64_t i = 0; i < bitmap_bytes; i++) {
        frame_bitmap[i] = 0xFF;
        allocation_bitmap[i] = 0;
    }
    used_frames = total_frames;
    last_free_frame = 0;

    if (mmap_walk(mb_info_addr, mark_available_region) != 0 ||
        mmap_walk(mb_info_addr, mark_reserved_region) != 0) {
        return -1;
    }

    available_before_reserve = total_frames - used_frames;
    kernel_start = (uintptr_t)_kernel_start;
    kernel_end_addr = (uintptr_t)_kernel_end;
    reserve_range(0, 0x00100000);
    reserve_range(kernel_start, kernel_end_addr);
    reserve_range(selected_bitmap_start, selected_bitmap_end);
    reserve_range(mb_info_addr, (uint64_t)mb_info_addr + sizeof(*info));
    reserve_range(info->mmap_addr,
                  (uint64_t)info->mmap_addr + info->mmap_length);
    reserve_multiboot_payloads(info);

    log_text("[PMM] map: ");
    if (mmap_walk(mb_info_addr, log_available_region) != 0) {
        return -1;
    }
    log_text("[PMM] frames total=");
    log_u32(total_frames);
    log_text(" free=");
    log_u32(available_before_reserve);
    log_text(" MiB-addressable=");
    log_u32(total_frames / 256U);
    log_text("\n[PMM] frames free after reservations=");
    log_u32(pmm_get_free_frames());
    log_text("\n[PMM] bitmap ");
    log_hex32((uint32_t)selected_bitmap_start);
    log_text("-");
    log_hex32(bitmap_end);
    log_text("\n");

    return 0;
}

uint32_t pmm_alloc_frame(void) {
    if (frame_bitmap == NULL) {
        return 0;
    }

    for (uint32_t offset = 0; offset < total_frames; offset++) {
        uint32_t frame = last_free_frame + offset;
        if (frame >= total_frames) {
            frame -= total_frames;
        }
        if (!bitmap_is_used(frame)) {
            set_frame_used(frame);
            set_frame_allocated(frame);
            last_free_frame = frame + 1U;
            if (last_free_frame >= total_frames) {
                last_free_frame = 0;
            }
            return frame * FRAME_SIZE;
        }
    }

    return 0;
}

uint32_t pmm_alloc_frame_below(uint32_t max_addr) {
    uint32_t frame_limit = max_addr / FRAME_SIZE;
    uint32_t start;

    if (frame_bitmap == NULL) {
        return 0;
    }
    if (frame_limit > total_frames) {
        frame_limit = total_frames;
    }
    if (frame_limit == 0) {
        return 0;
    }

    start = last_free_frame < frame_limit ? last_free_frame : 0;
    for (uint32_t offset = 0; offset < frame_limit; offset++) {
        uint32_t frame = start + offset;
        if (frame >= frame_limit) {
            frame -= frame_limit;
        }
        if (!bitmap_is_used(frame)) {
            set_frame_used(frame);
            set_frame_allocated(frame);
            last_free_frame = frame + 1U;
            if (last_free_frame >= total_frames) {
                last_free_frame = 0;
            }
            return frame * FRAME_SIZE;
        }
    }

    return 0;
}

void pmm_free_frame(uint32_t phys_addr) {
    uint32_t frame;

    if ((phys_addr & (FRAME_SIZE - 1U)) != 0 ||
        phys_addr == 0 || frame_bitmap == NULL ||
        allocation_bitmap == NULL) {
        return;
    }

    frame = phys_addr / FRAME_SIZE;
    if (frame >= total_frames || !bitmap_is_allocated(frame)) {
        return;
    }

    clear_frame_allocated(frame);
    set_frame_free(frame);
    if (frame < last_free_frame) {
        last_free_frame = frame;
    }
}

uint32_t pmm_get_total_frames(void) {
    return total_frames;
}

uint32_t pmm_get_free_frames(void) {
    return total_frames - used_frames;
}

uint32_t pmm_get_bitmap_start(void) {
    return (uint32_t)selected_bitmap_start;
}

uint32_t pmm_get_bitmap_end(void) {
    return bitmap_end;
}
