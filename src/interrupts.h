/* interrupts.h - IDT, 8259 PIC, PIT timer, and IRQ helpers */
#ifndef INTERRUPTS_H
#define INTERRUPTS_H

#include "types.h"

#define PIT_BASE_FREQ_HZ 1193182U
#define DEFAULT_TICK_HZ  100U

void     interrupts_init(uint32_t tick_hz);
void     pit_set_frequency(uint32_t tick_hz);
uint32_t pit_get_frequency(void);

static inline void interrupts_enable(void) {
    __asm__ volatile ("sti" : : : "memory");
}

static inline void interrupts_disable(void) {
    __asm__ volatile ("cli" : : : "memory");
}

static inline uint32_t irq_save(void) {
    uint32_t flags;
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static inline void irq_restore(uint32_t flags) {
    __asm__ volatile ("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
}

#endif
