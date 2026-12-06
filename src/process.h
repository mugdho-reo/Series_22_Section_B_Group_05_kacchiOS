#ifndef PROCESS_H
#define PROCESS_H

#include "types.h"

#define MAX_PROCESSES 64U
#define PROCESS_NAME_SIZE 24U
#define PROCESS_MAX_HEAP 16U
#define IPC_MAILBOX_SIZE 8U
#define PROCESS_MAX_PRIORITY 31U  /* 0 = highest priority */
#define PROCESS_INVALID_PID (-1)

typedef enum {
    NEW, READY, CURRENT, BLOCKED, SLEEPING, TERMINATED
} process_state_t;

typedef enum {
    WAIT_NONE, WAIT_MANUAL, WAIT_IPC
} process_wait_t;

typedef struct {
    int32_t sender_pid;
    uint32_t payload;
} ipc_msg_t;

typedef struct {
    bool used;
    int32_t pid;
    char name[PROCESS_NAME_SIZE];
    process_state_t state;
    uint32_t priority;
    uint32_t waiting_ticks;
    uint32_t *esp;
    void *stack_base;
    void (*entry)(void);
    void *heap[PROCESS_MAX_HEAP];
    uint32_t wake_tick;
    process_wait_t wait_reason;
    ipc_msg_t mailbox[IPC_MAILBOX_SIZE];
    uint32_t mail_head, mail_tail, mail_count;
} pcb_t;

/* Process lifecycle (Phase 4). */
void process_init(void);

int32_t process_create(const char *name, void (*entry)(void), uint32_t priority);
void *process_alloc_heap(int32_t pid, size_t size);
bool process_terminate(int32_t pid);
void process_exit(void) __attribute__((noreturn));
void process_reap_terminated(void);

/* Scheduler integration. The hook runs with interrupts disabled and must
 * dispatch a READY process when the current one cannot continue. */
typedef void (*process_reschedule_hook_t)(void);
void process_register_reschedule_hook(process_reschedule_hook_t hook);
bool process_switch_to(int32_t pid);
/* Returned pointers are borrowed: disable interrupts while using them. */
pcb_t *process_get_at(uint32_t index);

/* State transitions and utilities (Phase 5, commit 1). */
bool process_set_state(int32_t pid, process_state_t state);
bool process_block(void);
bool process_unblock(int32_t pid);
bool process_sleep(uint32_t ticks);
void process_wake_sleepers(uint32_t now);
pcb_t *process_get_by_pid(int32_t pid);
pcb_t *process_get_current(void);
uint32_t process_get_count(void);
void process_print_table(void);

/* IPC: fixed-size uint32 payloads, FIFO delivery, false on failure. */
bool ipc_send(int32_t dest_pid, uint32_t payload);
bool ipc_recv(ipc_msg_t *out, bool blocking);
bool ipc_has_message(int32_t pid);

#endif
