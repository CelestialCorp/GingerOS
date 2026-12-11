#ifndef TASK_H
#define TASK_H

#include <stddef.h>
#include <stdint.h>

#define MAX_TASKS 32U
#define MAX_USER_PAGES 64U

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
    uint32_t* user_frames;
    size_t user_frame_count;
    const char* name;
    void (*entry)(void);
    int user_mode;
} task_t;

typedef struct {
    uint32_t context_switches;
    uint32_t timer_preemptions;
    uint32_t user_timer_preemptions;
    uint32_t voluntary_switches;
} task_scheduler_stats_t;

typedef struct {
    uint32_t timer_preemptions;
    int exited;
} task_user_timer_stats_t;

int task_init(void);
uint32_t task_create(void (*entry)(void), size_t stack_size,
                     const char* name);
uint32_t task_create_user(const uint8_t* code, size_t code_size,
                          size_t stack_size, const char* name);
size_t task_snapshot(task_t* tasks_out, size_t capacity);
void task_scheduler_stats(task_scheduler_stats_t* stats);
int task_watch_user_timer_stats(uint32_t task_id);
int task_get_user_timer_stats(uint32_t task_id,
                              task_user_timer_stats_t* stats);
void task_unwatch_user_timer_stats(uint32_t task_id);
uint32_t task_current_id(void);
void task_yield(void);
void task_timer_tick(void);
void task_schedule_from_interrupt(void);
void task_exit(void) __attribute__((noreturn));
void task_start_scheduler(void) __attribute__((noreturn));
void task_start_current(void);
int task_is_user_mode(void);
void task_handle_user_exception(uint32_t vector, uint32_t error_code,
                                uint32_t fault_address)
    __attribute__((noreturn));
uint32_t task_user_reaped_count(void);
uint32_t task_user_exception_count(uint32_t vector);
uint32_t task_user_kernel_fault_count(void);
uint32_t task_user_code_write_fault_count(void);
uint32_t task_user_io_fault_count(void);

#endif
