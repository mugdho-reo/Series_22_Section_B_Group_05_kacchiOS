/*
 * scheduler.c - Part A: Context Switch, Preemptive Timer & Configurable Quantum
 *
 * Provides the hardware-backed preemptive tick hook, stack-frame builder for
 * new processes, safe assembly context switching (ctx_switch.S), and runtime-
 * configurable time quantum. Part B plugs the scheduling policy (Priority +
 * Round-Robin) and Aging logic into scheduler_register_tick_hook().
 */
#include "scheduler.h"
#include "interrupts.h"

static volatile int               g_sched_running  = 0;
static volatile uint32_t          g_time_quantum   = DEFAULT_TIME_QUANTUM;
static volatile uint32_t          g_total_ticks    = 0U;
static volatile uint32_t          g_total_switches = 0U;
static volatile sched_tick_hook_t g_tick_hook      = NULL;

void scheduler_init(uint32_t time_quantum_ticks) {
    uint32_t flags = irq_save();

    g_sched_running  = 0;
    g_total_ticks    = 0U;
    g_total_switches = 0U;
    g_tick_hook      = NULL;

    irq_restore(flags);
    scheduler_set_quantum(time_quantum_ticks);
}

void scheduler_start(void) {
    uint32_t flags = irq_save();
    g_sched_running = 1;
    irq_restore(flags);
}

void scheduler_stop(void) {
    uint32_t flags = irq_save();
    g_sched_running = 0;
    irq_restore(flags);
}

int scheduler_is_running(void) {
    return g_sched_running;
}

void scheduler_register_tick_hook(sched_tick_hook_t hook) {
    uint32_t flags = irq_save();
    g_tick_hook = hook;
    irq_restore(flags);
}

/* Called from PIT IRQ0 handler with interrupts disabled (IF = 0) */
void scheduler_tick(void) {
    sched_tick_hook_t hook;

    if (!g_sched_running) {
        return;
    }

    g_total_ticks++;
    hook = g_tick_hook;
    if (hook != NULL) {
        hook(g_total_ticks, g_time_quantum);
    }
}

void scheduler_set_quantum(uint32_t ticks) {
    uint32_t flags = irq_save();
    if (ticks < MIN_TIME_QUANTUM) {
        ticks = MIN_TIME_QUANTUM;
    }
    if (ticks > MAX_TIME_QUANTUM) {
        ticks = MAX_TIME_QUANTUM;
    }
    g_time_quantum = ticks;
    irq_restore(flags);
}

uint32_t scheduler_get_quantum(void) {
    return g_time_quantum;
}

uint32_t scheduler_get_ticks(void) {
    return g_total_ticks;
}

uint32_t scheduler_get_switches(void) {
    return g_total_switches;
}

uint32_t* scheduler_init_stack(uint8_t* stack_base, uint32_t stack_size,
                               void (*trampoline)(void)) {
    uint32_t top;
    uint32_t* sp;

    if (stack_base == NULL || stack_size < 64U || trampoline == NULL) {
        return NULL;
    }

    /* Align stack top to 16 bytes for i386 SysV ABI */
    top = ((uint32_t)stack_base + stack_size) & ~15U;
    sp  = (uint32_t*)top;

    *(--sp) = 0U;                   /* Fake return addr above trampoline */
    *(--sp) = (uint32_t)trampoline; /* EIP popped by ctx_switch ret */
    *(--sp) = 0U;                   /* EBP */
    *(--sp) = 0U;                   /* EBX */
    *(--sp) = 0U;                   /* ESI */
    *(--sp) = 0U;                   /* EDI */
    *(--sp) = 0x00000202U;          /* EFLAGS: IF=1, reserved bit 1=1 */

    return sp;
}

void scheduler_context_switch(uint32_t** old_esp, uint32_t* new_esp) {
    if (old_esp == NULL || new_esp == NULL) {
        return;
    }
    g_total_switches++;
    ctx_switch(old_esp, new_esp);
}
