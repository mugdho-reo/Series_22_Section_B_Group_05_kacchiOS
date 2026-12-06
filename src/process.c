#include "process.h"
#include "string.h"

static pcb_t process_table[MAX_PROCESSES];
static pcb_t *current_process;
static uint32_t next_pid;

/* Call once at boot, before starting the scheduler. */
void process_init(void) {
    memset(process_table, 0, sizeof(process_table));
    next_pid = 1U;
    current_process = &process_table[0];
    current_process->used = true;
    current_process->pid = 0;
    current_process->state = CURRENT;
    current_process->priority = PROCESS_MAX_PRIORITY;
    strncpy(current_process->name, "Null", PROCESS_NAME_SIZE - 1U);
}
