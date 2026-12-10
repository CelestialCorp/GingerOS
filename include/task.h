#ifndef TASK_H
#define TASK_H

#include <stddef.h>
#include <stdint.h>

#define MAX_TASKS 32U

typedef enum {
    TASK_UNUSED,
    TASK_READY,
    TASK_RUNNING,
    TASK_BLOCKED,
    TASK_TERMINATED
} task_state_t;

typedef struct task {
    uint32_t id;
    task_state_t state;
    uint32_t esp;
    uint32_t* stack_base;
    size_t stack_size;
    uint32_t page_directory;
    uint32_t* kernel_stack_base;
    size_t kernel_stack_size;
    uint32_t kernel_stack_top;
    uint32_t* user_stack_base;
    size_t user_stack_size;
    const char* name;
    void (*entry)(void);
    int user_mode;
} task_t;

int task_init(void);
uint32_t task_create(void (*entry)(void), size_t stack_size,
                     const char* name);
uint32_t task_create_user(void (*entry)(void), size_t stack_size,
                          const char* name);
size_t task_snapshot(task_t* tasks_out, size_t capacity);
uint32_t task_current_id(void);
void task_yield(void);
void task_timer_tick(void);
void task_exit(void) __attribute__((noreturn));
void task_start_current(void);
int task_is_user_mode(void);

#endif
