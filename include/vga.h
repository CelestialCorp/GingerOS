#ifndef VGA_H
#define VGA_H

#include <stdint.h>
#include <stddef.h>

void vga_clear(uint8_t color);
void vga_write_at(const char* str, size_t row, size_t col, uint8_t color);
void vga_write(const char* str, uint8_t color);

#endif
