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

static char shell_cwd[VFS_NAME_MAX] = "/";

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

static int shell_vfs_write_all(int fd, const void* data, uint32_t length) {
    const uint8_t* bytes = (const uint8_t*)data;
    uint32_t offset = 0;

    while (offset < length) {
        int32_t written = vfs_write(fd, bytes + offset, length - offset);
        if (written <= 0) {
            return -1;
        }
        offset += (uint32_t)written;
    }
    return 0;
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
    shell_write("ls [path]          - list directory entries\n");
    shell_write("cd [path]          - change directory\n");
    shell_write("pwd                - print working directory\n");
    shell_write("cat <path>         - print a text file\n");
    shell_write("touch <path>       - create an empty file\n");
    shell_write("mkdir <path>       - create a directory\n");
    shell_write("rm <path>          - remove a file or empty directory\n");
    shell_write("write <path> <text> - write text to a file\n");
    shell_write("echo <text> [> file] - print text or redirect\n");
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

static void shell_resolve_path(const char* path, char output[VFS_NAME_MAX]) {
    char combined[VFS_NAME_MAX];
    size_t combined_length = 0;

    if (path != NULL && path[0] == '/') {
        while (path[combined_length] != '\0' &&
               combined_length + 1U < sizeof(combined)) {
            combined[combined_length] = path[combined_length];
            combined_length++;
        }
    } else {
        size_t i = 0;
        while (shell_cwd[i] != '\0' &&
               combined_length + 1U < sizeof(combined)) {
            combined[combined_length++] = shell_cwd[i++];
        }
        if (combined_length == 0 ||
            combined[combined_length - 1U] != '/') {
            if (combined_length + 1U < sizeof(combined)) {
                combined[combined_length++] = '/';
            }
        }
        if (path != NULL) {
            size_t i = 0;
            while (path[i] != '\0' &&
                   combined_length + 1U < sizeof(combined)) {
                combined[combined_length++] = path[i++];
            }
        }
    }
    combined[combined_length] = '\0';

    output[0] = '/';
    size_t output_length = 1;
    size_t cursor = 0;
    while (combined[cursor] != '\0') {
        while (combined[cursor] == '/') {
            cursor++;
        }
        if (combined[cursor] == '\0') {
            break;
        }
        size_t start = cursor;
        while (combined[cursor] != '\0' && combined[cursor] != '/') {
            cursor++;
        }
        size_t length = cursor - start;
        if (length == 1 && combined[start] == '.') {
            continue;
        }
        if (length == 2 && combined[start] == '.' &&
            combined[start + 1U] == '.') {
            if (output_length > 1) {
                while (output_length > 1 &&
                       output[output_length - 1U] != '/') {
                    output_length--;
                }
                if (output_length > 1) {
                    output_length--;
                }
            }
            continue;
        }
        if (output_length > 1) {
            output[output_length++] = '/';
        }
        if (length + output_length + 1U > VFS_NAME_MAX) {
            output[0] = '/';
            output[1] = '\0';
            return;
        }
        for (size_t i = 0; i < length; i++) {
            output[output_length++] = combined[start + i];
        }
    }
    if (output_length == 1) {
        output[1] = '\0';
    } else {
        output[output_length] = '\0';
    }
}

static void command_ls(const char* path) {
    char resolved[VFS_NAME_MAX];
    shell_resolve_path(path, resolved);
    if (vfs_list(resolved, list_entry, NULL) != 0) {
        shell_write("ls: directory unavailable\n");
    }
}

static void command_cat(const char* path) {
    uint8_t buffer[SHELL_IO_SIZE];
    char resolved[VFS_NAME_MAX];
    shell_resolve_path(path, resolved);
    int fd = vfs_open(resolved, O_RDONLY);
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
    size_t redirect = count;
    for (size_t i = 1; i < count; i++) {
        if (arguments[i][0] == '>' && arguments[i][1] == '\0') {
            redirect = i;
            break;
        }
    }

    if (redirect != count) {
        if (redirect == 1 || redirect + 1U >= count) {
            shell_write("usage: echo <text> > <path>\n");
            return;
        }
        char resolved[VFS_NAME_MAX];
        shell_resolve_path(arguments[redirect + 1U], resolved);
        int fd = vfs_open(resolved, O_WRONLY | O_TRUNC);
        if (fd < 0) {
            if (vfs_create(resolved) != 0) {
                shell_write("echo: cannot create file\n");
                return;
            }
            fd = vfs_open(resolved, O_WRONLY | O_TRUNC);
        }
        if (fd < 0) {
            shell_write("echo: cannot create file\n");
            return;
        }
        int write_failed = 0;
        for (size_t i = 1; i < redirect; i++) {
            if (i != 1) {
                if (shell_vfs_write_all(fd, " ", 1) != 0) {
                    write_failed = 1;
                    break;
                }
            }
            size_t length = 0;
            while (arguments[i][length] != '\0') {
                length++;
            }
            if (shell_vfs_write_all(fd, arguments[i],
                                    (uint32_t)length) != 0) {
                write_failed = 1;
                break;
            }
        }
        if (!write_failed && shell_vfs_write_all(fd, "\n", 1) != 0) {
            write_failed = 1;
        }
        (void)vfs_close(fd);
        if (write_failed) {
            shell_write("echo: write failed\n");
        }
        return;
    }

    for (size_t i = 1; i < count; i++) {
        if (i != 1) {
            shell_write(" ");
        }
        shell_write(arguments[i]);
    }
    shell_write("\n");
}

static void command_pwd(void) {
    shell_write(shell_cwd);
    shell_write("\n");
}

static void command_cd(const char* path) {
    char resolved[VFS_NAME_MAX];
    shell_resolve_path(path == NULL ? "/" : path, resolved);
    if (vfs_list(resolved, list_entry, NULL) != 0) {
        shell_write("cd: directory unavailable\n");
        return;
    }
    size_t i = 0;
    while (resolved[i] != '\0' && i + 1U < sizeof(shell_cwd)) {
        shell_cwd[i] = resolved[i];
        i++;
    }
    shell_cwd[i] = '\0';
}

static void command_touch(const char* path) {
    char resolved[VFS_NAME_MAX];
    shell_resolve_path(path, resolved);
    if (vfs_create(resolved) != 0) {
        shell_write("touch: cannot create file\n");
    }
}

static void command_write(const char* path, char* const arguments[],
                          size_t count) {
    char resolved[VFS_NAME_MAX];
    int fd;
    shell_resolve_path(path, resolved);
    fd = vfs_open(resolved, O_WRONLY | O_TRUNC);
    if (fd < 0) {
        if (vfs_create(resolved) != 0 ||
            (fd = vfs_open(resolved, O_WRONLY | O_TRUNC)) < 0) {
            shell_write("write: cannot create file\n");
            return;
        }
    }
    int write_failed = 0;
    for (size_t i = 2; i < count; i++) {
        size_t length = 0;
        if (i != 2) {
            if (shell_vfs_write_all(fd, " ", 1) != 0) {
                write_failed = 1;
                break;
            }
        }
        while (arguments[i][length] != '\0') {
            length++;
        }
        if (length != 0) {
            if (shell_vfs_write_all(fd, arguments[i],
                                    (uint32_t)length) != 0) {
                write_failed = 1;
                break;
            }
        }
    }
    (void)vfs_close(fd);
    if (write_failed) {
        shell_write("write: disk write failed\n");
    }
}

static void command_mkdir(const char* path) {
    char resolved[VFS_NAME_MAX];
    shell_resolve_path(path, resolved);
    if (vfs_mkdir(resolved) != 0) {
        shell_write("mkdir: cannot create directory\n");
    }
}

static void command_rm(const char* path) {
    char resolved[VFS_NAME_MAX];
    shell_resolve_path(path, resolved);
    if (vfs_unlink(resolved) != 0) {
        shell_write("rm: cannot remove file or directory\n");
    }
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
        if (*cursor == '"') {
            cursor++;
            arguments[count - 1U] = cursor;
            while (*cursor != '\0' && *cursor != '"') {
                cursor++;
            }
        } else {
            while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') {
                cursor++;
            }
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
        command_ls(count > 1 ? arguments[1] : shell_cwd);
    } else if (text_equal(arguments[0], "cd")) {
        command_cd(count > 1 ? arguments[1] : "/");
    } else if (text_equal(arguments[0], "pwd")) {
        command_pwd();
    } else if (text_equal(arguments[0], "cat")) {
        if (count > 1) {
            command_cat(arguments[1]);
        } else {
            shell_write("usage: cat <path>\n");
        }
    } else if (text_equal(arguments[0], "touch")) {
        if (count > 1) {
            command_touch(arguments[1]);
        } else {
            shell_write("usage: touch <path>\n");
        }
    } else if (text_equal(arguments[0], "write")) {
        if (count > 2) {
            command_write(arguments[1], arguments, count);
        } else {
            shell_write("usage: write <path> <text>\n");
        }
    } else if (text_equal(arguments[0], "mkdir")) {
        if (count > 1) {
            command_mkdir(arguments[1]);
        } else {
            shell_write("usage: mkdir <path>\n");
        }
    } else if (text_equal(arguments[0], "rm")) {
        if (count > 1) {
            command_rm(arguments[1]);
        } else {
            shell_write("usage: rm <path>\n");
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
