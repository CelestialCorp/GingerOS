#include "keyboard.h"

#include "io.h"
#include "irq.h"
#include "pic.h"

#include <stddef.h>
#include <stdint.h>

#define KEYBOARD_DATA_PORT       0x60U
#define KEYBOARD_STATUS_PORT     0x64U
#define KEYBOARD_BUFFER_SIZE     256U
#define I8042_WAIT_LIMIT         100000U
#define I8042_STATUS_OUTPUT_FULL 0x01U
#define I8042_STATUS_INPUT_FULL  0x02U
#define I8042_STATUS_AUXILIARY   0x20U
#define I8042_STATUS_TIMEOUT     0x40U
#define I8042_STATUS_PARITY      0x80U

#define I8042_CMD_READ_CONFIG    0x20U
#define I8042_CMD_WRITE_CONFIG   0x60U
#define I8042_CMD_DISABLE_PORT1  0xADU
#define I8042_CMD_ENABLE_PORT1   0xAEU
#define I8042_CMD_DISABLE_PORT2  0xA7U

#define KEYBOARD_CMD_ENABLE_SCAN 0xF4U
#define KEYBOARD_RESPONSE_ACK    0xFAU
#define KEYBOARD_RESPONSE_RESEND 0xFEU

static const char scancode_set1[128] = {
    0,   27,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=',
    '\b','\t','q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']',
    '\n', 0,  'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`',
    0,   '\\','z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0,   '*',
    0,   ' ', 0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   '7', '8', '9', '-', '4', '5', '6', '+', '1', '2', '3', '0',
    '.'
};

static const char scancode_set1_shift[128] = {
    0,   27,  '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+',
    '\b','\t','Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}',
    '\n', 0,  'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~',
    0,   '|', 'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0,   '*',
    0,   ' ', 0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   '7', '8', '9', '-', '4', '5', '6', '+', '1', '2', '3', '0',
    '.'
};

static char keyboard_buffer[KEYBOARD_BUFFER_SIZE];
static volatile uint16_t keyboard_head;
static volatile uint16_t keyboard_tail;
static uint8_t keyboard_left_shift;
static uint8_t keyboard_right_shift;
static uint8_t keyboard_caps_lock;
static uint8_t keyboard_caps_lock_down;
static uint8_t keyboard_extended_prefix;
static uint8_t keyboard_pause_bytes;

static int i8042_wait_input_empty(void) {
    for (uint32_t attempt = 0; attempt < I8042_WAIT_LIMIT; attempt++) {
        if ((inb(KEYBOARD_STATUS_PORT) & I8042_STATUS_INPUT_FULL) == 0) {
            return 0;
        }
    }
    return -1;
}

static int i8042_wait_output_full(uint8_t* status) {
    if (status == NULL) {
        return -1;
    }

    for (uint32_t attempt = 0; attempt < I8042_WAIT_LIMIT; attempt++) {
        uint8_t current = inb(KEYBOARD_STATUS_PORT);
        if ((current & I8042_STATUS_OUTPUT_FULL) != 0) {
            *status = current;
            return 0;
        }
    }
    return -1;
}

static int i8042_write_command(uint8_t command) {
    if (i8042_wait_input_empty() != 0) {
        return -1;
    }
    outb(KEYBOARD_STATUS_PORT, command);
    return 0;
}

static int i8042_write_data(uint8_t data) {
    if (i8042_wait_input_empty() != 0) {
        return -1;
    }
    outb(KEYBOARD_DATA_PORT, data);
    return 0;
}

static void i8042_flush_output(void) {
    for (uint32_t attempt = 0; attempt < 256U; attempt++) {
        uint8_t status = inb(KEYBOARD_STATUS_PORT);
        if ((status & I8042_STATUS_OUTPUT_FULL) == 0) {
            break;
        }
        (void)inb(KEYBOARD_DATA_PORT);
    }
}

static int i8042_read_config(uint8_t* config) {
    uint8_t status;

    if (config == NULL ||
        i8042_write_command(I8042_CMD_READ_CONFIG) != 0 ||
        i8042_wait_output_full(&status) != 0) {
        return -1;
    }
    if ((status & (I8042_STATUS_AUXILIARY |
                   I8042_STATUS_TIMEOUT |
                   I8042_STATUS_PARITY)) != 0) {
        (void)inb(KEYBOARD_DATA_PORT);
        return -1;
    }

    *config = inb(KEYBOARD_DATA_PORT);
    return 0;
}

static int keyboard_send_command(uint8_t command) {
    for (uint8_t attempt = 0; attempt < 3U; attempt++) {
        uint8_t status;
        uint8_t response;

        if (i8042_write_data(command) != 0 ||
            i8042_wait_output_full(&status) != 0) {
            return -1;
        }
        response = inb(KEYBOARD_DATA_PORT);
        if ((status & (I8042_STATUS_AUXILIARY |
                       I8042_STATUS_TIMEOUT |
                       I8042_STATUS_PARITY)) != 0) {
            return -1;
        }
        if (response == KEYBOARD_RESPONSE_ACK) {
            return 0;
        }
        if (response != KEYBOARD_RESPONSE_RESEND) {
            return -1;
        }
    }
    return -1;
}

static void keyboard_buffer_character(char character) {
    uint16_t next = (uint16_t)((keyboard_head + 1U) &
                               (KEYBOARD_BUFFER_SIZE - 1U));

    if (next != keyboard_tail) {
        keyboard_buffer[keyboard_head] = character;
        keyboard_head = next;
    }
}

static void keyboard_process_scancode(uint8_t scancode) {
    uint8_t released = (uint8_t)(scancode & 0x80U);
    uint8_t code = (uint8_t)(scancode & 0x7FU);
    uint8_t shift_active;
    char character;

    if (keyboard_pause_bytes != 0) {
        keyboard_pause_bytes--;
        return;
    }
    if (scancode == 0xE1U) {
        keyboard_pause_bytes = 5U;
        keyboard_extended_prefix = 0;
        return;
    }
    if (scancode == 0xE0U) {
        keyboard_extended_prefix = 1;
        return;
    }
    if (keyboard_extended_prefix != 0) {
        keyboard_extended_prefix = 0;
        return;
    }

    if (code == 0x2AU) {
        keyboard_left_shift = (uint8_t)!released;
        return;
    }
    if (code == 0x36U) {
        keyboard_right_shift = (uint8_t)!released;
        return;
    }
    if (code == 0x3AU) {
        if (released) {
            keyboard_caps_lock_down = 0;
        } else if (!keyboard_caps_lock_down) {
            keyboard_caps_lock ^= 1U;
            keyboard_caps_lock_down = 1;
        }
        return;
    }
    if (released || code >= sizeof(scancode_set1)) {
        return;
    }

    shift_active = (uint8_t)(keyboard_left_shift || keyboard_right_shift);
    character = shift_active ? scancode_set1_shift[code]
                             : scancode_set1[code];

    if (scancode_set1[code] >= 'a' && scancode_set1[code] <= 'z') {
        if ((keyboard_caps_lock ^ shift_active) != 0) {
            character = (char)(scancode_set1[code] - 'a' + 'A');
        } else {
            character = scancode_set1[code];
        }
    }

    if (character != 0) {
        keyboard_buffer_character(character);
    }
}

static void keyboard_irq_handler(registers_t* regs) {
    uint8_t status;
    uint8_t scancode;

    (void)regs;
    status = inb(KEYBOARD_STATUS_PORT);
    if ((status & I8042_STATUS_OUTPUT_FULL) == 0) {
        return;
    }

    scancode = inb(KEYBOARD_DATA_PORT);
    if ((status & (I8042_STATUS_AUXILIARY |
                   I8042_STATUS_TIMEOUT |
                   I8042_STATUS_PARITY)) != 0) {
        return;
    }

    keyboard_process_scancode(scancode);
}

int keyboard_init(void) {
    uint8_t config;

    keyboard_head = 0;
    keyboard_tail = 0;
    keyboard_left_shift = 0;
    keyboard_right_shift = 0;
    keyboard_caps_lock = 0;
    keyboard_caps_lock_down = 0;
    keyboard_extended_prefix = 0;
    keyboard_pause_bytes = 0;

    /* Keep both ports disabled while configuring the controller. */
    if (i8042_write_command(I8042_CMD_DISABLE_PORT1) != 0 ||
        i8042_write_command(I8042_CMD_DISABLE_PORT2) != 0) {
        return -1;
    }
    i8042_flush_output();

    if (i8042_read_config(&config) != 0) {
        return -1;
    }

    /* Enable IRQ1 and Set-1 translation; leave the auxiliary port disabled. */
    config = (uint8_t)((config | 0x41U | 0x20U) & (uint8_t)~0x12U);
    if (i8042_write_command(I8042_CMD_WRITE_CONFIG) != 0 ||
        i8042_write_data(config) != 0 ||
        irq_install_handler(1, keyboard_irq_handler) != 0 ||
        i8042_write_command(I8042_CMD_ENABLE_PORT1) != 0 ||
        keyboard_send_command(KEYBOARD_CMD_ENABLE_SCAN) != 0) {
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
