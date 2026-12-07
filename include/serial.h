#ifndef SERIAL_H
#define SERIAL_H

#include <stdint.h>

int serial_init(void);
void serial_write_char(char c);
void serial_write(const char* str);
void serial_write_hex(uint32_t value);

#endif
