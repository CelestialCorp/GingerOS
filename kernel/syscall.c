#include "syscall.h"

#include "idt.h"
#include "paging.h"
#include "pit.h"
#include "serial.h"
#include "task.h"
#include "vga.h"

#include <stdint.h>

#define SYS_WRITE_MAX_LENGTH 256U

/* Error codes compatible with POSIX errno values */
#define EPERM   1
#define EFAULT  14
#define EINVAL  22

/* Highest valid user-space virtual address.
   Addresses at or above this belong to the kernel and must be rejected. */
#define USER_ADDRESS_LIMIT 0xC0000000U

static int syscall_ready;

int syscall_init(void) {
    syscall_ready = 1;
    return 0;
}

static int syscall_is_user_address(uint32_t address) {
    return address < USER_ADDRESS_LIMIT;
}

static int syscall_buffer_is_mapped(uint32_t address, uint32_t length,
                                    int user_mode) {
    uint64_t end = (uint64_t)address + length;
    uint64_t page;

    /* Reject null pointers and zero-length buffers */
    if (address == 0 || length == 0) {
        return 0;
    }

    /* Reject buffers exceeding the maximum allowed size */
    if (length > SYS_WRITE_MAX_LENGTH) {
        return 0;
    }

    /* Reject buffers that wrap around the 32-bit address space */
    if (end > 0x100000000ULL) {
        return 0;
    }

    if (user_mode &&
        (!syscall_is_user_address(address) ||
         !syscall_is_user_address((uint32_t)(end - 1ULL)))) {
        return 0;
    }

    page = (uint64_t)address & ~(uint64_t)(PAGE_SIZE - 1U);
    while (page < end) {
        int mapped = user_mode
                         ? paging_is_user_mapped((uint32_t)page)
                         : paging_is_mapped((uint32_t)page);
        if (!mapped) {
            return 0;
        }
        page += PAGE_SIZE;
    }

    return 1;
}

static int32_t syscall_write_buffer(uint32_t address, uint32_t length,
                                    int user_mode) {
    const char* text = (const char*)(uintptr_t)address;

    if (!syscall_buffer_is_mapped(address, length, user_mode)) {
        return -(int32_t)EFAULT;
    }

    for (uint32_t i = 0; i < length; i++) {
        char character[2] = {text[i], '\0'};
        vga_write(character, 0x07);
        serial_write_char(text[i]);
    }

    return (int32_t)length;
}

void syscall_handler(registers_t* regs) {
    int32_t result;

    if (!syscall_ready) {
        regs->eax = (uint32_t)-(int32_t)EPERM;
        return;
    }

    switch (regs->eax) {
    case SYS_WRITE:
        result = syscall_write_buffer(regs->ebx, regs->ecx,
                                      (regs->cs & 3U) == 3U);
        break;
    case SYS_YIELD:
        task_yield();
        result = 0;
        break;
    case SYS_GET_TICKS:
        result = (int32_t)pit_get_ticks();
        break;
    case SYS_EXIT:
        task_exit();
        /* task_exit() is noreturn, but keep the compiler happy */
        __builtin_unreachable();
    default:
        result = -(int32_t)EINVAL;
        break;
    }

    regs->eax = (uint32_t)result;
}
