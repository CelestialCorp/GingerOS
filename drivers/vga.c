#include "vga.h"

#define VGA_WIDTH  80
#define VGA_HEIGHT 25
#define VGA_ADDR   0xB8000

static volatile uint16_t* const vga_buffer = (volatile uint16_t*)VGA_ADDR;
static size_t cursor_row = 0;
static size_t cursor_col = 0;

static uint16_t vga_entry(unsigned char ch, uint8_t color) {
    return ((uint16_t)color << 8) | (uint16_t)ch;
}

static void vga_scroll_if_needed(uint8_t color) {
    if (cursor_row < VGA_HEIGHT) {
        return;
    }

    for (size_t r = 1; r < VGA_HEIGHT; r++) {
        for (size_t c = 0; c < VGA_WIDTH; c++) {
            vga_buffer[(r - 1) * VGA_WIDTH + c] = vga_buffer[r * VGA_WIDTH + c];
        }
    }

    uint16_t blank = vga_entry(' ', color);
    for (size_t c = 0; c < VGA_WIDTH; c++) {
        vga_buffer[(VGA_HEIGHT - 1) * VGA_WIDTH + c] = blank;
    }

    cursor_row = VGA_HEIGHT - 1;
    cursor_col = 0;
}

void vga_clear(uint8_t color) {
    uint16_t blank = vga_entry(' ', color);
    for (size_t i = 0; i < VGA_WIDTH * VGA_HEIGHT; i++) {
        vga_buffer[i] = blank;
    }
    cursor_row = 0;
    cursor_col = 0;
}

void vga_write_at(const char* str, size_t row, size_t col, uint8_t color) {
    if (row >= VGA_HEIGHT || col >= VGA_WIDTH) {
        return;
    }

    size_t idx = row * VGA_WIDTH + col;
    for (size_t i = 0; str[i] != '\0' && (col + i) < VGA_WIDTH; i++) {
        vga_buffer[idx + i] = vga_entry((unsigned char)str[i], color);
    }
}

void vga_write(const char* str, uint8_t color) {
    for (size_t i = 0; str[i] != '\0'; i++) {
        char c = str[i];
        if (c == '\n') {
            cursor_col = 0;
            cursor_row++;
            vga_scroll_if_needed(color);
            continue;
        }
        if (c == '\b') {
            if (cursor_col > 0) {
                cursor_col--;
            } else if (cursor_row > 0) {
                cursor_row--;
                cursor_col = VGA_WIDTH - 1;
            } else {
                continue;
            }
            vga_buffer[cursor_row * VGA_WIDTH + cursor_col] =
                vga_entry(' ', color);
            continue;
        }

        vga_buffer[cursor_row * VGA_WIDTH + cursor_col] =
            vga_entry((unsigned char)c, color);
        cursor_col++;
        if (cursor_col >= VGA_WIDTH) {
            cursor_col = 0;
            cursor_row++;
            vga_scroll_if_needed(color);
        }
    }
}
