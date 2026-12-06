#ifndef SYSCALL_H
#define SYSCALL_H

#include "idt.h"

#include <stddef.h>
#include <stdint.h>

/* int 0x80 ABI: EAX is the call/result; EBX, ECX, and EDX are arguments. */
enum {
    SYS_WRITE = 1,
    SYS_YIELD = 2,
    SYS_GET_TICKS = 3,
    SYS_EXIT = 4
};

int syscall_init(void);
void syscall_handler(registers_t* regs);

static inline int32_t syscall3(uint32_t number, uint32_t arg1,
                               uint32_t arg2, uint32_t arg3) {
    int32_t result;

    __asm__ volatile ("int $0x80"
                      : "=a"(result)
                      : "0"(number), "b"(arg1), "c"(arg2), "d"(arg3)
                      : "memory", "cc");
    return result;
}

static inline int32_t syscall0(uint32_t number) {
    return syscall3(number, 0, 0, 0);
}

static inline int32_t syscall1(uint32_t number, uint32_t arg1) {
    return syscall3(number, arg1, 0, 0);
}

static inline int32_t syscall2(uint32_t number, uint32_t arg1,
                               uint32_t arg2) {
    return syscall3(number, arg1, arg2, 0);
}

static inline int32_t syscall_write(const char* text, size_t length) {
    return syscall2(SYS_WRITE, (uint32_t)(uintptr_t)text, (uint32_t)length);
}

static inline uint32_t syscall_get_ticks(void) {
    return (uint32_t)syscall0(SYS_GET_TICKS);
}

static inline void syscall_yield(void) {
    (void)syscall0(SYS_YIELD);
}

static inline void syscall_exit(void) {
    (void)syscall0(SYS_EXIT);
}

#endif
