#include "shell.h"

#include "heap.h"
#include "keyboard.h"
#include "paging.h"
#include "pmm.h"
#include "serial.h"
#include "syscall.h"
#include "task.h"
#include "vfs.h"
#include "vga.h"

#include <stddef.h>
#include <stdint.h>

#define SHELL_LINE_SIZE 128U
#define SHELL_MAX_ARGS  16U
#define SHELL_IO_SIZE   128U

static void shell_write_bytes(const char* text, size_t length) {
    size_t offset = 0;

    while (offset < length) {
        size_t chunk = length - offset;
        if (chunk > SHELL_IO_SIZE) {
            chunk = SHELL_IO_SIZE;
        }
        if (syscall_write(text + offset, chunk) < 0) {
            return;
        }
        offset += chunk;
    }
}

static void shell_write(const char* text) {
    size_t length = 0;
    while (text[length] != '\0') {
        length++;
    }
    shell_write_bytes(text, length);
}

static void shell_write_uint(uint32_t value) {
    char digits[10];
    size_t count = 0;

    do {
        digits[count++] = (char)('0' + value % 10U);
        value /= 10U;
    } while (value != 0 && count < sizeof(digits));

    while (count != 0) {
        char character = digits[--count];
        shell_write_bytes(&character, 1);
    }
}

static int text_equal(const char* first, const char* second) {
    size_t i = 0;
    while (first[i] != '\0' && first[i] == second[i]) {
        i++;
    }
    return first[i] == second[i];
}

static const char* task_state_name(task_state_t state) {
    switch (state) {
    case TASK_READY:
        return "READY";
    case TASK_RUNNING:
        return "RUNNING";
    case TASK_BLOCKED:
        return "BLOCKED";
    case TASK_TERMINATED:
        return "TERMINATED";
    case TASK_UNUSED:
    default:
        return "UNUSED";
    }
}

static void command_help(void) {
    shell_write("help     - list commands\n");
    shell_write("clear    - clear VGA screen\n");
    shell_write("meminfo  - memory and heap statistics\n");
    shell_write("ps       - list tasks\n");
    shell_write("ls [path]- list directory entries\n");
    shell_write("cat path - print a text file\n");
    shell_write("echo text- print text\n");
}

static void command_meminfo(void) {
    size_t heap_allocated;
    size_t heap_free;
    uint32_t total_frames = pmm_get_total_frames();
    uint32_t free_frames = pmm_get_free_frames();

    shell_write("PMM total=");
    shell_write_uint(total_frames * PAGE_SIZE);
    shell_write(" bytes free=");
    shell_write_uint(free_frames * PAGE_SIZE);
    shell_write(" bytes used=");
    shell_write_uint((total_frames - free_frames) * PAGE_SIZE);
    shell_write(" bytes\n");

    if (heap_get_stats(&heap_allocated, &heap_free) == 0) {
        shell_write("Heap allocated=");
        shell_write_uint((uint32_t)heap_allocated);
        shell_write(" bytes free=");
        shell_write_uint((uint32_t)heap_free);
        shell_write(" bytes\n");
    } else {
        shell_write("Heap statistics unavailable\n");
    }
}

static void command_ps(void) {
    task_t tasks[MAX_TASKS];
    size_t count = task_snapshot(tasks, MAX_TASKS);

    shell_write("TID  STATE       STACK     NAME\n");
    for (size_t i = 0; i < count; i++) {
        shell_write_uint(tasks[i].id);
        shell_write("  ");
        shell_write(task_state_name(tasks[i].state));
        shell_write("  0x");
        static const char hex[] = "0123456789ABCDEF";
        char address[8];
        uint32_t value = (uint32_t)(uintptr_t)tasks[i].stack_base;
        for (size_t digit = 0; digit < sizeof(address); digit++) {
            address[digit] = hex[(value >> ((7U - digit) * 4U)) & 0x0FU];
        }
        shell_write_bytes(address, sizeof(address));
        shell_write("  ");
        shell_write(tasks[i].name != NULL ? tasks[i].name : "(unnamed)");
        shell_write("\n");
    }
}

static void list_entry(const vfs_node_t* node, void* context) {
    (void)context;
    shell_write(node->name);
    if ((node->flags & VFS_DIRECTORY) != 0) {
        shell_write("/");
    }
    shell_write("\n");
}

static void command_ls(const char* path) {
    if (vfs_list(path, list_entry, NULL) != 0) {
        shell_write("ls: directory unavailable\n");
    }
}

static void command_cat(const char* path) {
    uint8_t buffer[SHELL_IO_SIZE];
    int fd = vfs_open(path, O_RDONLY);
    if (fd < 0) {
        shell_write("cat: file not found or unreadable\n");
        return;
    }

    for (;;) {
        int32_t count = vfs_read(fd, buffer, sizeof(buffer));
        if (count < 0) {
            shell_write("\ncat: read failed\n");
            break;
        }
        if (count == 0) {
            break;
        }
        shell_write_bytes((const char*)buffer, (size_t)count);
    }

    (void)vfs_close(fd);
    shell_write("\n");
}

static void command_echo(char* const arguments[], size_t count) {
    for (size_t i = 1; i < count; i++) {
        if (i != 1) {
            shell_write(" ");
        }
        shell_write(arguments[i]);
    }
    shell_write("\n");
}

static void execute_command(char* line) {
    char* arguments[SHELL_MAX_ARGS];
    size_t count = 0;
    char* cursor = line;

    while (*cursor != '\0' && count < SHELL_MAX_ARGS) {
        while (*cursor == ' ' || *cursor == '\t') {
            cursor++;
        }
        if (*cursor == '\0') {
            break;
        }

        arguments[count++] = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') {
            cursor++;
        }
        if (*cursor != '\0') {
            *cursor++ = '\0';
        }
    }

    if (count == 0) {
        return;
    }
    if (text_equal(arguments[0], "help")) {
        command_help();
    } else if (text_equal(arguments[0], "clear")) {
        vga_clear(0x07);
        serial_write("\x1B[2J\x1B[H");
    } else if (text_equal(arguments[0], "meminfo")) {
        command_meminfo();
    } else if (text_equal(arguments[0], "ps")) {
        command_ps();
    } else if (text_equal(arguments[0], "ls")) {
        command_ls(count > 1 ? arguments[1] : "/");
    } else if (text_equal(arguments[0], "cat")) {
        if (count > 1) {
            command_cat(arguments[1]);
        } else {
            shell_write("usage: cat <path>\n");
        }
    } else if (text_equal(arguments[0], "echo")) {
        command_echo(arguments, count);
    } else {
        shell_write("unknown command: ");
        shell_write(arguments[0]);
        shell_write("\n");
    }
}

void shell_main(void) {
    char line[SHELL_LINE_SIZE];
    size_t position = 0;
    char character;

    shell_write("\nmyos shell ready; type help\nmyos> ");
    for (;;) {
        if (!keyboard_getchar(&character)) {
            __asm__ volatile ("sti; hlt");
            continue;
        }

        if (character == '\n' || character == '\r') {
            shell_write("\n");
            line[position] = '\0';
            execute_command(line);
            position = 0;
            shell_write("myos> ");
        } else if (character == '\b' || character == 127) {
            if (position != 0) {
                position--;
                shell_write("\b \b");
            }
        } else if (character >= 0x20 && character <= 0x7E &&
                   position + 1U < sizeof(line)) {
            line[position++] = character;
            shell_write_bytes(&character, 1);
        }
    }
}
