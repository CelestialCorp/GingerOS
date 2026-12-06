#ifndef SERIAL_H
#define SERIAL_H

int serial_init(void);
void serial_write_char(char c);
void serial_write(const char* str);

#endif
