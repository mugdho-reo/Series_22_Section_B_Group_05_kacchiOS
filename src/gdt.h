/* gdt.h - Global Descriptor Table setup for 32-bit flat protected mode */
#ifndef GDT_H
#define GDT_H

#include "types.h"

#define GDT_KERNEL_CODE_SEL 0x08
#define GDT_KERNEL_DATA_SEL 0x10

void gdt_init(void);

#endif
