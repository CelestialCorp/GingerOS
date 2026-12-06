#include "syscall.h"

#include "idt.h"
#include "paging.h"
#include "pit.h"
#include "serial.h"
#include "task.h"
#include "vga.h"

#include <stdint.h>

#define SYS_WRITE_MAX_LENGTH 256U

static int syscall_ready;

int syscall_init(void) {
    syscall_ready = 1;
    return 0;
}

static int syscall_buffer_is_mapped(uint32_t address, uint32_t length) {
    uint64_t end = (uint64_t)address + length;
    uint64_t page;

    if (address == 0 || length == 0 || length > SYS_WRITE_MAX_LENGTH ||
        end > 0x100000000ULL) {
        return 0;
    }

    page = (uint64_t)address & ~(uint64_t)(PAGE_SIZE - 1U);
    while (page < end) {
        if (!paging_is_mapped((uint32_t)page)) {
            return 0;
        }
        page += PAGE_SIZE;
    }

    return 1;
}

static int32_t syscall_write_buffer(uint32_t address, uint32_t length) {
    const char* text = (const char*)(uintptr_t)address;

    if (!syscall_buffer_is_mapped(address, length)) {
        return -1;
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
        regs->eax = (uint32_t)-1;
        return;
    }

    switch (regs->eax) {
    case SYS_WRITE:
        result = syscall_write_buffer(regs->ebx, regs->ecx);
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
    default:
        result = -1;
        break;
    }

    regs->eax = (uint32_t)result;
}
