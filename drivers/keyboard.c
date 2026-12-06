#include "keyboard.h"

#include "io.h"
#include "irq.h"
#include "pic.h"

#include <stddef.h>
#include <stdint.h>

#define KEYBOARD_BUFFER_SIZE 256U

static const char scancode_set1[128] = {
    0,   27,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=',
    '\b','\t','q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']',
    '\n', 0,  'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`',
    0,   '\\','z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0,   '*',
    0,   ' ', 0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   '7', '8', '9', '-', '4', '5', '6',
    '+', '1', '2', '3', '0', '.'
};

static char keyboard_buffer[KEYBOARD_BUFFER_SIZE];
static volatile uint16_t keyboard_head;
static volatile uint16_t keyboard_tail;

static void keyboard_flush_output_buffer(void) {
    for (uint8_t attempts = 0; attempts < 32; attempts++) {
        if ((inb(0x64) & 0x01) == 0) {
            return;
        }
        (void)inb(0x60);
    }
}

static void keyboard_irq_handler(registers_t* regs) {
    uint8_t status = inb(0x64);
    uint8_t scancode;
    char character;

    (void)regs;

    if ((status & 0x01) == 0) {
        return;
    }

    scancode = inb(0x60);
    if ((scancode & 0x80) != 0 || scancode >= sizeof(scancode_set1)) {
        return;
    }

    character = scancode_set1[scancode];
    if (character == 0) {
        return;
    }

    uint16_t next = (uint16_t)((keyboard_head + 1U) &
                               (KEYBOARD_BUFFER_SIZE - 1U));
    if (next != keyboard_tail) {
        keyboard_buffer[keyboard_head] = character;
        keyboard_head = next;
    }
}

int keyboard_init(void) {
    keyboard_flush_output_buffer();
    keyboard_head = 0;
    keyboard_tail = 0;

    if (irq_install_handler(1, keyboard_irq_handler) != 0) {
        return -1;
    }

    pic_clear_mask(1);
    return 0;
}

int keyboard_getchar(char* character) {
    if (character == NULL || keyboard_tail == keyboard_head) {
        return 0;
    }

    *character = keyboard_buffer[keyboard_tail];
    keyboard_tail = (uint16_t)((keyboard_tail + 1U) &
                               (KEYBOARD_BUFFER_SIZE - 1U));
    return 1;
}
