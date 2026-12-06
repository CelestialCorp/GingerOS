#include "gdt.h"
#include "heap.h"
#include "idt.h"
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

static void log_msg(const char* msg, uint8_t vga_color) {
    vga_write(msg, vga_color);
    serial_write(msg);
}

static void halt_kernel(void) {
    __asm__ volatile ("cli");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}

static int pmm_self_test(void) {
    uint32_t free_before = pmm_get_free_frames();
    uint32_t frame = pmm_alloc_frame();

    if (frame == 0 || (frame & (PAGE_SIZE - 1U)) != 0 ||
        pmm_get_free_frames() + 1U != free_before) {
        if (frame != 0) {
            pmm_free_frame(frame);
        }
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
        invalid_write_result == -1) {
        (void)syscall_write(passed, sizeof(passed) - 1);
    } else {
        (void)syscall_write(failed, sizeof(failed) - 1);
    }
    syscall_exit();
}

void kernel_main(uint32_t magic, uint32_t mb_info_addr) {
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
    log_msg("[PAGING] Identity map attiva; CR0.PG=1\n", 0x0A);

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

    if (task_init() != 0 ||
        task_create(worker_a, 4096, "worker_a") == 0 ||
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
    task_yield();

    uint32_t last_logged_tick = 0;
    for (;;) {
        uint32_t current_ticks = pit_get_ticks();
        if (current_ticks - last_logged_tick >= 100U) {
            last_logged_tick += 100U;
            serial_write("[PIT] 100 ticks\n");
        }
        __asm__ volatile ("sti; hlt");
    }
}
