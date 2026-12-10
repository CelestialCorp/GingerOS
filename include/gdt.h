#ifndef GDT_H
#define GDT_H

#include <stdint.h>

/* Segment selectors (index * 8 | RPL) */
#define SEG_KERNEL_CODE 0x08   /* GDT index 1, RPL 0 */
#define SEG_KERNEL_DATA 0x10   /* GDT index 2, RPL 0 */
#define SEG_USER_CODE   0x1B   /* GDT index 3, RPL 3 */
#define SEG_USER_DATA   0x23   /* GDT index 4, RPL 3 */

void gdt_init(void);
void gdt_set_kernel_stack(uint32_t esp0);

#endif
