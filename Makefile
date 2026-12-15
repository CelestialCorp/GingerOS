AS      := nasm
CC      := gcc
LD      := ld
QEMU    := qemu-system-i386
PYTHON  := python3
GRUB_MKRESCUE := grub-mkrescue

ASFLAGS := -f elf32
CFLAGS  := -MMD -MP -m32 -ffreestanding -fno-pie -O2 -Wall -Wextra -Werror -Iinclude -Idrivers
LDFLAGS := -m elf_i386 -T linker.ld -nostdlib

BUILD_DIR := build
TARGET    := $(BUILD_DIR)/kernel.elf
DISK_IMAGE := $(BUILD_DIR)/disk.img
FS_TEST_DISK := $(BUILD_DIR)/fs-test-disk.img
FS_TEST_SCRIPT := tools/run-fs-tests.sh
FS_TEST_LOG := $(BUILD_DIR)/test-fs-results.log
ISO_ROOT  := $(BUILD_DIR)/iso-root
ISO_IMAGE := $(BUILD_DIR)/myos-bios.iso
OBJS      := $(BUILD_DIR)/boot.o $(BUILD_DIR)/gdt_asm.o \
             $(BUILD_DIR)/interrupts.o $(BUILD_DIR)/kernel.o \
             $(BUILD_DIR)/gdt.o $(BUILD_DIR)/idt.o $(BUILD_DIR)/pic.o \
             $(BUILD_DIR)/irq.o $(BUILD_DIR)/pmm.o \
             $(BUILD_DIR)/paging.o $(BUILD_DIR)/paging_asm.o \
             $(BUILD_DIR)/heap.o $(BUILD_DIR)/task.o \
             $(BUILD_DIR)/syscall.o $(BUILD_DIR)/switch.o \
             $(BUILD_DIR)/user_test.o \
             $(BUILD_DIR)/pit.o \
             $(BUILD_DIR)/keyboard.o $(BUILD_DIR)/serial.o \
             $(BUILD_DIR)/vga.o $(BUILD_DIR)/ata.o \
             $(BUILD_DIR)/vfs.o $(BUILD_DIR)/fat.o \
             $(BUILD_DIR)/shell.o

.PHONY: all run run-iso debug clean image bios-iso test test-qemu test-fs test-keyboard

all: $(TARGET)

image: $(DISK_IMAGE)

bios-iso: $(ISO_IMAGE)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(ISO_IMAGE): $(TARGET) boot/grub/grub.cfg
	mkdir -p $(ISO_ROOT)/boot/grub
	cp $(TARGET) $(ISO_ROOT)/boot/kernel.elf
	cp boot/grub/grub.cfg $(ISO_ROOT)/boot/grub/grub.cfg
	$(GRUB_MKRESCUE) -o $@ $(ISO_ROOT)

$(DISK_IMAGE): tools/mkdisk.py | $(BUILD_DIR)
	$(PYTHON) $< $@

$(BUILD_DIR)/boot.o: boot/boot.s | $(BUILD_DIR)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/gdt_asm.o: boot/gdt.s | $(BUILD_DIR)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/interrupts.o: boot/interrupts.s | $(BUILD_DIR)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/paging_asm.o: kernel/paging.s | $(BUILD_DIR)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/switch.o: kernel/switch.s | $(BUILD_DIR)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/user_test.o: kernel/user_test.s | $(BUILD_DIR)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/kernel.o: kernel/kernel.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/shell.o: kernel/shell.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/gdt.o: kernel/gdt.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/idt.o: kernel/idt.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/pic.o: kernel/pic.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/irq.o: kernel/irq.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/pmm.o: kernel/pmm.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/paging.o: kernel/paging.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/heap.o: kernel/heap.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/task.o: kernel/task.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/syscall.o: kernel/syscall.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/pit.o: drivers/pit.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/keyboard.o: drivers/keyboard.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/serial.o: drivers/serial.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/vga.o: drivers/vga.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/ata.o: drivers/ata.c drivers/ata.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/vfs.o: fs/vfs.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/fat.o: fs/fat.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(TARGET): $(OBJS) linker.ld
	$(LD) $(LDFLAGS) $(OBJS) -o $@

run: $(TARGET) $(DISK_IMAGE)
	$(QEMU) -kernel $(TARGET) -drive file=$(DISK_IMAGE),format=raw,if=ide,index=0,media=disk -serial stdio

run-iso: $(ISO_IMAGE) $(DISK_IMAGE)
	$(QEMU) -m 128M -cdrom $(ISO_IMAGE) -boot d \
		-drive file=$(DISK_IMAGE),format=raw,if=ide,index=0,media=disk \
		-serial stdio

debug: $(TARGET)
	$(QEMU) -kernel $(TARGET) -s -S &
	gdb -ex "target remote localhost:1234" -ex "symbol-file $(TARGET)"

TEST_SCRIPT := tools/run-tests.sh
TEST_LOG := $(BUILD_DIR)/test-results.log

test: $(TARGET) $(DISK_IMAGE) $(TEST_SCRIPT)
	@$(SHELL) $(TEST_SCRIPT) $(QEMU) $(TARGET) $(DISK_IMAGE) $(TEST_LOG)

test-qemu: test

test-keyboard: $(TARGET) $(DISK_IMAGE) tools/test-keyboard.py
\tQEMU=$(QEMU) KERNEL=$(TARGET) DISK=$(DISK_IMAGE) $(PYTHON) tools/test-keyboard.py

test-fs: $(TARGET) $(FS_TEST_SCRIPT) | $(BUILD_DIR)
	$(PYTHON) tools/mkdisk.py --fs-test $(FS_TEST_DISK)
	@$(SHELL) $(FS_TEST_SCRIPT) $(QEMU) $(TARGET) $(FS_TEST_DISK) $(FS_TEST_LOG)

clean:
	rm -rf $(BUILD_DIR)

# Automatically rebuild C objects when any included header changes.
-include $(OBJS:.o=.d)
