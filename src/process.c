#include "process.h"
#include "string.h"
#include "memory.h"
#include "scheduler.h"
#include "interrupts.h"
#include "serial.h"

static pcb_t process_table[MAX_PROCESSES];
static pcb_t *current_process;
static uint32_t next_pid;
static process_reschedule_hook_t reschedule_hook;

/* Call once at boot, before starting the scheduler. */
void process_init(void) {
    memset(process_table, 0, sizeof(process_table));
    next_pid = 1U;
    reschedule_hook = NULL;
    current_process = &process_table[0];
    current_process->used = true;
    current_process->pid = 0;
    current_process->state = CURRENT;
    current_process->priority = PROCESS_MAX_PRIORITY;
    strncpy(current_process->name, "Null", PROCESS_NAME_SIZE - 1U);
}

/* Internal helpers are called with interrupts disabled. */
static pcb_t *find_pid(int32_t pid) {
    uint32_t i;
    if (pid < 0) return NULL;
    for (i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].used && process_table[i].pid == pid)
            return &process_table[i];
    }
    return NULL;
}

static int32_t allocate_pid(void) {
    uint32_t i;
    for (i = 0; i < MAX_PROCESSES; i++) {
        int32_t pid = (int32_t)next_pid;
        next_pid = (next_pid == 0x7fffffffU) ? 1U : next_pid + 1U;
        if (find_pid(pid) == NULL) return pid;
    }
    return PROCESS_INVALID_PID;
}

static void process_trampoline(void) {
    uint32_t flags = irq_save();
    void (*entry)(void) = current_process->entry;
    irq_restore(flags);
    if (entry != NULL) entry();
    process_exit();
}

int32_t process_create(const char *name, void (*entry)(void), uint32_t priority) {
    uint32_t i, flags;
    pcb_t *p = NULL;
    int32_t pid;
    if (name == NULL || name[0] == '\0' || entry == NULL ||
        priority > PROCESS_MAX_PRIORITY) return PROCESS_INVALID_PID;

    flags = irq_save();
    for (i = 1; i < MAX_PROCESSES; i++) {
        if (!process_table[i].used) { p = &process_table[i]; break; }
    }
    if (p == NULL) { irq_restore(flags); return PROCESS_INVALID_PID; }

    memset(p, 0, sizeof(*p));
    p->state = NEW;
    pid = allocate_pid();
    if (pid == PROCESS_INVALID_PID) goto fail;
    p->stack_base = kstack_alloc();
    if (p->stack_base == NULL) goto fail;
    p->esp = scheduler_init_stack(p->stack_base, KSTACK_SIZE, process_trampoline);
    if (p->esp == NULL) goto fail;

    p->pid = pid;
    p->entry = entry;
    p->priority = priority;
    strncpy(p->name, name, PROCESS_NAME_SIZE - 1U);
    p->state = READY;
    p->used = true;
    irq_restore(flags);
    return pid;

fail:
    if (p->stack_base != NULL) kstack_free(p->stack_base);
    memset(p, 0, sizeof(*p));
    irq_restore(flags);
    return PROCESS_INVALID_PID;
}

void *process_alloc_heap(int32_t pid, size_t size) {
    uint32_t i, flags;
    pcb_t *p;
    void *ptr = NULL;
    if (size == 0U || size > HEAP_SIZE - sizeof(mem_block_t)) return NULL;
    flags = irq_save();
    p = find_pid(pid);
    if (p != NULL && p->state != TERMINATED) {
        for (i = 0; i < PROCESS_MAX_HEAP; i++) {
            if (p->heap[i] == NULL) {
                ptr = kmalloc(size);
                p->heap[i] = ptr;
                break;
            }
        }
    }
    irq_restore(flags);
    return ptr;
}

void process_register_reschedule_hook(process_reschedule_hook_t hook) {
    uint32_t flags = irq_save();
    reschedule_hook = hook;
    irq_restore(flags);
}

pcb_t *process_get_at(uint32_t index) {
    if (index >= MAX_PROCESSES || !process_table[index].used) return NULL;
    return &process_table[index];
}

/* Only this function changes the current PCB during normal scheduling. */
bool process_switch_to(int32_t pid) {
    uint32_t flags = irq_save();
    pcb_t *prev = current_process;
    pcb_t *next = find_pid(pid);
    if (prev == NULL || next == NULL || next == prev ||
        next->state != READY || next->esp == NULL) {
        irq_restore(flags);
        return false;
    }
    if (prev->state == CURRENT) prev->state = READY;
    next->state = CURRENT;
    current_process = next;
    scheduler_context_switch(&prev->esp, next->esp);
    /* This line runs when the previous context is scheduled again. */
    irq_restore(flags);
    return true;
}

bool process_terminate(int32_t pid) {
    uint32_t flags = irq_save();
    pcb_t *p = find_pid(pid);
    if (p == NULL || pid == 0 || p->state == TERMINATED) {
        irq_restore(flags);
        return false;
    }
    if (p == current_process) {
        /* Keep interrupts disabled through the exit handoff. */
        process_exit();
    }
    p->state = TERMINATED;
    irq_restore(flags);
    return true;
}

void process_exit(void) {
    interrupts_disable();
    if (current_process != NULL && current_process->pid != 0) {
        current_process->state = TERMINATED;
        if (reschedule_hook != NULL) reschedule_hook();
        /* If policy is absent or did not dispatch, try the saved null context. */
        process_switch_to(0);
    }
    /* Reaching here indicates a broken scheduler handoff. Never return. */
    serial_puts("\n[KERNEL PANIC] process_exit could not switch\n");
    for (;;) __asm__ volatile ("cli; hlt");
}

void process_reap_terminated(void) {
    uint32_t i, j, flags = irq_save();
    for (i = 1; i < MAX_PROCESSES; i++) {
        pcb_t *p = &process_table[i];
        if (!p->used || p == current_process || p->state != TERMINATED) continue;
        for (j = 0; j < PROCESS_MAX_HEAP; j++) {
            if (p->heap[j] != NULL) kfree(p->heap[j]);
        }
        if (p->stack_base != NULL) kstack_free(p->stack_base);
        memset(p, 0, sizeof(*p));
    }
    irq_restore(flags);
}

/* Phase 5: state transitions and process utilities. */
static bool is_valid_transition(process_state_t from, process_state_t to) {
    switch (from) {
        case NEW: return to == READY;
        case READY: return to == CURRENT || to == TERMINATED;
        case CURRENT: return to == READY || to == BLOCKED ||
                             to == SLEEPING || to == TERMINATED;
        case BLOCKED:
        case SLEEPING: return to == READY || to == TERMINATED;
        case TERMINATED: return false;
        default: return false;
    }
}

static bool transition_locked(pcb_t *p, process_state_t to) {
    if (p == NULL || !is_valid_transition(p->state, to)) return false;
    p->state = to;
    return true;
}

/* A real scheduler hook must select another READY process. On a failed
 * handoff the original process is restored rather than left blocked. */
static bool wait_current_locked(process_state_t state, process_wait_t reason,
                                uint32_t wake_tick) {
    pcb_t *p = current_process;
    if (p == NULL || p->pid == 0 || p->state != CURRENT ||
        reschedule_hook == NULL) return false;
    p->wait_reason = reason;
    p->wake_tick = wake_tick;
    if (!transition_locked(p, state)) return false;
    reschedule_hook();
    if (current_process != p || p->state != CURRENT) {
        /* Contract violation: no context switch took place. */
        if (current_process == p) {
            p->state = CURRENT;
            p->wait_reason = WAIT_NONE;
            p->wake_tick = 0U;
        }
        return false;
    }
    return true;
}

bool process_block(void) {
    uint32_t flags = irq_save();
    bool ok = wait_current_locked(BLOCKED, WAIT_MANUAL, 0U);
    irq_restore(flags);
    return ok;
}

bool process_unblock(int32_t pid) {
    uint32_t flags = irq_save();
    pcb_t *p = find_pid(pid);
    bool ok = false;
    if (p != NULL && p->state == BLOCKED && p->wait_reason == WAIT_MANUAL) {
        ok = transition_locked(p, READY);
        if (ok) p->wait_reason = WAIT_NONE;
    }
    irq_restore(flags);
    return ok;
}

bool process_sleep(uint32_t ticks) {
    uint32_t flags;
    bool ok;
    /* Restrict delay to half of the uint32 range for wrap-safe comparison. */
    if (ticks == 0U || ticks > 0x7fffffffU) return false;
    flags = irq_save();
    ok = wait_current_locked(SLEEPING, WAIT_NONE, scheduler_get_ticks() + ticks);
    irq_restore(flags);
    return ok;
}

void process_wake_sleepers(uint32_t now) {
    uint32_t i, flags = irq_save();
    for (i = 1; i < MAX_PROCESSES; i++) {
        pcb_t *p = &process_table[i];
        if (p->used && p->state == SLEEPING &&
            (uint32_t)(now - p->wake_tick) < 0x80000000U) {
            transition_locked(p, READY);
            p->wake_tick = 0U;
        }
    }
    irq_restore(flags);
}

/* Scheduler dispatch, sleep deadlines and IPC wakeups use their dedicated
 * APIs. This public setter supports manual block/unblock and termination. */
bool process_set_state(int32_t pid, process_state_t state) {
    uint32_t flags = irq_save();
    pcb_t *p = find_pid(pid);
    bool ok = false;
    if (p != NULL && is_valid_transition(p->state, state)) {
        if (state == TERMINATED) ok = process_terminate(pid);
        else if (state == BLOCKED && p == current_process) ok = process_block();
        else if (state == READY && p->state == BLOCKED) ok = process_unblock(pid);
    }
    irq_restore(flags);
    return ok;
}

pcb_t *process_get_by_pid(int32_t pid) {
    uint32_t flags = irq_save();
    pcb_t *p = find_pid(pid);
    irq_restore(flags);
    return p;
}

pcb_t *process_get_current(void) {
    uint32_t flags = irq_save();
    pcb_t *p = current_process;
    irq_restore(flags);
    return p;
}

/* Includes the null process and terminated slots until they are reaped. */
uint32_t process_get_count(void) {
    uint32_t i, count = 0U, flags = irq_save();
    for (i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].used) count++;
    }
    irq_restore(flags);
    return count;
}

static const char *state_name(process_state_t state) {
    switch (state) {
        case NEW: return "NEW";
        case READY: return "READY";
        case CURRENT: return "CURRENT";
        case BLOCKED: return "BLOCKED";
        case SLEEPING: return "SLEEPING";
        case TERMINATED: return "TERMINATED";
        default: return "UNKNOWN";
    }
}

void process_print_table(void) {
    uint32_t i, flags = irq_save();
    serial_puts("PID\tNAME\tSTATE\tPRIORITY\n");
    for (i = 0; i < MAX_PROCESSES; i++) {
        pcb_t *p = &process_table[i];
        if (!p->used) continue;
        serial_put_int(p->pid);
        serial_puts("\t"); serial_puts(p->name);
        serial_puts("\t"); serial_puts(state_name(p->state));
        serial_puts("\t"); serial_put_dec(p->priority);
        serial_puts("\n");
    }
    serial_puts("Total processes: ");
    serial_put_dec(process_get_count());
    serial_puts("\n");
    irq_restore(flags);
}

/* Phase 5: per-process circular mailbox IPC. */
bool ipc_send(int32_t dest_pid, uint32_t payload) {
    uint32_t flags = irq_save();
    pcb_t *dest = find_pid(dest_pid);
    if (current_process == NULL || current_process->state != CURRENT ||
        dest == NULL || dest->state == TERMINATED ||
        dest->mail_count >= IPC_MAILBOX_SIZE) {
        irq_restore(flags);
        return false;
    }
    dest->mailbox[dest->mail_tail].sender_pid = current_process->pid;
    dest->mailbox[dest->mail_tail].payload = payload;
    dest->mail_tail = (dest->mail_tail + 1U) % IPC_MAILBOX_SIZE;
    dest->mail_count++;
    if (dest->state == BLOCKED && dest->wait_reason == WAIT_IPC) {
        transition_locked(dest, READY);
        dest->wait_reason = WAIT_NONE;
    }
    irq_restore(flags);
    return true;
}

bool ipc_recv(ipc_msg_t *out, bool blocking) {
    uint32_t flags;
    pcb_t *p;
    if (out == NULL) return false;
    flags = irq_save();
    p = current_process;
    if (p == NULL || p->state != CURRENT) {
        irq_restore(flags);
        return false;
    }
    while (p->mail_count == 0U) {
        if (!blocking || !wait_current_locked(BLOCKED, WAIT_IPC, 0U)) {
            irq_restore(flags);
            return false;
        }
    }
    *out = p->mailbox[p->mail_head];
    p->mail_head = (p->mail_head + 1U) % IPC_MAILBOX_SIZE;
    p->mail_count--;
    irq_restore(flags);
    return true;
}

bool ipc_has_message(int32_t pid) {
    uint32_t flags = irq_save();
    pcb_t *p = find_pid(pid);
    bool result = p != NULL && p->state != TERMINATED && p->mail_count != 0U;
    irq_restore(flags);
    return result;
}
