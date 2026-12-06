#ifndef HEAP_H
#define HEAP_H

#include <stddef.h>

int heap_init(void);
int heap_get_stats(size_t* allocated_bytes, size_t* free_bytes);
void* kmalloc(size_t size);
void kfree(void* ptr);
void* kzalloc(size_t size);

#endif
