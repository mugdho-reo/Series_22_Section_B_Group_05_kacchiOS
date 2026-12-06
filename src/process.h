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

#endif
