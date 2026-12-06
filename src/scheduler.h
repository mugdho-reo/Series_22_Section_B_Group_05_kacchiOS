/*
 * scheduler.h - Scheduler Interface
 *   Part A: Context Switch, Preemptive Timer & Configurable Time Quantum
 *   Part B: Clear Scheduling Policy (Priority + Round-Robin) & Aging
 */
#ifndef SCHEDULER_H
#define SCHEDULER_H

#include "types.h"
#include "process.h"

#define MIN_TIME_QUANTUM        1U
#define MAX_TIME_QUANTUM        100U
#define DEFAULT_TIME_QUANTUM    5U    /* 5 ticks = 50 ms at 100 Hz */

#define MIN_AGING_THRESHOLD     1U
#define MAX_AGING_THRESHOLD     500U
#define DEFAULT_AGING_THRESHOLD 8U    /* Boost priority after 8 waiting ticks */
#define DEFAULT_AGING_BOOST     1U

typedef void (*sched_tick_hook_t)(uint32_t total_ticks, uint32_t time_quantum);

typedef struct scheduler_stats {
    uint32_t time_quantum;
    uint32_t tick_hz;
    bool     aging_enabled;
    uint32_t aging_threshold;
    uint32_t aging_boost;
    uint32_t total_ticks;
    uint32_t total_switches;
    uint32_t total_age_boosts;
    bool     trace_enabled;
} scheduler_stats_t;

typedef struct scheduler_proc_info {
    int32_t  pid;
    uint32_t base_priority;
    uint32_t effective_priority;
    uint32_t waiting_ticks;
    uint32_t total_ticks;
    uint32_t context_switches;
    uint32_t age_boosts;
} scheduler_proc_info_t;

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

/* Part B: Clear Scheduling Policy (Priority + Round-Robin) & Aging */
void        scheduler_schedule(void);
void        scheduler_yield(void);

void        scheduler_set_aging(bool enabled, uint32_t threshold_ticks, uint32_t boost);
void        scheduler_set_aging_enabled(bool enabled);

void        scheduler_set_trace(bool enabled);
bool        scheduler_get_trace(void);
const char* scheduler_policy_name(void);
void        scheduler_get_stats(scheduler_stats_t* out);
bool        scheduler_get_proc_info(int32_t pid, scheduler_proc_info_t* out);
void        scheduler_print_stats(void);

/* Low-level assembly context switch (ctx_switch.S) */
extern void ctx_switch(uint32_t** old_esp, uint32_t* new_esp);

#endif
