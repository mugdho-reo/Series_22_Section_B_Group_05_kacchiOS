/* scheduler.h - Scheduler interface (Part A: Context Switch, Timer & Quantum) */
#ifndef SCHEDULER_H
#define SCHEDULER_H

#include "types.h"

#define MIN_TIME_QUANTUM        1U
#define MAX_TIME_QUANTUM        100U
#define DEFAULT_TIME_QUANTUM    5U    /* 5 ticks = 50 ms at 100 Hz */

typedef void (*sched_tick_hook_t)(uint32_t total_ticks, uint32_t time_quantum);

/* Part A: Scheduler lifecycle, timer tick, context switch & configurable quantum */
void      scheduler_init(uint32_t time_quantum_ticks);
void      scheduler_start(void);
void      scheduler_stop(void);
int       scheduler_is_running(void);

void      scheduler_tick(void);
void      scheduler_register_tick_hook(sched_tick_hook_t hook);

void      scheduler_set_quantum(uint32_t ticks);
uint32_t  scheduler_get_quantum(void);
uint32_t  scheduler_get_ticks(void);
uint32_t  scheduler_get_switches(void);

uint32_t* scheduler_init_stack(uint8_t* stack_base, uint32_t stack_size,
                               void (*trampoline)(void));
void      scheduler_context_switch(uint32_t** old_esp, uint32_t* new_esp);

/* Low-level assembly context switch (ctx_switch.S) */
extern void ctx_switch(uint32_t** old_esp, uint32_t* new_esp);

#endif
