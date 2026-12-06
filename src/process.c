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
