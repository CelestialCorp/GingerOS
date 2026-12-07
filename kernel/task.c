#include "task.h"

#include "gdt.h"
#include "heap.h"
#include "paging.h"

#include <stdint.h>

#define DEFAULT_TASK_STACK_SIZE 4096U

static task_t tasks[MAX_TASKS];
static task_t* current_task;
static uint32_t next_task_id = 1;
static volatile uint32_t need_resched;
static int scheduler_initialized;

extern void context_switch(uint32_t* old_esp, uint32_t new_esp);
extern void task_trampoline(void);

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
            kfree(task->stack_base);
            task->id = 0;
            task->state = TASK_UNUSED;
            task->esp = 0;
            task->stack_base = NULL;
            task->stack_size = 0;
            task->page_directory = 0;
            task->name = NULL;
            task->entry = NULL;
        }
    }

    irq_restore(flags);
}

static void idle_task(void) {
    for (;;) {
        __asm__ volatile ("sti; hlt");
    }
}

static void schedule(void) {
    uint32_t flags;
    task_t* previous;
    task_t* next;

    if (!scheduler_initialized || current_task == NULL) {
        return;
    }

    flags = irq_save_disable();
    if (need_resched == 0) {
        irq_restore(flags);
        return;
    }
    need_resched = 0;
    previous = current_task;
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
        tasks[i].name = NULL;
        tasks[i].entry = NULL;
    }

    __asm__ volatile ("mov %%esp, %0" : "=r"(esp));
    tasks[0].id = 0;
    tasks[0].state = TASK_RUNNING;
    tasks[0].esp = esp;
    tasks[0].page_directory = paging_get_directory();
    tasks[0].name = "kernel_main";
    tasks[0].user_mode = 0;
    current_task = &tasks[0];
    next_task_id = 1;
    need_resched = 0;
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
    task->name = name;
    task->entry = entry;
    task->user_mode = 0;
    created_id = task->id;

    irq_restore(flags);
    return created_id;
}

uint32_t task_create_user(void (*entry)(void), size_t stack_size,
                          const char* name) {
    uint32_t flags;
    uint32_t created_id;
    task_t* task = NULL;
    uint32_t* stack;
    uintptr_t stack_top;
    uint32_t* initial_esp;
    uint32_t user_stack_top;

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

    /* Allocate two stacks: one for kernel mode (used during syscall/interrupt)
       and one for user mode */
    stack = kmalloc(stack_size);
    if (stack == NULL) {
        irq_restore(flags);
        return 0;
    }

    /* User-mode stack (separate from kernel stack) */
    {
        uint32_t* user_stack = kmalloc(stack_size);
        if (user_stack == NULL) {
            kfree(stack);
            irq_restore(flags);
            return 0;
        }
        user_stack_top = ((uintptr_t)user_stack + stack_size) & ~(uintptr_t)0x0F;
    }

    /* Kernel stack setup: top has iret frame for entering user mode */
    stack_top = ((uintptr_t)stack + stack_size) & ~(uintptr_t)0x0F;
    initial_esp = (uint32_t*)stack_top;

    /* iret frame: SS, ESP, EFLAGS, CS, EIP (pushed in reverse order for iret) */
    *--initial_esp = (uint32_t)SEG_USER_CODE;      /* CS */
    *--initial_esp = (uint32_t)(uintptr_t)entry;   /* EIP */
    *--initial_esp = 0x202;                        /* EFLAGS (IF=1) */
    *--initial_esp = user_stack_top;               /* ESP (user stack) */
    *--initial_esp = (uint32_t)SEG_USER_DATA;      /* SS */

    /* Return address for context_switch's ret -> task_trampoline */
    *--initial_esp = (uint32_t)(uintptr_t)task_trampoline;

    task->id = next_task_id++;
    if (next_task_id == 0) {
        next_task_id = 1;
    }
    task->state = TASK_READY;
    task->esp = (uint32_t)(uintptr_t)initial_esp;
    task->stack_base = stack;
    task->stack_size = stack_size;
    task->page_directory = current_task->page_directory;
    task->name = name;
    task->entry = entry;
    task->user_mode = 1;
    created_id = task->id;

    irq_restore(flags);
    return created_id;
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

void task_yield(void) {
    need_resched = 1;
    schedule();
}

void task_timer_tick(void) {
    if (!scheduler_initialized) {
        return;
    }

    need_resched = 1;
    schedule();
}

void task_exit(void) {
    uint32_t flags = irq_save_disable();

    if (current_task != NULL) {
        current_task->state = TASK_TERMINATED;
    }
    need_resched = 1;
    schedule();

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

void task_trampoline_dispatch(void) {
    if (current_task != NULL && current_task->user_mode) {
        /* ESP already points to the iret frame (EIP, CS, EFLAGS, ESP, SS)
           set up by task_create_user. Enter user mode via iret. */
        __asm__ volatile (
            "iret"
            :
            :
            : "memory"
        );
    } else {
        task_start_current();
    }
}

int task_is_user_mode(void) {
    return current_task != NULL && current_task->user_mode;
}
