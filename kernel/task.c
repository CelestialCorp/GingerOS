#include "task.h"

#include "gdt.h"
#include "heap.h"
#include "paging.h"
#include "pmm.h"
#include "serial.h"

#include <stdint.h>

#define DEFAULT_TASK_STACK_SIZE 4096U
#define MAX_USER_STACK_SIZE (MAX_USER_PAGES * PAGE_SIZE)

static task_t tasks[MAX_TASKS];
static task_t* current_task;
static uint32_t next_task_id = 1;
static volatile uint32_t need_resched;
static volatile uint32_t timer_resched_pending;
static task_scheduler_stats_t scheduler_stats;
static int scheduler_initialized;
typedef struct {
    uint32_t task_id;
    task_user_timer_stats_t stats;
} user_timer_watch_t;
/* Watch records outlive task slots so reaping and slot reuse cannot erase them. */
static user_timer_watch_t user_timer_watches[MAX_TASKS];
static volatile uint32_t user_reaped_count;
static volatile uint32_t user_exception_counts[32];
static volatile uint32_t user_kernel_fault_count;
static volatile uint32_t user_code_write_fault_count;
static volatile uint32_t user_io_fault_count;

extern void context_switch(uint32_t* old_esp, uint32_t new_esp);
extern void task_trampoline(void);

static user_timer_watch_t* find_user_timer_watch(uint32_t task_id) {
    if (task_id == 0) {
        return NULL;
    }

    for (size_t i = 0; i < MAX_TASKS; i++) {
        if (user_timer_watches[i].task_id == task_id) {
            return &user_timer_watches[i];
        }
    }
    return NULL;
}

static void record_user_timer_preemption(uint32_t task_id) {
    user_timer_watch_t* watch = find_user_timer_watch(task_id);

    if (watch != NULL) {
        watch->stats.timer_preemptions++;
    }
}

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

static task_t* find_next_ready(void) {
    size_t current_index = (size_t)(current_task - tasks);

    for (size_t offset = 1; offset < MAX_TASKS; offset++) {
        size_t index = (current_index + offset) % MAX_TASKS;
        if (tasks[index].state == TASK_READY) {
            return &tasks[index];
        }
    }

    return NULL;
}

static void reap_terminated(void) {
    uint32_t flags = irq_save_disable();

    for (size_t i = 0; i < MAX_TASKS; i++) {
        task_t* task = &tasks[i];

        if (task != current_task && task->state == TASK_TERMINATED) {
            if (task->user_mode &&
                task->page_directory == paging_get_directory()) {
                continue;
            }
            if (task->page_directory != 0 &&
                task->page_directory != paging_get_directory()) {
                paging_free_user_directory(task->page_directory);
            }
            for (size_t frame = 0; frame < task->user_frame_count; frame++) {
                pmm_free_frame(task->user_frames[frame]);
            }
            kfree(task->user_frames);
            kfree(task->kernel_stack_base);
            if (task->user_mode) {
                user_reaped_count++;
            }
            task->id = 0;
            task->state = TASK_UNUSED;
            task->esp = 0;
            task->stack_base = NULL;
            task->stack_size = 0;
            task->page_directory = 0;
            task->kernel_stack_base = NULL;
            task->kernel_stack_size = 0;
            task->kernel_stack_top = 0;
            task->user_stack_base = NULL;
            task->user_stack_size = 0;
            task->user_frames = NULL;
            task->user_frame_count = 0;
            task->name = NULL;
            task->entry = NULL;
            task->user_mode = 0;
        }
    }

    irq_restore(flags);
}

static void idle_task(void) {
    for (;;) {
        __asm__ volatile ("sti");
        task_yield();
        __asm__ volatile ("hlt");
    }
}

enum schedule_source {
    SCHEDULE_INTERNAL,
    SCHEDULE_VOLUNTARY,
    SCHEDULE_INTERRUPT
};

static void schedule(enum schedule_source source) {
    uint32_t flags;
    task_t* previous;
    task_t* next;
    int timer_requested;
    int previous_was_running;

    if (!scheduler_initialized || current_task == NULL) {
        return;
    }

    flags = irq_save_disable();
    if (need_resched == 0) {
        irq_restore(flags);
        return;
    }
    need_resched = 0;
    timer_requested = timer_resched_pending != 0;
    timer_resched_pending = 0;
    previous = current_task;
    previous_was_running = previous->state == TASK_RUNNING;
    next = find_next_ready();
    if (next == NULL) {
        if (previous->state != TASK_RUNNING) {
            irq_restore(flags);
            for (;;) {
                __asm__ volatile ("sti; hlt");
            }
        }
        irq_restore(flags);
        return;
    }

    if (previous->state == TASK_RUNNING) {
        previous->state = TASK_READY;
    }
    next->state = TASK_RUNNING;
    current_task = next;
    scheduler_stats.context_switches++;
    if (timer_requested && previous_was_running) {
        scheduler_stats.timer_preemptions++;
        if (previous->user_mode) {
            scheduler_stats.user_timer_preemptions++;
            if (source == SCHEDULE_INTERRUPT) {
                record_user_timer_preemption(previous->id);
            }
        }
    } else if (source == SCHEDULE_VOLUNTARY) {
        scheduler_stats.voluntary_switches++;
    }
    gdt_set_kernel_stack(next->kernel_stack_top);
    paging_switch_directory(next->page_directory);

    context_switch(&previous->esp, next->esp);
    reap_terminated();
    irq_restore(flags);
}

int task_init(void) {
    uint32_t esp;

    for (size_t i = 0; i < MAX_TASKS; i++) {
        tasks[i].id = 0;
        tasks[i].state = TASK_UNUSED;
        tasks[i].esp = 0;
        tasks[i].stack_base = NULL;
        tasks[i].stack_size = 0;
        tasks[i].page_directory = 0;
        tasks[i].kernel_stack_base = NULL;
        tasks[i].kernel_stack_size = 0;
        tasks[i].kernel_stack_top = 0;
        tasks[i].user_stack_base = NULL;
        tasks[i].user_stack_size = 0;
        tasks[i].user_frames = NULL;
        tasks[i].user_frame_count = 0;
        tasks[i].name = NULL;
        tasks[i].entry = NULL;
        tasks[i].user_mode = 0;
        user_timer_watches[i].task_id = 0;
        user_timer_watches[i].stats.timer_preemptions = 0;
        user_timer_watches[i].stats.exited = 0;
        user_exception_counts[i] = 0;
    }
    user_reaped_count = 0;
    user_kernel_fault_count = 0;
    user_code_write_fault_count = 0;
    user_io_fault_count = 0;

    __asm__ volatile ("mov %%esp, %0" : "=r"(esp));
    tasks[0].id = 0;
    tasks[0].state = TASK_RUNNING;
    tasks[0].esp = esp;
    tasks[0].page_directory = paging_get_directory();
    tasks[0].kernel_stack_base = NULL;
    tasks[0].kernel_stack_size = 0;
    tasks[0].kernel_stack_top = esp;
    tasks[0].user_stack_base = NULL;
    tasks[0].user_stack_size = 0;
    tasks[0].name = "kernel_main";
    tasks[0].user_mode = 0;
    gdt_set_kernel_stack(esp);
    current_task = &tasks[0];
    next_task_id = 1;
    need_resched = 0;
    timer_resched_pending = 0;
    scheduler_stats.context_switches = 0;
    scheduler_stats.timer_preemptions = 0;
    scheduler_stats.user_timer_preemptions = 0;
    scheduler_stats.voluntary_switches = 0;
    scheduler_initialized = 1;

    if (task_create(idle_task, DEFAULT_TASK_STACK_SIZE, "idle") == 0) {
        scheduler_initialized = 0;
        current_task = NULL;
        return -1;
    }

    return 0;
}

uint32_t task_create(void (*entry)(void), size_t stack_size,
                     const char* name) {
    uint32_t flags;
    uint32_t created_id;
    task_t* task = NULL;
    uint32_t* stack;
    uintptr_t stack_top;
    uint32_t* initial_esp;

    if (!scheduler_initialized || entry == NULL ||
        stack_size < DEFAULT_TASK_STACK_SIZE) {
        return 0;
    }

    flags = irq_save_disable();
    for (size_t i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_UNUSED) {
            task = &tasks[i];
            break;
        }
    }

    if (task == NULL) {
        irq_restore(flags);
        return 0;
    }

    stack = kmalloc(stack_size);
    if (stack == NULL) {
        irq_restore(flags);
        return 0;
    }

    stack_top = ((uintptr_t)stack + stack_size) & ~(uintptr_t)0x0F;
    initial_esp = (uint32_t*)stack_top;
    *--initial_esp = (uint32_t)(uintptr_t)task_trampoline;
    *--initial_esp = 0x202;
    *--initial_esp = 0;
    *--initial_esp = 0;
    *--initial_esp = 0;
    *--initial_esp = 0;

    task->id = next_task_id++;
    if (next_task_id == 0) {
        next_task_id = 1;
    }
    task->state = TASK_READY;
    task->esp = (uint32_t)(uintptr_t)initial_esp;
    task->stack_base = stack;
    task->stack_size = stack_size;
    task->page_directory = current_task->page_directory;
    task->kernel_stack_base = stack;
    task->kernel_stack_size = stack_size;
    task->kernel_stack_top = (uint32_t)stack_top;
    task->user_stack_base = NULL;
    task->user_stack_size = 0;
    task->user_frames = NULL;
    task->user_frame_count = 0;
    task->name = name;
    task->entry = entry;
    task->user_mode = 0;
    created_id = task->id;

    irq_restore(flags);
    return created_id;
}

uint32_t task_create_user(const uint8_t* code, size_t code_size,
                          size_t stack_size, const char* name) {
    uint32_t flags;
    uint32_t created_id;
    task_t* task = NULL;
    uint32_t* kernel_stack = NULL;
    uint32_t* user_frames = NULL;
    size_t user_frame_count = 0;
    size_t code_pages;
    size_t stack_pages;
    size_t total_pages;
    uintptr_t source;
    uint64_t source_end;
    uint32_t user_directory = 0;
    uintptr_t kernel_stack_top;
    uint32_t* initial_esp;

    if (!scheduler_initialized || code == NULL || code_size == 0 ||
        stack_size == 0 || code_size > MAX_USER_PAGES * PAGE_SIZE ||
        stack_size > MAX_USER_STACK_SIZE ||
        code_size > (size_t)-1 - (PAGE_SIZE - 1U) ||
        stack_size > (size_t)-1 - (PAGE_SIZE - 1U)) {
        return 0;
    }

    code_pages = (code_size + PAGE_SIZE - 1U) / PAGE_SIZE;
    stack_pages = (stack_size + PAGE_SIZE - 1U) / PAGE_SIZE;
    if (code_pages + stack_pages > MAX_USER_PAGES) {
        return 0;
    }
    total_pages = code_pages + stack_pages;
    if ((uint64_t)USER_CODE_BASE + code_pages * PAGE_SIZE >=
        (uint64_t)USER_STACK_TOP - stack_pages * PAGE_SIZE) {
        return 0;
    }

    source = (uintptr_t)code;
    source_end = (uint64_t)source + code_size;
    if (source > UINT32_MAX || source_end > USER_STACK_TOP) {
        return 0;
    }
    for (uintptr_t page = source & ~(uintptr_t)(PAGE_SIZE - 1U);
         page < source_end; page += PAGE_SIZE) {
        if (!paging_is_mapped((uint32_t)page)) {
            return 0;
        }
    }

    flags = irq_save_disable();
    for (size_t i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_UNUSED) {
            task = &tasks[i];
            break;
        }
    }
    if (task == NULL) {
        irq_restore(flags);
        return 0;
    }

    kernel_stack = kmalloc(DEFAULT_TASK_STACK_SIZE);
    if (kernel_stack == NULL) {
        goto fail;
    }
    user_frames = kmalloc(total_pages * sizeof(*user_frames));
    if (user_frames == NULL) {
        goto fail;
    }
    user_directory = paging_create_user_directory();
    if (user_directory == 0) {
        goto fail;
    }

    for (size_t page = 0; page < code_pages; page++) {
        uint32_t frame =
            pmm_alloc_frame_below(KERNEL_DIRECT_MAP_PHYS_LIMIT);
        uint8_t* destination;
        size_t source_offset = page * PAGE_SIZE;
        size_t remaining = code_size - source_offset;
        size_t copy_size = remaining < PAGE_SIZE ? remaining : PAGE_SIZE;

        if (frame == 0) {
            goto fail;
        }
        user_frames[user_frame_count++] = frame;
        destination = (uint8_t*)(uintptr_t)(KERNEL_DIRECT_MAP_BASE + frame);
        for (size_t byte = 0; byte < PAGE_SIZE; byte++) {
            destination[byte] = 0;
        }
        for (size_t byte = 0; byte < copy_size; byte++) {
            destination[byte] = code[source_offset + byte];
        }
        if (paging_map_user_page(
                user_directory,
                USER_CODE_BASE + (uint32_t)(page * PAGE_SIZE),
                frame, PAGE_USER) != 0) {
            goto fail;
        }
    }

    for (size_t page = 0; page < stack_pages; page++) {
        uint32_t frame =
            pmm_alloc_frame_below(KERNEL_DIRECT_MAP_PHYS_LIMIT);
        uint32_t stack_page =
            USER_STACK_TOP - (uint32_t)((page + 1U) * PAGE_SIZE);
        uint8_t* destination;

        if (frame == 0) {
            goto fail;
        }
        user_frames[user_frame_count++] = frame;
        destination = (uint8_t*)(uintptr_t)(KERNEL_DIRECT_MAP_BASE + frame);
        for (size_t byte = 0; byte < PAGE_SIZE; byte++) {
            destination[byte] = 0;
        }
        if (paging_map_user_page(user_directory, stack_page, frame,
                                 PAGE_USER | PAGE_RW) != 0) {
            goto fail;
        }
    }

    if (!paging_directory_user_access(user_directory, USER_CODE_BASE, 0) ||
        paging_directory_user_access(user_directory, USER_CODE_BASE, 1) ||
        !paging_directory_user_access(user_directory,
                                      USER_STACK_TOP - PAGE_SIZE, 1) ||
        paging_directory_user_access(
            user_directory, (uint32_t)(uintptr_t)code, 0) ||
        paging_directory_user_access(user_directory, 0x01000000U, 0)) {
        goto fail;
    }

    kernel_stack_top = ((uintptr_t)kernel_stack +
                        DEFAULT_TASK_STACK_SIZE) & ~(uintptr_t)0x0F;
    initial_esp = (uint32_t*)kernel_stack_top;
    *--initial_esp = SEG_USER_DATA;
    *--initial_esp = USER_STACK_TOP;
    *--initial_esp = 0x202;
    *--initial_esp = SEG_USER_CODE;
    *--initial_esp = USER_CODE_BASE;
    *--initial_esp = (uint32_t)(uintptr_t)task_trampoline;
    *--initial_esp = 0x202;
    *--initial_esp = 0;
    *--initial_esp = 0;
    *--initial_esp = 0;
    *--initial_esp = 0;

    task->id = next_task_id++;
    if (next_task_id == 0) {
        next_task_id = 1;
    }
    task->state = TASK_READY;
    task->esp = (uint32_t)(uintptr_t)initial_esp;
    task->stack_base = kernel_stack;
    task->stack_size = DEFAULT_TASK_STACK_SIZE;
    task->page_directory = user_directory;
    task->kernel_stack_base = kernel_stack;
    task->kernel_stack_size = DEFAULT_TASK_STACK_SIZE;
    task->kernel_stack_top = (uint32_t)kernel_stack_top;
    task->user_stack_base = (uint32_t*)(uintptr_t)(
        USER_STACK_TOP - stack_pages * PAGE_SIZE);
    task->user_stack_size = stack_pages * PAGE_SIZE;
    task->user_frames = user_frames;
    task->user_frame_count = user_frame_count;
    task->name = name;
    task->entry = (void (*)(void))(uintptr_t)USER_CODE_BASE;
    task->user_mode = 1;
    created_id = task->id;

    irq_restore(flags);
    return created_id;

fail:
    if (user_directory != 0) {
        paging_free_user_directory(user_directory);
    }
    for (size_t i = 0; i < user_frame_count; i++) {
        pmm_free_frame(user_frames[i]);
    }
    kfree(user_frames);
    kfree(kernel_stack);
    irq_restore(flags);
    return 0;
}

uint32_t task_current_id(void) {
    return current_task != NULL ? current_task->id : 0;
}

size_t task_snapshot(task_t* tasks_out, size_t capacity) {
    uint32_t flags;
    size_t count = 0;

    if (tasks_out == NULL || capacity == 0) {
        return 0;
    }

    flags = irq_save_disable();
    for (size_t i = 0; i < MAX_TASKS && count < capacity; i++) {
        if (tasks[i].state != TASK_UNUSED) {
            tasks_out[count++] = tasks[i];
        }
    }
    irq_restore(flags);
    return count;
}

void task_scheduler_stats(task_scheduler_stats_t* stats) {
    uint32_t flags;

    if (stats == NULL) {
        return;
    }

    flags = irq_save_disable();
    *stats = scheduler_stats;
    irq_restore(flags);
}

int task_watch_user_timer_stats(uint32_t task_id) {
    uint32_t flags;
    task_t* task = NULL;
    user_timer_watch_t* free_watch = NULL;

    if (task_id == 0) {
        return -1;
    }

    flags = irq_save_disable();
    for (size_t i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].id == task_id && tasks[i].state != TASK_UNUSED &&
            tasks[i].user_mode) {
            task = &tasks[i];
            break;
        }
    }
    if (task == NULL) {
        irq_restore(flags);
        return -1;
    }

    if (find_user_timer_watch(task_id) != NULL) {
        irq_restore(flags);
        return -1;
    }
    for (size_t i = 0; i < MAX_TASKS; i++) {
        if (user_timer_watches[i].task_id == 0) {
            free_watch = &user_timer_watches[i];
            break;
        }
    }
    if (free_watch == NULL) {
        irq_restore(flags);
        return -1;
    }

    free_watch->task_id = task_id;
    free_watch->stats.timer_preemptions = 0;
    free_watch->stats.exited = 0;
    irq_restore(flags);
    return 0;
}

int task_get_user_timer_stats(uint32_t task_id,
                              task_user_timer_stats_t* stats) {
    uint32_t flags;
    user_timer_watch_t* watch;

    if (task_id == 0 || stats == NULL) {
        return -1;
    }

    flags = irq_save_disable();
    watch = find_user_timer_watch(task_id);
    if (watch == NULL) {
        irq_restore(flags);
        return -1;
    }
    *stats = watch->stats;
    irq_restore(flags);
    return 0;
}

void task_unwatch_user_timer_stats(uint32_t task_id) {
    uint32_t flags;
    user_timer_watch_t* watch;

    if (task_id == 0) {
        return;
    }

    flags = irq_save_disable();
    watch = find_user_timer_watch(task_id);
    if (watch != NULL) {
        watch->task_id = 0;
        watch->stats.timer_preemptions = 0;
        watch->stats.exited = 0;
    }
    irq_restore(flags);
}

void task_yield(void) {
    need_resched = 1;
    schedule(SCHEDULE_VOLUNTARY);
}

void task_timer_tick(void) {
    if (!scheduler_initialized) {
        return;
    }

    need_resched = 1;
    timer_resched_pending = 1;
}

void task_schedule_from_interrupt(void) {
    schedule(SCHEDULE_INTERRUPT);
}

void task_start_scheduler(void) {
    __asm__ volatile ("cli" : : : "memory");
    if (current_task != NULL) {
        current_task->state = TASK_BLOCKED;
    }
    need_resched = 1;
    schedule(SCHEDULE_INTERNAL);
    for (;;) {
        __asm__ volatile ("sti; hlt");
    }
}

void task_exit(void) {
    uint32_t flags = irq_save_disable();

    if (current_task != NULL) {
        if (current_task->user_mode) {
            user_timer_watch_t* watch =
                find_user_timer_watch(current_task->id);
            if (watch != NULL) {
                watch->stats.exited = 1;
            }
        }
        current_task->state = TASK_TERMINATED;
    }
    need_resched = 1;
    schedule(SCHEDULE_INTERNAL);

    irq_restore(flags);
    for (;;) {
        __asm__ volatile ("sti; hlt");
    }
}

void task_start_current(void) {
    task_t* task = current_task;
    reap_terminated();

    if (task != NULL && task->entry != NULL) {
        task->entry();
    }
}

int task_trampoline_dispatch(void) {
    if (current_task != NULL && current_task->user_mode) {
        return 1;
    }
    task_start_current();
    return 0;
}

int task_is_user_mode(void) {
    return current_task != NULL && current_task->user_mode;
}

void task_handle_user_exception(uint32_t vector, uint32_t error_code,
                                uint32_t fault_address) {
    if (current_task == NULL || !current_task->user_mode || vector >= 32) {
        for (;;) {
            __asm__ volatile ("cli; hlt");
        }
    }

    user_exception_counts[vector]++;
    if (vector == 14 && fault_address == 0x00100000U &&
        (error_code & 0x7U) == 0x5U) {
        user_kernel_fault_count++;
    }
    if (vector == 14 && fault_address == USER_CODE_BASE &&
        (error_code & 0x7U) == 0x7U) {
        user_code_write_fault_count++;
    }
    if (vector == 13 && error_code == 0) {
        user_io_fault_count++;
    }
    serial_write("[RING3] user exception vector=");
    serial_write_hex(vector);
    serial_write(" error=");
    serial_write_hex(error_code);
    serial_write(" address=");
    serial_write_hex(fault_address);
    serial_write("\n");
    task_exit();
}

uint32_t task_user_reaped_count(void) {
    return user_reaped_count;
}

uint32_t task_user_exception_count(uint32_t vector) {
    return vector < 32 ? user_exception_counts[vector] : 0;
}

uint32_t task_user_kernel_fault_count(void) {
    return user_kernel_fault_count;
}

uint32_t task_user_code_write_fault_count(void) {
    return user_code_write_fault_count;
}

uint32_t task_user_io_fault_count(void) {
    return user_io_fault_count;
}
