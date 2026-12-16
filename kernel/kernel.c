#include "gdt.h"
#include "heap.h"
#include "idt.h"
#include "io.h"
#include "ata.h"
#include "fat.h"
#include "keyboard.h"
#include "multiboot.h"
#include "paging.h"
#include "pic.h"
#include "pit.h"
#include "pmm.h"
#include "serial.h"
#include "shell.h"
#include "syscall.h"
#include "task.h"
#include "vfs.h"
#include "vga.h"

#include <stddef.h>
#include <stdint.h>

#define RING3_SELFTEST_TASK_COUNT 6U
#define RING3_PIT_TASK_A_INDEX 4U
#define RING3_PIT_TASK_B_INDEX 5U
#define RING3_SELFTEST_USER_DATA_FRAMES_PER_TASK 2U
#define RING3_SELFTEST_ADDRESS_SPACE_FRAMES_PER_TASK 3U
#define RING3_SELFTEST_FRAMES_PER_TASK \
    (RING3_SELFTEST_USER_DATA_FRAMES_PER_TASK + \
     RING3_SELFTEST_ADDRESS_SPACE_FRAMES_PER_TASK)

static void log_msg(const char* msg, uint8_t vga_color) {
    vga_write(msg, vga_color);
    serial_write(msg);
}

static __attribute__((noreturn)) void halt_kernel(void) {
    __asm__ volatile ("cli");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}

static int pmm_self_test(void) {
    uint32_t bitmap_start = pmm_get_bitmap_start();
    uint32_t bitmap_end = pmm_get_bitmap_end();
    uint32_t free_before = pmm_get_free_frames();
    uint32_t frame;

    if (pmm_memory_map_self_test() != 0 ||
        bitmap_start == 0 || bitmap_end <= bitmap_start) {
        return -1;
    }

    /* A reserved bitmap page must never become allocatable. */
    pmm_free_frame(bitmap_start);
    if (pmm_get_free_frames() != free_before) {
        return -1;
    }

    frame = pmm_alloc_frame();
    if (frame == 0 || (frame & (PAGE_SIZE - 1U)) != 0 ||
        (frame >= bitmap_start && frame < bitmap_end) ||
        pmm_get_free_frames() + 1U != free_before) {
        if (frame != 0) {
            pmm_free_frame(frame);
        }
        return -1;
    }

    /* Unaligned and duplicate frees must not alter allocator accounting. */
    pmm_free_frame(frame + 1U);
    if (pmm_get_free_frames() + 1U != free_before) {
        pmm_free_frame(frame);
        return -1;
    }

    pmm_free_frame(frame);
    if (pmm_get_free_frames() != free_before) {
        return -1;
    }
    pmm_free_frame(frame);
    return pmm_get_free_frames() == free_before ? 0 : -1;
}

static int ranges_overlap(uintptr_t first, size_t first_size,
                          uintptr_t second, size_t second_size) {
    return first < second + second_size && second < first + first_size;
}

static int heap_self_test(void) {
    uint8_t* first = kmalloc(32);
    uint8_t* second = kmalloc(64);
    uint8_t* zeroed = kzalloc(128);
    int test_ok = first != NULL && second != NULL && zeroed != NULL;

    if (!test_ok) {
        kfree(first);
        kfree(second);
        kfree(zeroed);
        return -1;
    }

    if (ranges_overlap((uintptr_t)first, 32, (uintptr_t)second, 64) ||
        ranges_overlap((uintptr_t)first, 32, (uintptr_t)zeroed, 128) ||
        ranges_overlap((uintptr_t)second, 64, (uintptr_t)zeroed, 128)) {
        test_ok = 0;
    }

    first[0] = 0xA5;
    second[0] = 0x5A;
    for (size_t i = 0; i < 128; i++) {
        if (zeroed[i] != 0) {
            test_ok = 0;
            break;
        }
    }

    kfree(second);
    kfree(first);
    kfree(zeroed);

    uint8_t* reused = kmalloc(3000);
    if (reused == NULL || reused != first) {
        test_ok = 0;
    }
    kfree(reused);

    uint8_t* large = kmalloc(5000);
    if (large == NULL) {
        return -1;
    }
    large[0] = 0xA5;
    large[4999] = 0x5A;
    if (large[0] != 0xA5 || large[4999] != 0x5A) {
        test_ok = 0;
    }
    kfree(large);

    return test_ok ? 0 : -1;
}

static void worker_a(void) {
    static const char starting[] = "[TASK A] preemption test start\n";
    static const char resumed[] = "[TASK A] preemption test resumed\n";

    for (uint32_t i = 0; i < 4; i++) {
        uint32_t* buffer = kmalloc(4 * sizeof(*buffer));
        if (buffer != NULL) {
            buffer[0] = i;
            kfree(buffer);
        }
        (void)syscall_write(starting, sizeof(starting) - 1);
        for (volatile uint32_t spin = 0; spin < 2000000U; spin++) {
        }
        (void)syscall_write(resumed, sizeof(resumed) - 1);
        (void)syscall_get_ticks();
        syscall_yield();
    }

    syscall_exit();
}

static void worker_b(void) {
    static const char starting[] = "[TASK B] preemption test start\n";
    static const char resumed[] = "[TASK B] preemption test resumed\n";

    for (uint32_t i = 0; i < 4; i++) {
        uint32_t* buffer = kmalloc(8 * sizeof(*buffer));
        if (buffer != NULL) {
            buffer[0] = i;
            kfree(buffer);
        }
        (void)syscall_write(starting, sizeof(starting) - 1);
        for (volatile uint32_t spin = 0; spin < 2000000U; spin++) {
        }
        (void)syscall_write(resumed, sizeof(resumed) - 1);
        syscall_yield();
    }

    syscall_exit();
}

static void syscall_tester(void) {
    static const char message[] = "[SYSCALL] WRITE/GET_TICKS/YIELD OK\n";
    static const char passed[] = "[SYSCALL] dispatcher OK\n";
    static const char failed[] = "[SYSCALL] result validation failed\n";
    int32_t write_result = syscall_write(message, sizeof(message) - 1);
    uint32_t ticks_before = syscall_get_ticks();
    int32_t yield_result = syscall0(SYS_YIELD);
    uint32_t ticks_after = syscall_get_ticks();
    int32_t invalid_write_result = syscall2(SYS_WRITE, 0, 1);

    if (write_result == (int32_t)(sizeof(message) - 1) &&
        yield_result == 0 && ticks_after >= ticks_before &&
        invalid_write_result == -14) {
        (void)syscall_write(passed, sizeof(passed) - 1);
    } else {
        (void)syscall_write(failed, sizeof(failed) - 1);
    }
    syscall_exit();
}

extern const uint8_t ring3_syscall_test_start[];
extern const uint8_t ring3_syscall_test_end[];
extern const uint8_t ring3_memory_fault_test_start[];
extern const uint8_t ring3_memory_fault_test_end[];
extern const uint8_t ring3_code_write_fault_test_start[];
extern const uint8_t ring3_code_write_fault_test_end[];
extern const uint8_t ring3_io_fault_test_start[];
extern const uint8_t ring3_io_fault_test_end[];
extern const uint8_t ring3_pit_preempt_a_start[];
extern const uint8_t ring3_pit_preempt_a_end[];
extern const uint8_t ring3_pit_preempt_b_start[];
extern const uint8_t ring3_pit_preempt_b_end[];

static uint32_t ring3_expected_free_frames;
static uint32_t ring3_user_preemptions_before;
static uint32_t ring3_user_task_ids[RING3_SELFTEST_TASK_COUNT];

static volatile uint32_t pit_test_a_counter;
static volatile uint32_t pit_test_b_counter;
static volatile uint32_t pit_test_context_failures;
static volatile uint32_t pit_test_a_started;
static volatile uint32_t pit_test_b_started;
static volatile uint32_t pit_test_complete;
static volatile uint32_t pit_preemption_ok;
static volatile uint32_t ring3_validation_complete;
static volatile uint32_t ring3_validation_ok;
static volatile uint32_t pit_stress_completed;
static volatile uint32_t pit_stress_ok;
static const char pit_stress_task_name[] = "stress-worker";

static __attribute__((noinline)) int pit_context_probe(uint32_t seed) {
    register uint32_t register_guard __asm__("ebx") = seed;
    uint32_t ticks_before = pit_get_ticks();

    while (pit_get_ticks() == ticks_before) {
        __asm__ volatile ("" : "+r"(register_guard));
    }

    return register_guard == seed;
}

static void pit_test_a(void) {
    volatile uint32_t stack_guard = 0x13579BDFU;
    pit_test_a_started = 1;

    for (;;) {
        if (stack_guard != 0x13579BDFU ||
            !pit_context_probe(0xA5A55A5AU)) {
            pit_test_context_failures++;
        }
        pit_test_a_counter++;
    }
}

static void pit_test_b(void) {
    volatile uint32_t stack_guard = 0x2468ACE0U;
    pit_test_b_started = 1;

    for (;;) {
        if (stack_guard != 0x2468ACE0U ||
            !pit_context_probe(0x5A5AA5A5U)) {
            pit_test_context_failures++;
        }
        pit_test_b_counter++;
    }
}

static int pit_stress_state_valid(void);
static void pit_stress_worker(void);

static void pit_preemption_monitor(void) {
    uint32_t a_start;
    uint32_t b_start;
    uint32_t ticks_start;
    task_scheduler_stats_t stats_before;
    task_scheduler_stats_t stats_after;
    int test_ok;

    while (!pit_test_a_started || !pit_test_b_started) {
        task_yield();
    }

    a_start = pit_test_a_counter;
    b_start = pit_test_b_counter;
    ticks_start = pit_get_ticks();
    task_scheduler_stats(&stats_before);

    while ((uint32_t)(pit_get_ticks() - ticks_start) < 5U) {
    }

    task_scheduler_stats(&stats_after);
    test_ok = pit_test_a_counter > a_start &&
              pit_test_b_counter > b_start &&
              (uint32_t)(pit_get_ticks() - ticks_start) >= 5U &&
              stats_after.context_switches > stats_before.context_switches &&
              stats_after.timer_preemptions >
                  stats_before.timer_preemptions &&
              pit_test_context_failures == 0;

    if (test_ok) {
        serial_write("[PIT] Timer interrupts verified\n");
        serial_write("[SCHED] Preemption without yield verified\n");
        serial_write("[SCHED] Task A progress verified\n");
        serial_write("[SCHED] Task B progress verified\n");
        serial_write("[SCHED] Context preservation verified\n");
        serial_write("[SCHED] context switches=");
        serial_write_hex(stats_after.context_switches -
                         stats_before.context_switches);
        serial_write(" timer preemptions=");
        serial_write_hex(stats_after.timer_preemptions -
                         stats_before.timer_preemptions);
        serial_write(" voluntary switches=");
        serial_write_hex(stats_after.voluntary_switches -
                         stats_before.voluntary_switches);
        serial_write("\n");
        pit_preemption_ok = 1;
    } else {
        serial_write("[TEST] PIT preemption FAILED ticks=");
        serial_write_hex((uint32_t)(pit_get_ticks() - ticks_start));
        serial_write(" A=");
        serial_write_hex(pit_test_a_counter - a_start);
        serial_write(" B=");
        serial_write_hex(pit_test_b_counter - b_start);
        serial_write(" switches=");
        serial_write_hex(stats_after.context_switches -
                         stats_before.context_switches);
        serial_write(" timer=");
        serial_write_hex(stats_after.timer_preemptions -
                         stats_before.timer_preemptions);
        serial_write(" context failures=");
        serial_write_hex(pit_test_context_failures);
        serial_write("\n");
    }

    while (!ring3_validation_complete) {
        task_yield();
    }

    if (ring3_validation_ok) {
        size_t allocated_before;
        size_t free_before;
        size_t allocated_after;
        size_t free_after;
        uint32_t stress_expected = 0;
        uint32_t free_frames_after_first_round = 0;
        int stress_ok = heap_get_stats(&allocated_before, &free_before) == 0;

        for (uint32_t round = 0; round < 3U && stress_ok; round++) {
            uint32_t round_expected = stress_expected + 4U;

            for (uint32_t i = 0; i < 4U; i++) {
                if (task_create(pit_stress_worker, 4096,
                                pit_stress_task_name) == 0) {
                    stress_ok = 0;
                    break;
                }
            }

            while (stress_ok &&
                   (pit_stress_completed < round_expected ||
                    !pit_stress_state_valid())) {
                task_yield();
            }
            stress_expected = round_expected;

            if (stress_ok &&
                (heap_get_stats(&allocated_after, &free_after) != 0 ||
                 allocated_after != allocated_before ||
                 free_after < free_before)) {
                stress_ok = 0;
            }

            if (round == 0 && stress_ok) {
                free_frames_after_first_round = pmm_get_free_frames();
            } else if (stress_ok &&
                       pmm_get_free_frames() != free_frames_after_first_round) {
                stress_ok = 0;
            }
        }

        if (stress_ok && stress_expected == 12U &&
            pit_stress_state_valid()) {
            serial_write("[SCHED] Stress test passed\n");
            pit_stress_ok = 1;
        } else {
            serial_write("[TEST] Scheduler stress test FAILED workers=");
            serial_write_hex(pit_stress_completed);
            serial_write("\n");
        }
    }

    pit_test_complete = 1;
    task_exit();
}

static int pit_stress_state_valid(void) {
    task_t snapshot[MAX_TASKS];
    size_t count = task_snapshot(snapshot, MAX_TASKS);
    int idle_ready = 0;

    for (size_t i = 0; i < count; i++) {
        if (snapshot[i].name == pit_stress_task_name) {
            return 0;
        }
        if (snapshot[i].name != NULL &&
            snapshot[i].name[0] == 'i' &&
            snapshot[i].name[1] == 'd' &&
            snapshot[i].name[2] == 'l' &&
            snapshot[i].name[3] == 'e' &&
            snapshot[i].name[4] == '\0' &&
            (snapshot[i].state == TASK_READY ||
             snapshot[i].state == TASK_RUNNING)) {
            idle_ready = 1;
        }
    }
    return idle_ready;
}

static void pit_stress_worker(void) {
    for (volatile uint32_t i = 0; i < 100000U; i++) {
    }
    pit_stress_completed++;
    syscall_exit();
}

static int has_boot_argument(uint32_t mb_info_addr, const char* expected) {
    const multiboot_info_t* info =
        (const multiboot_info_t*)(uintptr_t)mb_info_addr;
    const char* command_line;
    size_t expected_length = 0;
    size_t cursor = 0;

    if (expected == NULL || mb_info_addr == 0 ||
        (info->flags & MULTIBOOT_INFO_CMDLINE) == 0 ||
        info->cmdline == 0) {
        return 0;
    }
    while (expected[expected_length] != '\0') {
        expected_length++;
    }

    command_line = (const char*)(uintptr_t)info->cmdline;
    while (cursor < 256U && command_line[cursor] != '\0') {
        size_t start;
        size_t length;

        while (cursor < 256U &&
               (command_line[cursor] == ' ' ||
                command_line[cursor] == '\t')) {
            cursor++;
        }
        start = cursor;
        while (cursor < 256U && command_line[cursor] != '\0' &&
               command_line[cursor] != ' ' &&
               command_line[cursor] != '\t') {
            cursor++;
        }
        length = cursor - start;
        if (length == expected_length) {
            size_t i;
            for (i = 0; i < length; i++) {
                if (command_line[start + i] != expected[i]) {
                    break;
                }
            }
            if (i == length) {
                return 1;
            }
        }
    }
    return 0;
}

static int has_selftest_argument(uint32_t mb_info_addr) {
    return has_boot_argument(mb_info_addr, "ring3-selftest");
}

static int fs_test_text_equal(const char* first, const char* second) {
    size_t i = 0;
    while (first[i] != '\0' && second[i] != '\0') {
        if (first[i] != second[i]) {
            return 0;
        }
        i++;
    }
    return first[i] == second[i];
}

static int fs_test_write_all(int fd, const uint8_t* data, uint32_t length) {
    uint32_t offset = 0;
    while (offset < length) {
        int32_t written = vfs_write(fd, data + offset, length - offset);
        if (written <= 0) {
            return -1;
        }
        offset += (uint32_t)written;
    }
    return 0;
}

static int fs_test_write_path(const char* path, const uint8_t* data,
                              uint32_t length) {
    int fd = vfs_open(path, O_WRONLY | O_TRUNC);
    if (fd < 0) {
        if (vfs_create(path) != 0) {
            return -1;
        }
        fd = vfs_open(path, O_WRONLY | O_TRUNC);
    }
    if (fd < 0) {
        return -1;
    }
    int result = fs_test_write_all(fd, data, length);
    if (vfs_close(fd) != 0) {
        result = -1;
    }
    return result;
}

static int fs_test_read_matches(const char* path, const uint8_t* expected,
                                uint32_t expected_size) {
    uint8_t buffer[128];
    uint32_t size = 0;
    uint32_t offset = 0;
    int fd = vfs_open(path, O_RDONLY);
    if (fd < 0 || vfs_file_size(fd, &size) != 0 ||
        size != expected_size) {
        if (fd >= 0) {
            (void)vfs_close(fd);
        }
        return -1;
    }
    while (offset < expected_size) {
        uint32_t amount = expected_size - offset;
        if (amount > sizeof(buffer)) {
            amount = sizeof(buffer);
        }
        int32_t read = vfs_read(fd, buffer, amount);
        if (read <= 0 || (uint32_t)read > amount) {
            (void)vfs_close(fd);
            return -1;
        }
        for (uint32_t i = 0; i < (uint32_t)read; i++) {
            if (buffer[i] != expected[offset + i]) {
                (void)vfs_close(fd);
                return -1;
            }
        }
        offset += (uint32_t)read;
    }
    int32_t extra = vfs_read(fd, buffer, 1);
    int close_result = vfs_close(fd);
    return extra == 0 && close_result == 0 ? 0 : -1;
}

static int fs_test_read_range(const char* path, uint32_t offset,
                              const uint8_t* expected, uint32_t length) {
    uint8_t buffer[128];
    int fd = vfs_open(path, O_RDONLY);
    if (fd < 0 || vfs_seek(fd, offset) != 0) {
        if (fd >= 0) {
            (void)vfs_close(fd);
        }
        return -1;
    }
    uint32_t read_offset = 0;
    while (read_offset < length) {
        uint32_t amount = length - read_offset;
        if (amount > sizeof(buffer)) {
            amount = sizeof(buffer);
        }
        int32_t count = vfs_read(fd, buffer, amount);
        if (count <= 0 || (uint32_t)count > amount) {
            (void)vfs_close(fd);
            return -1;
        }
        for (uint32_t i = 0; i < (uint32_t)count; i++) {
            if (buffer[i] != expected[read_offset + i]) {
                (void)vfs_close(fd);
                return -1;
            }
        }
        read_offset += (uint32_t)count;
    }
    return vfs_close(fd);
}

typedef struct {
    const char* name;
    uint32_t count;
    uint32_t inode;
    int found;
} fs_test_directory_context_t;

static void fs_test_directory_entry(const vfs_node_t* node, void* context) {
    fs_test_directory_context_t* result =
        (fs_test_directory_context_t*)context;
    result->count++;
    if (fs_test_text_equal(node->name, result->name)) {
        result->found = 1;
        result->inode = node->inode;
    }
}

static __attribute__((noreturn)) void fs_test_fail(const char* reason) {
    serial_write("[FAT16] FAIL ");
    serial_write(reason);
    serial_write("\n");
    outb(0xF4, 0x11);
    halt_kernel();
}

static void fs_test_vfs_descriptor_exhaustion(void) {
    static const uint8_t original[] = "descriptor exhaustion preserves data";
    int descriptors[VFS_MAX_FILES];

    if (fs_test_write_path("/FSTEST/FDTRUNC.TXT", original,
                           sizeof(original) - 1U) != 0) {
        fs_test_fail("descriptor exhaustion test setup failed");
    }
    for (uint32_t i = 0; i < VFS_MAX_FILES; i++) {
        descriptors[i] = vfs_open("/FSTEST/FDTRUNC.TXT", O_RDONLY);
        if (descriptors[i] < 0) {
            fs_test_fail("could not occupy all VFS descriptors");
        }
    }
    if (vfs_open("/FSTEST/FDTRUNC.TXT", O_WRONLY | O_TRUNC) >= 0) {
        fs_test_fail("O_TRUNC unexpectedly succeeded with full descriptor table");
    }
    for (uint32_t i = 0; i < VFS_MAX_FILES; i++) {
        if (vfs_close(descriptors[i]) != 0) {
            fs_test_fail("descriptor close failed after exhaustion");
        }
    }
    if (fs_test_read_matches("/FSTEST/FDTRUNC.TXT", original,
                             sizeof(original) - 1U) != 0) {
        fs_test_fail("failed O_TRUNC changed original file contents");
    }
    int fd = vfs_open("/FSTEST/FDTRUNC.TXT", O_RDONLY);
    if (fd < 0 || vfs_close(fd) != 0) {
        if (fd >= 0) {
            (void)vfs_close(fd);
        }
        fs_test_fail("VFS descriptor was not reusable");
    }
    serial_write("[VFS] O_TRUNC descriptor exhaustion preserved contents\n");
}

static void fs_test_malformed_unlink_phase(void) {
    uint8_t victim_data[512];
    uint8_t keeper_data[512];
    fs_test_directory_context_t directory;

    for (uint32_t i = 0; i < sizeof(victim_data); i++) {
        victim_data[i] = (uint8_t)(i * 17U + 3U);
        keeper_data[i] = (uint8_t)(i * 29U + 7U);
    }
    if (vfs_unlink("/FSTEST/VICTIM.BIN") == 0 ||
        fs_test_read_matches("/FSTEST/VICTIM.BIN", victim_data,
                             sizeof(victim_data)) != 0 ||
        fs_test_read_matches("/FSTEST/KEEPER.BIN", keeper_data,
                             sizeof(keeper_data)) != 0) {
        fs_test_fail("malformed unlink damaged a shared file chain");
    }

    directory.name = "VICTIM.BIN";
    directory.count = 0;
    directory.inode = 0;
    directory.found = 0;
    if (vfs_list("/FSTEST", fs_test_directory_entry, &directory) != 0 ||
        !directory.found) {
        fs_test_fail("malformed unlink removed the victim directory entry");
    }
    directory.name = "KEEPER.BIN";
    directory.count = 0;
    directory.inode = 0;
    directory.found = 0;
    if (vfs_list("/FSTEST", fs_test_directory_entry, &directory) != 0 ||
        !directory.found) {
        fs_test_fail("malformed unlink removed the keeper directory entry");
    }

    serial_write("[FAT16] Malformed shared chain unlink rejected safely\n");
    serial_write("[TEST] ALL PASS\n");
    outb(0xF4, 0x10);
    halt_kernel();
}

static void fs_test_write_phase(void) {
    static const uint8_t small_data[] = "GingerOS FAT16 persistence\n";
    static const uint8_t nested_data[] = "Nested directory survived reboot\n";
    static const uint8_t short_data[] = "short";
    uint8_t large_data[3U * 512U + 37U];
    uint8_t spacer_data[512];
    uint8_t sector_data[512];
    uint8_t victim_data[512];
    uint8_t keeper_data[512];
    uint8_t trunc_data[600];
    char overlong_path[sizeof("/FSTEST/") + VFS_NAME_MAX];
    fs_test_directory_context_t directory;
    uint32_t size = 0;
    uint32_t fill_cluster;
    int fd;

    if (vfs_mkdir("/FSTEST") != 0 ||
        vfs_mkdir("/FSTEST/NEST") != 0) {
        fs_test_fail("directory creation failed");
    }
    {
        static const char prefix[] = "/FSTEST/";
        size_t prefix_length = sizeof(prefix) - 1U;
        for (size_t i = 0; i < prefix_length; i++) {
            overlong_path[i] = prefix[i];
        }
        for (size_t i = 0; i < VFS_NAME_MAX; i++) {
            overlong_path[prefix_length + i] = 'A';
        }
        overlong_path[prefix_length + VFS_NAME_MAX] = '\0';
    }
    if (vfs_create(overlong_path) == 0 ||
        vfs_mkdir(overlong_path) == 0) {
        fs_test_fail("VFS accepted an overlong final path component");
    }
    serial_write("[VFS] Overlong path components rejected\n");
    if (vfs_create("/FSTEST/EMPTY.BIN") != 0) {
        fs_test_fail("empty file creation failed");
    }
    fd = vfs_open("/FSTEST/EMPTY.BIN", O_RDONLY);
    if (fd < 0 || vfs_file_size(fd, &size) != 0 || size != 0 ||
        vfs_read(fd, sector_data, 1) != 0) {
        fs_test_fail("empty file read failed");
    }
    (void)vfs_close(fd);

    if (fs_test_write_path("/FSTEST/SMALL.TXT", small_data,
                           sizeof(small_data) - 1U) != 0) {
        fs_test_fail("small file write failed");
    }
    for (uint32_t i = 0; i < sizeof(large_data); i++) {
        large_data[i] = (uint8_t)(i * 37U + 11U);
    }
    for (uint32_t i = 0; i < sizeof(spacer_data); i++) {
        spacer_data[i] = (uint8_t)(0xA5U ^ i);
    }
    if (vfs_create("/FSTEST/LARGE.BIN") != 0 ||
        (fd = vfs_open("/FSTEST/LARGE.BIN", O_WRONLY)) < 0 ||
        fs_test_write_all(fd, large_data, 512) != 0 ||
        vfs_close(fd) != 0 ||
        fs_test_write_path("/FSTEST/SPACER.BIN", spacer_data,
                           sizeof(spacer_data)) != 0 ||
        (fd = vfs_open("/FSTEST/LARGE.BIN", O_WRONLY)) < 0 ||
        vfs_seek(fd, 512) != 0 ||
        fs_test_write_all(fd, large_data + 512,
                          sizeof(large_data) - 512U) != 0 ||
        vfs_close(fd) != 0) {
        fs_test_fail("fragmented multi-cluster write failed");
    }
    if (fs_test_write_path("/FSTEST/NEST/NESTED.TXT", nested_data,
                           sizeof(nested_data) - 1U) != 0) {
        fs_test_fail("nested file write failed");
    }

    for (uint32_t i = 0; i < sizeof(trunc_data); i++) {
        trunc_data[i] = (uint8_t)(i ^ 0x6DU);
    }
    if (fs_test_write_path("/FSTEST/TRUNC.TXT", trunc_data,
                           sizeof(trunc_data)) != 0 ||
        (fd = vfs_open("/FSTEST/TRUNC.TXT", O_WRONLY | O_TRUNC)) < 0 ||
        fs_test_write_all(fd, short_data, sizeof(short_data) - 1U) != 0 ||
        vfs_close(fd) != 0 ||
        fs_test_read_matches("/FSTEST/TRUNC.TXT", short_data,
                             sizeof(short_data) - 1U) != 0) {
        fs_test_fail("file truncation and overwrite failed");
    }
    if (fs_test_read_matches("/FSTEST/SMALL.TXT", small_data,
                             sizeof(small_data) - 1U) != 0 ||
        fs_test_read_matches("/FSTEST/LARGE.BIN", large_data,
                             sizeof(large_data)) != 0 ||
        fs_test_read_range("/FSTEST/LARGE.BIN", 496,
                           large_data + 496, 64) != 0 ||
        fs_test_read_matches("/FSTEST/NEST/NESTED.TXT", nested_data,
                             sizeof(nested_data) - 1U) != 0) {
        fs_test_fail("read-after-write comparison failed");
    }
    fs_test_vfs_descriptor_exhaustion();
    if (vfs_open("/FSTEST/MISSING.TXT", O_RDONLY) >= 0 ||
        vfs_create("/FSTEST/SMALL.TXT") == 0 ||
        vfs_unlink("/FSTEST/NEST") == 0 ||
        vfs_unlink("/FSTEST") == 0) {
        fs_test_fail("missing path or non-empty directory check failed");
    }
    if (vfs_unlink("/FSTEST/SPACER.BIN") != 0 ||
        vfs_open("/FSTEST/SPACER.BIN", O_RDONLY) >= 0) {
        fs_test_fail("file unlink failed");
    }

    if (vfs_create("/FSTEST/FILL.BIN") != 0 ||
        (fd = vfs_open("/FSTEST/FILL.BIN", O_WRONLY)) < 0) {
        fs_test_fail("volume-full test setup failed");
    }
    for (uint32_t i = 0; i < sizeof(sector_data); i++) {
        sector_data[i] = (uint8_t)(i * 13U + 7U);
    }
    uint32_t bytes_written = 0;
    for (;;) {
        int32_t written = vfs_write(fd, sector_data, sizeof(sector_data));
        if (written < 0) {
            break;
        }
        if (written != (int32_t)sizeof(sector_data)) {
            fs_test_fail("unexpected partial sector write");
        }
        bytes_written += (uint32_t)written;
    }
    int size_result = vfs_file_size(fd, &size);
    if (bytes_written != 22U * sizeof(sector_data) ||
        size_result != 0 || size != bytes_written) {
        serial_write("[FAT16] volume fill bytes=");
        serial_write_hex(bytes_written);
        serial_write(" file size=");
        serial_write_hex(size);
        serial_write(" expected=");
        serial_write_hex(22U * sizeof(sector_data));
        serial_write("\n");
        fs_test_fail("volume-full handling or cleanup failed");
    }
    directory.name = "FILL.BIN";
    directory.count = 0;
    directory.inode = 0;
    directory.found = 0;
    if (vfs_list("/FSTEST", fs_test_directory_entry, &directory) != 0 ||
        !directory.found || directory.inode < 2) {
        fs_test_fail("volume-full file cluster could not be inspected");
    }
    fill_cluster = directory.inode;
    if (vfs_close(fd) != 0 || vfs_unlink("/FSTEST/FILL.BIN") != 0) {
        fs_test_fail("volume-full handling or cleanup failed");
    }
    serial_write("[FAT16] Volume full handled without corruption\n");
    if (fs_test_write_path("/FSTEST/RECOVER.BIN", sector_data,
                           sizeof(sector_data)) != 0 ||
        fs_test_read_matches("/FSTEST/RECOVER.BIN", sector_data,
                             sizeof(sector_data)) != 0) {
        fs_test_fail("freed cluster was not reusable");
    }
    directory.name = "RECOVER.BIN";
    directory.count = 0;
    directory.inode = 0;
    directory.found = 0;
    if (vfs_list("/FSTEST", fs_test_directory_entry, &directory) != 0 ||
        !directory.found || directory.inode != fill_cluster) {
        fs_test_fail("freed FAT cluster was not reused");
    }
    serial_write("[FAT16] Cluster reclamation verified\n");

    for (uint32_t i = 0; i < sizeof(victim_data); i++) {
        victim_data[i] = (uint8_t)(i * 17U + 3U);
        keeper_data[i] = (uint8_t)(i * 29U + 7U);
    }
    if (fs_test_write_path("/FSTEST/VICTIM.BIN", victim_data,
                           sizeof(victim_data)) != 0 ||
        fs_test_write_path("/FSTEST/KEEPER.BIN", keeper_data,
                           sizeof(keeper_data)) != 0 ||
        fs_test_write_path("/FSTEST/GONE.BIN", sector_data,
                           sizeof(sector_data)) != 0 ||
        vfs_unlink("/FSTEST/GONE.BIN") != 0 ||
        vfs_open("/FSTEST/GONE.BIN", O_RDONLY) >= 0) {
        fs_test_fail("successful unlink did not remove the file");
    }

    serial_write("[FAT16] Write phase completed\n");
    serial_write("[TEST] ALL PASS\n");
    outb(0xF4, 0x10);
    halt_kernel();
}

static void fs_test_verify_phase(void) {
    static const uint8_t small_data[] = "GingerOS FAT16 persistence\n";
    static const uint8_t nested_data[] = "Nested directory survived reboot\n";
    static const uint8_t short_data[] = "short";
    static const uint8_t fdtrunc_data[] =
        "descriptor exhaustion preserves data";
    uint8_t large_data[3U * 512U + 37U];
    uint8_t sector_data[512];
    uint8_t victim_data[512];
    uint8_t keeper_data[512];
    fs_test_directory_context_t directory;

    serial_write("[FAT16] Reboot verification started\n");
    for (uint32_t i = 0; i < sizeof(large_data); i++) {
        large_data[i] = (uint8_t)(i * 37U + 11U);
    }
    for (uint32_t i = 0; i < sizeof(sector_data); i++) {
        sector_data[i] = (uint8_t)(i * 13U + 7U);
        victim_data[i] = (uint8_t)(i * 17U + 3U);
        keeper_data[i] = (uint8_t)(i * 29U + 7U);
    }
    if (fs_test_read_matches("/FSTEST/SMALL.TXT", small_data,
                             sizeof(small_data) - 1U) != 0) {
        fs_test_fail("small file persistence mismatch");
    }
    serial_write("[FAT16] Small file persistence OK\n");
    if (fs_test_read_matches("/FSTEST/LARGE.BIN", large_data,
                             sizeof(large_data)) != 0 ||
        fs_test_read_range("/FSTEST/LARGE.BIN", 496,
                           large_data + 496, 64) != 0) {
        fs_test_fail("multi-cluster file persistence mismatch");
    }
    serial_write("[FAT16] Multi-cluster persistence OK\n");
    if (fs_test_read_matches("/FSTEST/NEST/NESTED.TXT", nested_data,
                             sizeof(nested_data) - 1U) != 0 ||
        fs_test_read_matches("/FSTEST/EMPTY.BIN", NULL, 0) != 0 ||
        fs_test_read_matches("/FSTEST/TRUNC.TXT", short_data,
                             sizeof(short_data) - 1U) != 0 ||
        fs_test_read_matches("/FSTEST/RECOVER.BIN", sector_data,
                             sizeof(sector_data)) != 0 ||
        fs_test_read_matches("/FSTEST/FDTRUNC.TXT", fdtrunc_data,
                             sizeof(fdtrunc_data) - 1U) != 0 ||
        fs_test_read_matches("/FSTEST/VICTIM.BIN", victim_data,
                             sizeof(victim_data)) != 0 ||
        fs_test_read_matches("/FSTEST/KEEPER.BIN", keeper_data,
                             sizeof(keeper_data)) != 0) {
        fs_test_fail("nested or truncated file persistence mismatch");
    }
    directory.name = "NEST";
    directory.count = 0;
    directory.inode = 0;
    directory.found = 0;
    if (vfs_list("/FSTEST", fs_test_directory_entry, &directory) != 0 ||
        !directory.found ||
        vfs_open("/FSTEST/SPACER.BIN", O_RDONLY) >= 0 ||
        vfs_open("/FSTEST/FILL.BIN", O_RDONLY) >= 0 ||
        vfs_open("/FSTEST/GONE.BIN", O_RDONLY) >= 0) {
        fs_test_fail("directory or deletion state did not persist");
    }
    serial_write("[VFS] Nested directory persistence OK\n");
    serial_write("[FAT16] Persistence tests passed\n");
    serial_write("[TEST] ALL PASS\n");
    outb(0xF4, 0x10);
    halt_kernel();
}

static void ring3_test_monitor(void) {
    task_scheduler_stats_t stats;
    task_user_timer_stats_t user_task_stats[RING3_SELFTEST_TASK_COUNT] = {0};
    uint32_t user_timer_preemptions;
    uint64_t tracked_preemptions;
    int task_stats_available;
    int user_tasks_exited = 1;

    while (task_user_reaped_count() < RING3_SELFTEST_TASK_COUNT) {
        task_yield();
    }

    task_stats_available = 1;
    tracked_preemptions = 0;
    for (size_t i = 0; i < RING3_SELFTEST_TASK_COUNT; i++) {
        if (task_get_user_timer_stats(ring3_user_task_ids[i],
                                      &user_task_stats[i]) != 0) {
            task_stats_available = 0;
            user_tasks_exited = 0;
        } else {
            tracked_preemptions += user_task_stats[i].timer_preemptions;
            if (!user_task_stats[i].exited) {
                user_tasks_exited = 0;
            }
        }
    }

    task_scheduler_stats(&stats);
    user_timer_preemptions =
        stats.user_timer_preemptions - ring3_user_preemptions_before;
    if (task_user_reaped_count() == RING3_SELFTEST_TASK_COUNT &&
        pmm_get_free_frames() == ring3_expected_free_frames &&
        task_stats_available &&
        user_task_stats[RING3_PIT_TASK_A_INDEX].timer_preemptions >= 1U &&
        user_task_stats[RING3_PIT_TASK_B_INDEX].timer_preemptions >= 1U &&
        user_tasks_exited &&
        tracked_preemptions == user_timer_preemptions &&
        task_user_exception_count(14) == 2U &&
        task_user_exception_count(13) == 1U &&
        task_user_kernel_fault_count() == 1U &&
        task_user_code_write_fault_count() == 1U &&
        task_user_io_fault_count() == 1U) {
        serial_write("[PAGING] user/kernel and code/stack permissions OK\n");
        serial_write("[PAGING] kernel supervisor fault trapped\n");
        serial_write("[PAGING] user code write denied\n");
        serial_write("[TSS] Ring 3 port I/O denied\n");
        serial_write("[SCHED] Ring 3 yield return verified\n");
        serial_write("[RING3-SCHED] Task A timer preemptions verified: ");
        serial_write_hex(
            user_task_stats[RING3_PIT_TASK_A_INDEX].timer_preemptions);
        serial_write("\n");
        serial_write("[RING3-SCHED] Task B timer preemptions verified: ");
        serial_write_hex(
            user_task_stats[RING3_PIT_TASK_B_INDEX].timer_preemptions);
        serial_write("\n");
        serial_write("[SCHED] Ring 3 PIT preemption verified; total user timer preemptions=");
        serial_write_hex(user_timer_preemptions);
        serial_write("\n");
        serial_write("[TASK] Ring 3 exit and resource teardown OK\n");
        serial_write("[PMM] Ring 3 frame reclamation OK\n");
        ring3_validation_ok = 1;
    } else {
        serial_write("[TEST] expected free frames=");
        serial_write_hex(ring3_expected_free_frames);
        serial_write(" actual=");
        serial_write_hex(pmm_get_free_frames());
        serial_write("\n[TEST] reaped=");
        serial_write_hex(task_user_reaped_count());
        serial_write(" pf=");
        serial_write_hex(task_user_exception_count(14));
        serial_write(" gp=");
        serial_write_hex(task_user_exception_count(13));
        serial_write(" task A preemptions=");
        serial_write_hex(
            user_task_stats[RING3_PIT_TASK_A_INDEX].timer_preemptions);
        serial_write(" exited=");
        serial_write_hex(
            (uint32_t)user_task_stats[RING3_PIT_TASK_A_INDEX].exited);
        serial_write(" task B preemptions=");
        serial_write_hex(
            user_task_stats[RING3_PIT_TASK_B_INDEX].timer_preemptions);
        serial_write(" exited=");
        serial_write_hex(
            (uint32_t)user_task_stats[RING3_PIT_TASK_B_INDEX].exited);
        serial_write(" user timer total=");
        serial_write_hex(user_timer_preemptions);
        serial_write(" tracked total=");
        serial_write_hex((uint32_t)tracked_preemptions);
        serial_write("\n");
        serial_write("[TEST] Ring 3 validation FAILED\n");
    }

    for (size_t i = 0; i < RING3_SELFTEST_TASK_COUNT; i++) {
        task_unwatch_user_timer_stats(ring3_user_task_ids[i]);
    }
    ring3_validation_complete = 1;
    while (!pit_test_complete) {
        task_yield();
    }

    if (ring3_validation_ok && pit_preemption_ok && pit_stress_ok) {
        serial_write("[TEST] ALL PASS\n");
        outb(0xF4, 0x10);
    } else {
        serial_write("[TEST] SCHEDULER OR RING3 VALIDATION FAILED\n");
        outb(0xF4, 0x11);
    }

    for (;;) {
        __asm__ volatile ("cli; hlt");
    }
}

void kernel_main(uint32_t magic, uint32_t mb_info_addr) {
    int selftest_mode = has_selftest_argument(mb_info_addr);
    int fs_write_test = has_boot_argument(mb_info_addr, "fat16-write-test");
    int fs_unlink_test = has_boot_argument(mb_info_addr,
                                           "fat16-unlink-test");
    int fs_verify_test = has_boot_argument(mb_info_addr, "fat16-verify-test");
    int filesystem_mounted = 0;

    __asm__ volatile ("cli");
    vga_clear(0x07);
    int ser_ok = serial_init();

    log_msg("[FASE 6] Kernel avviato\n", 0x0A);
    if (ser_ok == 0) {
        serial_write("[SERIAL] COM1 inizializzata a 115200 8N1\n");
        vga_write("[OK] Seriale COM1 pronta\n", 0x0B);
    } else {
        vga_write("[WARN] Seriale COM1 non disponibile\n", 0x0E);
    }

    gdt_init();
    log_msg("[GDT] Tabella caricata\n", 0x0A);

    idt_init();
    log_msg("[IDT] Eccezioni, IRQ e syscall 0x80 caricati\n", 0x0A);
    if (syscall_init() != 0) {
        log_msg("[SYSCALL] Inizializzazione fallita\n", 0x0C);
        halt_kernel();
    }
    log_msg("[SYSCALL] int 0x80 pronto\n", 0x0A);

    if (pmm_init(magic, mb_info_addr) != 0) {
        log_msg("[PMM] Inizializzazione fallita\n", 0x0C);
        halt_kernel();
    }

    if (pmm_self_test() != 0) {
        log_msg("[PMM] Test alloc/free fallito\n", 0x0C);
        halt_kernel();
    }
    log_msg("[PMM] Test alloc/free OK\n", 0x0A);

    if (paging_init() != 0 || !paging_is_enabled()) {
        log_msg("[PAGING] Inizializzazione fallita\n", 0x0C);
        halt_kernel();
    }
    log_msg("[PAGING] Bootstrap identity/direct map attive; CR0.PG=1\n",
            0x0A);

    if (heap_init() != 0 || heap_self_test() != 0) {
        log_msg("[HEAP] Test allocazione/coalescing fallito\n", 0x0C);
        halt_kernel();
    }
    log_msg("[HEAP] kmalloc/kzalloc/kfree test OK\n", 0x0A);

    if (ata_init() == 0) {
        uint8_t boot_sector[512];
        if (ata_read_sectors(0, 1, boot_sector) == 0) {
            serial_write("[ATA] Primary master ready; boot signature 0x");
            static const char hex[] = "0123456789ABCDEF";
            char signature[4] = {
                hex[boot_sector[511] >> 4],
                hex[boot_sector[511] & 0x0F],
                hex[boot_sector[510] >> 4],
                hex[boot_sector[510] & 0x0F]
            };
            serial_write_char(signature[0]);
            serial_write_char(signature[1]);
            serial_write_char(signature[2]);
            serial_write_char(signature[3]);
            serial_write("\n");
        } else {
            log_msg("[ATA] Boot sector read failed\n", 0x0E);
        }
    } else {
        log_msg("[ATA] No primary-master disk detected\n", 0x0E);
    }

    if (vfs_init() != 0) {
        log_msg("[VFS] Initialization failed\n", 0x0C);
        halt_kernel();
    }
    vfs_node_t* root = fat_mount();
    if (root != NULL && vfs_mount_root(root) == 0) {
        filesystem_mounted = 1;
        log_msg("[FAT16] Root filesystem mounted\n", 0x0A);
    } else {
        log_msg("[FAT16] Mount unavailable; shell remains active\n", 0x0E);
    }

    pic_init();
    log_msg("[PIC] Remap 0x20/0x28; tutti gli IRQ mascherati\n", 0x0A);

    if (pit_init(100) == 0) {
        log_msg("[PIT] 100 Hz, IRQ0 smascherato\n", 0x0A);
    } else {
        log_msg("[WARN] Inizializzazione PIT fallita\n", 0x0E);
    }

    if (keyboard_init() == 0) {
        log_msg("[KEYBOARD] IRQ1 smascherato\n", 0x0A);
    } else {
        log_msg("[WARN] Inizializzazione tastiera fallita\n", 0x0E);
    }

    if (task_init() != 0) {
        log_msg("[TASK] Creazione dei thread fallita\n", 0x0C);
        halt_kernel();
    }

    if (fs_write_test + fs_unlink_test + fs_verify_test > 1) {
        fs_test_fail("conflicting filesystem test boot arguments");
    } else if (fs_write_test || fs_unlink_test || fs_verify_test) {
        if (!filesystem_mounted) {
            fs_test_fail("FAT16 test volume did not mount");
        }
        if (fs_write_test) {
            fs_test_write_phase();
        } else if (fs_unlink_test) {
            fs_test_malformed_unlink_phase();
        } else {
            fs_test_verify_phase();
        }
    } else if (selftest_mode) {
        ring3_user_task_ids[0] = task_create_user(
            ring3_syscall_test_start,
            (size_t)(ring3_syscall_test_end - ring3_syscall_test_start),
            PAGE_SIZE, "ring3-syscall");
        ring3_user_task_ids[1] = task_create_user(
            ring3_memory_fault_test_start,
            (size_t)(ring3_memory_fault_test_end -
                     ring3_memory_fault_test_start),
            PAGE_SIZE, "ring3-memory-fault");
        ring3_user_task_ids[2] = task_create_user(
            ring3_code_write_fault_test_start,
            (size_t)(ring3_code_write_fault_test_end -
                     ring3_code_write_fault_test_start),
            PAGE_SIZE, "ring3-code-write-fault");
        ring3_user_task_ids[3] = task_create_user(
            ring3_io_fault_test_start,
            (size_t)(ring3_io_fault_test_end - ring3_io_fault_test_start),
            PAGE_SIZE, "ring3-io-fault");
        ring3_user_task_ids[RING3_PIT_TASK_A_INDEX] = task_create_user(
            ring3_pit_preempt_a_start,
            (size_t)(ring3_pit_preempt_a_end -
                     ring3_pit_preempt_a_start),
            PAGE_SIZE, "ring3-pit-preempt-a");
        ring3_user_task_ids[RING3_PIT_TASK_B_INDEX] = task_create_user(
            ring3_pit_preempt_b_start,
            (size_t)(ring3_pit_preempt_b_end -
                     ring3_pit_preempt_b_start),
            PAGE_SIZE, "ring3-pit-preempt-b");
        for (size_t i = 0; i < RING3_SELFTEST_TASK_COUNT; i++) {
            if (ring3_user_task_ids[i] == 0) {
                log_msg("[TASK] Creazione dei test Ring 3 fallita\n", 0x0C);
                halt_kernel();
            }
        }
        for (size_t i = 0; i < RING3_SELFTEST_TASK_COUNT; i++) {
            if (task_watch_user_timer_stats(ring3_user_task_ids[i]) != 0) {
                log_msg("[TASK] Registrazione dei test Ring 3 fallita\n",
                        0x0C);
                halt_kernel();
            }
        }

        if (task_create(ring3_test_monitor, 4096, "ring3-test-monitor") == 0 ||
            task_create(pit_test_a, 4096, "pit-test-a") == 0 ||
            task_create(pit_test_b, 4096, "pit-test-b") == 0 ||
            task_create(pit_preemption_monitor, 4096, "pit-monitor") == 0) {
            log_msg("[TASK] Creazione dei test Ring 3 fallita\n", 0x0C);
            halt_kernel();
        }
        ring3_expected_free_frames =
            pmm_get_free_frames() + RING3_SELFTEST_TASK_COUNT *
                                        RING3_SELFTEST_FRAMES_PER_TASK;
        task_scheduler_stats_t stats;
        task_scheduler_stats(&stats);
        ring3_user_preemptions_before = stats.user_timer_preemptions;
        serial_write("[TEST] Ring 3 user tasks created\n");
    } else if (task_create(worker_a, 4096, "worker_a") == 0 ||
               task_create(worker_b, 4096, "worker_b") == 0 ||
               task_create(syscall_tester, 4096, "syscall_tester") == 0 ||
               task_create(shell_main, 8192, "shell") == 0) {
        log_msg("[TASK] Creazione dei thread fallita\n", 0x0C);
        halt_kernel();
    }
    log_msg("[TASK] idle, test worker e shell creati\n", 0x0A);

    log_msg("[PIC] IRQ0/IRQ1 attivi; IRQ2-15 mascherati\n", 0x0A);
    log_msg("[READY] Abilitazione interrupt hardware\n", 0x0B);
    __asm__ volatile ("sti");
    task_start_scheduler();
}
