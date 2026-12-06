/*
 * scheduler.c - Preemptive Priority + Round-Robin Scheduler with Aging
 *
 * Part A (Context Switch, Preemptive Timer & Configurable Time Quantum):
 *   - Hardware PIT IRQ0 drives scheduler_tick() at DEFAULT_TICK_HZ (100 Hz).
 *   - scheduler_init_stack() builds the initial stack frame for ctx_switch.S.
 *   - scheduler_set_quantum() / scheduler_get_quantum() configure time slice.
 *
 * Part B (Clear Scheduling Policy & Aging):
 *   1. Clear Policy — Preemptive Priority + Round-Robin:
 *      Uses pcb_t priority scale from process.h (0 = highest priority,
 *      PROCESS_MAX_PRIORITY = 31 = lowest, used by the Null process).
 *      Always selects the READY user process with the lowest numerical
 *      effective_priority; ties at the same priority are broken in FIFO
 *      Round-Robin order (lowest rr_order). Falls back to Null (PID 0)
 *      when no user process is READY.
 *   2. Aging (Anti-Starvation):
 *      Every timer tick, each READY user process increments pcb->waiting_ticks.
 *      When waiting_ticks reaches aging_threshold, waiting_ticks resets and
 *      effective_priority improves (decreases toward 0) by aging_boost.
 *      When a process is switched out after running, effective_priority
 *      resets back to its base pcb->priority.
 */
#include "scheduler.h"
#include "interrupts.h"
#include "serial.h"
#include "string.h"

typedef struct sched_slot {
    bool     initialized;
    int32_t  tracked_pid;
    uint32_t effective_priority;
    uint32_t total_ticks;
    uint32_t context_switches;
    uint32_t age_boosts;
    uint32_t rr_order;
} sched_slot_t;

static sched_slot_t g_slots[MAX_PROCESSES];

static volatile int               g_sched_running     = 0;
static volatile uint32_t          g_time_quantum      = DEFAULT_TIME_QUANTUM;
static volatile uint32_t          g_quantum_remaining = DEFAULT_TIME_QUANTUM;
static volatile uint32_t          g_total_ticks       = 0U;
static volatile uint32_t          g_total_switches    = 0U;
static volatile uint32_t          g_total_age_boosts  = 0U;
static volatile sched_tick_hook_t g_tick_hook         = NULL;

static bool     g_aging_enabled   = true;
static uint32_t g_aging_threshold = DEFAULT_AGING_THRESHOLD;
static uint32_t g_aging_boost     = DEFAULT_AGING_BOOST;
static bool     g_trace_enabled   = false;
static uint32_t g_rr_seq          = 0U;

static void sync_slot(uint32_t idx, pcb_t* p) {
    sched_slot_t* s;
    if (idx >= MAX_PROCESSES || p == NULL || !p->used) {
        return;
    }
    s = &g_slots[idx];
    if (!s->initialized || s->tracked_pid != p->pid) {
        s->initialized        = true;
        s->tracked_pid        = p->pid;
        s->effective_priority = (p->priority <= PROCESS_MAX_PRIORITY)
                                    ? p->priority
                                    : PROCESS_MAX_PRIORITY;
        s->total_ticks        = 0U;
        s->context_switches   = 0U;
        s->age_boosts         = 0U;
        s->rr_order           = ++g_rr_seq;
        p->waiting_ticks      = 0U;
    }
}

static int32_t find_slot_by_pid(int32_t pid) {
    uint32_t i;
    for (i = 0U; i < MAX_PROCESSES; i++) {
        pcb_t* p = process_get_at(i);
        if (p != NULL && p->used && p->pid == pid) {
            return (int32_t)i;
        }
    }
    return -1;
}

static pcb_t* pick_next_process(int32_t* out_idx) {
    pcb_t* best = NULL;
    int32_t best_idx = -1;
    uint32_t i;
    pcb_t* null_proc;

    for (i = 1U; i < MAX_PROCESSES; i++) {
        pcb_t* p = process_get_at(i);
        if (p == NULL || !p->used || p->state != READY || p->esp == NULL) {
            continue;
        }
        sync_slot(i, p);

        if (best == NULL) {
            best = p;
            best_idx = (int32_t)i;
        } else if (g_slots[i].effective_priority < g_slots[best_idx].effective_priority) {
            best = p;
            best_idx = (int32_t)i;
        } else if (g_slots[i].effective_priority == g_slots[best_idx].effective_priority &&
                   g_slots[i].rr_order < g_slots[best_idx].rr_order) {
            best = p;
            best_idx = (int32_t)i;
        }
    }

    if (best != NULL) {
        if (out_idx != NULL) {
            *out_idx = best_idx;
        }
        return best;
    }

    null_proc = process_get_at(0U);
    if (null_proc != NULL && null_proc->used &&
        null_proc->state == READY && null_proc->esp != NULL) {
        sync_slot(0U, null_proc);
        if (out_idx != NULL) {
            *out_idx = 0;
        }
        return null_proc;
    }

    if (out_idx != NULL) {
        *out_idx = -1;
    }
    return NULL;
}

static void trace_aging_boost(const pcb_t* p, uint32_t old_prio, uint32_t new_prio) {
    serial_puts("\n[AGE] tick=");
    serial_put_dec(g_total_ticks);
    serial_puts(" PID=");
    serial_put_int(p->pid);
    serial_puts("(");
    serial_puts(p->name);
    serial_puts(") prio ");
    serial_put_dec(old_prio);
    serial_puts(" -> ");
    serial_put_dec(new_prio);
    serial_puts("\n");
}

static void trace_context_switch(const pcb_t* prev, const pcb_t* next, uint32_t eff_prio) {
    serial_puts("\n[CTX] tick=");
    serial_put_dec(g_total_ticks);
    serial_puts(" PID=");
    serial_put_int(prev->pid);
    serial_puts("(");
    serial_puts(prev->name);
    serial_puts(") -> PID=");
    serial_put_int(next->pid);
    serial_puts("(");
    serial_puts(next->name);
    serial_puts(") eff_prio=");
    serial_put_dec(eff_prio);
    serial_puts("\n");
}

void scheduler_init(uint32_t time_quantum_ticks) {
    uint32_t flags = irq_save();

    memset(g_slots, 0, sizeof(g_slots));
    g_sched_running     = 0;
    g_total_ticks       = 0U;
    g_total_switches    = 0U;
    g_total_age_boosts  = 0U;
    g_tick_hook         = NULL;
    g_aging_enabled     = true;
    g_aging_threshold   = DEFAULT_AGING_THRESHOLD;
    g_aging_boost       = DEFAULT_AGING_BOOST;
    g_trace_enabled     = false;
    g_rr_seq            = 0U;

    irq_restore(flags);

    scheduler_set_quantum(time_quantum_ticks);
    g_quantum_remaining = g_time_quantum;
    process_register_reschedule_hook(scheduler_schedule);
}

void scheduler_start(void) {
    uint32_t flags = irq_save();
    g_quantum_remaining = g_time_quantum;
    g_sched_running     = 1;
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

/* Must be called with interrupts disabled (IF = 0) */
void scheduler_schedule(void) {
    pcb_t* prev = process_get_current();
    int32_t prev_idx = -1;
    int32_t next_idx = -1;
    pcb_t* next;
    uint32_t prev_base_prio = PROCESS_MAX_PRIORITY;

    if (prev != NULL) {
        prev_idx = find_slot_by_pid(prev->pid);
        if (prev_idx >= 0) {
            sync_slot((uint32_t)prev_idx, prev);
            prev_base_prio = (prev->priority <= PROCESS_MAX_PRIORITY)
                                 ? prev->priority
                                 : PROCESS_MAX_PRIORITY;
            if (prev->state == CURRENT) {
                /* Reset boosted priority & push to tail of RR queue for this priority */
                g_slots[prev_idx].effective_priority = prev_base_prio;
                g_slots[prev_idx].rr_order           = ++g_rr_seq;
                prev->waiting_ticks                  = 0U;
            }
        }
    }

    next = pick_next_process(&next_idx);
    if (next == NULL || next_idx < 0) {
        g_quantum_remaining = g_time_quantum;
        return;
    }

    /*
     * If prev is still CURRENT (user process, not Null) and every READY
     * process has strictly lower priority (larger number), keep running prev.
     */
    if (prev != NULL && prev->state == CURRENT && prev->pid != 0 &&
        g_slots[next_idx].effective_priority > prev_base_prio) {
        g_quantum_remaining = g_time_quantum;
        return;
    }

    next->waiting_ticks = 0U;
    g_slots[next_idx].context_switches++;
    g_quantum_remaining = g_time_quantum;

    if (g_trace_enabled && prev != NULL) {
        trace_context_switch(prev, next, g_slots[next_idx].effective_priority);
    }

    process_switch_to(next->pid);
}

/* Called from PIT IRQ0 handler with interrupts disabled (IF = 0) */
void scheduler_tick(void) {
    sched_tick_hook_t hook;
    pcb_t* curr;
    pcb_t* best_ready;
    int32_t curr_idx = -1;
    int32_t best_idx = -1;
    uint32_t curr_eff_prio;

    if (!g_sched_running) {
        return;
    }

    g_total_ticks++;
    process_wake_sleepers(g_total_ticks);

    curr = process_get_current();
    if (curr != NULL) {
        curr_idx = find_slot_by_pid(curr->pid);
        if (curr_idx >= 0) {
            sync_slot((uint32_t)curr_idx, curr);
            g_slots[curr_idx].total_ticks++;
        }
    }

    /* Aging pass: boost waiting READY user processes (0 = highest priority) */
    if (g_aging_enabled) {
        uint32_t i;
        for (i = 1U; i < MAX_PROCESSES; i++) {
            pcb_t* p = process_get_at(i);
            if (p == NULL || !p->used || p->state != READY) {
                continue;
            }
            sync_slot(i, p);
            p->waiting_ticks++;
            if (p->waiting_ticks >= g_aging_threshold) {
                p->waiting_ticks = 0U;
                if (g_slots[i].effective_priority > 0U) {
                    uint32_t old_prio = g_slots[i].effective_priority;
                    if (g_slots[i].effective_priority > g_aging_boost) {
                        g_slots[i].effective_priority -= g_aging_boost;
                    } else {
                        g_slots[i].effective_priority = 0U;
                    }
                    g_slots[i].age_boosts++;
                    g_total_age_boosts++;
                    if (g_trace_enabled) {
                        trace_aging_boost(p, old_prio, g_slots[i].effective_priority);
                    }
                }
            }
        }
    }

    hook = g_tick_hook;
    if (hook != NULL) {
        hook(g_total_ticks, g_time_quantum);
    }

    if (curr == NULL || curr->state != CURRENT) {
        scheduler_schedule();
        return;
    }

    if (g_quantum_remaining > 0U) {
        g_quantum_remaining--;
    }

    best_ready = pick_next_process(&best_idx);
    curr_eff_prio = (curr_idx >= 0)
                        ? g_slots[curr_idx].effective_priority
                        : ((curr->priority <= PROCESS_MAX_PRIORITY)
                               ? curr->priority
                               : PROCESS_MAX_PRIORITY);

    /*
     * Preempt immediately if:
     *   - Null process (PID 0) is running while a user process is READY, OR
     *   - A READY user process has strictly higher priority (< numerical value), OR
     *   - Current time quantum expired.
     */
    if (best_ready != NULL && best_idx > 0 &&
        (curr->pid == 0 || g_slots[best_idx].effective_priority < curr_eff_prio)) {
        scheduler_schedule();
        return;
    }

    if (g_quantum_remaining == 0U) {
        scheduler_schedule();
    }
}

void scheduler_yield(void) {
    uint32_t flags = irq_save();
    if (g_sched_running) {
        scheduler_schedule();
    }
    irq_restore(flags);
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

void scheduler_set_aging(bool enabled, uint32_t threshold_ticks, uint32_t boost) {
    uint32_t flags = irq_save();
    g_aging_enabled = enabled;

    if (threshold_ticks < MIN_AGING_THRESHOLD) {
        threshold_ticks = MIN_AGING_THRESHOLD;
    }
    if (threshold_ticks > MAX_AGING_THRESHOLD) {
        threshold_ticks = MAX_AGING_THRESHOLD;
    }
    g_aging_threshold = threshold_ticks;

    if (boost < 1U) {
        boost = 1U;
    }
    if (boost > PROCESS_MAX_PRIORITY) {
        boost = PROCESS_MAX_PRIORITY;
    }
    g_aging_boost = boost;
    irq_restore(flags);
}

void scheduler_set_aging_enabled(bool enabled) {
    uint32_t flags = irq_save();
    g_aging_enabled = enabled;
    irq_restore(flags);
}

void scheduler_set_trace(bool enabled) {
    uint32_t flags = irq_save();
    g_trace_enabled = enabled;
    irq_restore(flags);
}

bool scheduler_get_trace(void) {
    return g_trace_enabled;
}

const char* scheduler_policy_name(void) {
    return "Preemptive Priority + Round-Robin with Aging";
}

void scheduler_get_stats(scheduler_stats_t* out) {
    uint32_t flags;
    if (out == NULL) {
        return;
    }
    flags = irq_save();
    out->time_quantum     = g_time_quantum;
    out->tick_hz          = pit_get_frequency();
    out->aging_enabled    = g_aging_enabled;
    out->aging_threshold  = g_aging_threshold;
    out->aging_boost      = g_aging_boost;
    out->total_ticks      = g_total_ticks;
    out->total_switches   = g_total_switches;
    out->total_age_boosts = g_total_age_boosts;
    out->trace_enabled    = g_trace_enabled;
    irq_restore(flags);
}

bool scheduler_get_proc_info(int32_t pid, scheduler_proc_info_t* out) {
    uint32_t flags;
    int32_t idx;
    pcb_t* p;

    if (out == NULL) {
        return false;
    }

    flags = irq_save();
    idx = find_slot_by_pid(pid);
    if (idx < 0) {
        irq_restore(flags);
        return false;
    }
    p = process_get_at((uint32_t)idx);
    if (p == NULL) {
        irq_restore(flags);
        return false;
    }
    sync_slot((uint32_t)idx, p);

    out->pid                = p->pid;
    out->base_priority      = p->priority;
    out->effective_priority = g_slots[idx].effective_priority;
    out->waiting_ticks      = p->waiting_ticks;
    out->total_ticks        = g_slots[idx].total_ticks;
    out->context_switches   = g_slots[idx].context_switches;
    out->age_boosts         = g_slots[idx].age_boosts;
    irq_restore(flags);
    return true;
}

void scheduler_print_stats(void) {
    scheduler_stats_t st;
    scheduler_get_stats(&st);

    serial_puts("\nSCHEDULER STATS\n");
    serial_puts("Policy          : ");
    serial_puts(scheduler_policy_name());
    serial_puts("\nTime Quantum    : ");
    serial_put_dec(st.time_quantum);
    serial_puts(" ticks\nAging           : ");
    serial_puts(st.aging_enabled ? "ENABLED" : "DISABLED");
    serial_puts(" (threshold=");
    serial_put_dec(st.aging_threshold);
    serial_puts(", boost=");
    serial_put_dec(st.aging_boost);
    serial_puts(")\nTotal Ticks     : ");
    serial_put_dec(st.total_ticks);
    serial_puts("\nContext Switches: ");
    serial_put_dec(st.total_switches);
    serial_puts("\nAging Boosts    : ");
    serial_put_dec(st.total_age_boosts);
    serial_puts("\n");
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
