/* kernel.c - Main kernel, OS initialization, and interactive demo shell */
#include "types.h"
#include "gdt.h"
#include "interrupts.h"
#include "serial.h"
#include "string.h"
#include "memory.h"
#include "process.h"
#include "scheduler.h"

#define MAX_INPUT 128

static volatile int32_t ipc_receiver_pid = PROCESS_INVALID_PID;

/* =========================================================================
 * Demo Processes for Testing Memory, Scheduling, Aging, and IPC
 * ========================================================================= */

static void demo_worker_proc(void) {
    interrupts_enable();
    pcb_t* cur = process_get_current();
    int32_t pid = cur ? cur->pid : -1;

    void* buf = process_alloc_heap(pid, 256);
    if (buf != NULL) {
        memset(buf, 0xAA, 256);
    }

    for (int i = 1; i <= 3; i++) {
        serial_puts("[");
        serial_puts(cur ? cur->name : "worker");
        serial_puts(" PID=");
        serial_put_int(pid);
        serial_puts("] step ");
        serial_put_int(i);
        serial_puts("/3\n");
        process_sleep(25);
    }

    serial_puts("[");
    serial_puts(cur ? cur->name : "worker");
    serial_puts(" PID=");
    serial_put_int(pid);
    serial_puts("] finished and exiting.\n");
}

static void ipc_receiver_proc(void) {
    interrupts_enable();
    ipc_msg_t msg;
    serial_puts("[ipc_recv] Waiting (BLOCKED) for IPC message...\n");
    if (ipc_recv(&msg, true)) {
        serial_puts("[ipc_recv] Received payload ");
        serial_put_hex(msg.payload);
        serial_puts(" from PID ");
        serial_put_int(msg.sender_pid);
        serial_puts("\n");
    } else {
        serial_puts("[ipc_recv] Failed to receive message.\n");
    }
}

static void ipc_sender_proc(void) {
    interrupts_enable();
    process_sleep(15);
    if (ipc_receiver_pid != PROCESS_INVALID_PID) {
        serial_puts("[ipc_send] Sending 0xCAFE1234 to PID ");
        serial_put_int(ipc_receiver_pid);
        serial_puts("...\n");
        ipc_send(ipc_receiver_pid, 0xCAFE1234U);
    }
}

static void aging_high_proc(void) {
    interrupts_enable();
    uint32_t start = scheduler_get_ticks();
    while (scheduler_get_ticks() - start < 40) {
        /* Busy-wait briefly so lower-priority READY process ages */
        __asm__ volatile ("nop");
    }
    serial_puts("[aging_high] Completed.\n");
}

static void aging_low_proc(void) {
    interrupts_enable();
    pcb_t* cur = process_get_current();
    scheduler_proc_info_t info;
    serial_puts("[aging_low PID=");
    serial_put_int(cur ? cur->pid : -1);
    serial_puts("] Ran!");
    if (cur && scheduler_get_proc_info(cur->pid, &info)) {
        serial_puts(" age_boosts=");
        serial_put_dec(info.age_boosts);
    }
    serial_puts("\n");
}

/* =========================================================================
 * Shell Command Handlers
 * ========================================================================= */

static void cmd_help(void) {
    serial_puts("\nAvailable commands:\n");
    serial_puts("  help            - Show this help message\n");
    serial_puts("  mem             - Show heap & stack memory statistics\n");
    serial_puts("  memtest         - Test heap alloc/free/coalesce & stack pool\n");
    serial_puts("  ps              - Show process table\n");
    serial_puts("  spawn <name> <p>- Spawn worker process (prio 0=high..30=low)\n");
    serial_puts("  kill <pid>      - Terminate a process by PID\n");
    serial_puts("  sched           - Show scheduler statistics\n");
    serial_puts("  quantum <ticks> - Set scheduler time quantum (1-100)\n");
    serial_puts("  aging <on|off>  - Enable or disable priority aging\n");
    serial_puts("  agingtest       - Run aging starvation-prevention demo\n");
    serial_puts("  ipctest         - Run blocking IPC sender/receiver demo\n");
    serial_puts("  clear           - Clear screen\n\n");
}

static void cmd_memtest(void) {
    serial_puts("\nRunning Memory Manager test...\n");
    void* a = kmalloc(1024);
    void* b = kmalloc(2048);
    void* c = kmalloc(512);
    void* st = kstack_alloc();

    serial_puts("Allocated A(1024)@"); serial_put_hex((uint32_t)a);
    serial_puts(" B(2048)@"); serial_put_hex((uint32_t)b);
    serial_puts(" C(512)@"); serial_put_hex((uint32_t)c);
    serial_puts(" Stack@"); serial_put_hex((uint32_t)st);
    serial_puts("\n");
    mem_print_stats();

    serial_puts("Freeing A, B (testing coalescing), C, and Stack...\n");
    kfree(a);
    kfree(b);
    kfree(c);
    kstack_free(st);
    mem_print_stats();
}

static void handle_command(char* cmd) {
    if (strcmp(cmd, "help") == 0) {
        cmd_help();
    } else if (strcmp(cmd, "mem") == 0) {
        mem_print_stats();
    } else if (strcmp(cmd, "memtest") == 0) {
        cmd_memtest();
    } else if (strcmp(cmd, "ps") == 0) {
        process_reap_terminated();
        process_print_table();
    } else if (strcmp(cmd, "sched") == 0) {
        scheduler_print_stats();
    } else if (strncmp(cmd, "spawn ", 6) == 0) {
        char* arg = cmd + 6;
        char name[PROCESS_NAME_SIZE];
        uint32_t i = 0;
        while (*arg && *arg != ' ' && i < PROCESS_NAME_SIZE - 1) {
            name[i++] = *arg++;
        }
        name[i] = '\0';
        uint32_t prio = 5U;
        if (*arg == ' ') {
            int32_t val = atoi(arg + 1);
            if (val >= 0 && val <= (int32_t)PROCESS_MAX_PRIORITY) {
                prio = (uint32_t)val;
            }
        }
        int32_t pid = process_create(name[0] ? name : "worker", demo_worker_proc, prio);
        if (pid != PROCESS_INVALID_PID) {
            serial_puts("Spawned process PID=");
            serial_put_int(pid);
            serial_puts("\n");
        } else {
            serial_puts("Failed to spawn process.\n");
        }
    } else if (strncmp(cmd, "kill ", 5) == 0) {
        int32_t pid = atoi(cmd + 5);
        if (process_terminate(pid)) {
            serial_puts("Terminated PID=");
            serial_put_int(pid);
            serial_puts("\n");
        } else {
            serial_puts("Cannot terminate PID=");
            serial_put_int(pid);
            serial_puts("\n");
        }
    } else if (strncmp(cmd, "quantum ", 8) == 0) {
        int32_t q = atoi(cmd + 8);
        if (q >= (int32_t)MIN_TIME_QUANTUM && q <= (int32_t)MAX_TIME_QUANTUM) {
            scheduler_set_quantum((uint32_t)q);
            serial_puts("Time quantum set to ");
            serial_put_int(q);
            serial_puts(" ticks.\n");
        } else {
            serial_puts("Quantum must be between 1 and 100.\n");
        }
    } else if (strcmp(cmd, "aging on") == 0) {
        scheduler_set_aging_enabled(true);
        serial_puts("Aging enabled.\n");
    } else if (strcmp(cmd, "aging off") == 0) {
        scheduler_set_aging_enabled(false);
        serial_puts("Aging disabled.\n");
    } else if (strcmp(cmd, "agingtest") == 0) {
        process_create("aging_high", aging_high_proc, 1U);
        process_create("aging_low", aging_low_proc, 12U);
    } else if (strcmp(cmd, "ipctest") == 0) {
        ipc_receiver_pid = process_create("ipc_recv", ipc_receiver_proc, 3U);
        process_create("ipc_send", ipc_sender_proc, 4U);
    } else if (strcmp(cmd, "clear") == 0) {
        serial_puts("\033[2J\033[H");
    } else if (cmd[0] != '\0') {
        serial_puts("Unknown command: ");
        serial_puts(cmd);
        serial_puts(" (type 'help')\n");
    }
}

static void shell_process(void) {
    char input[MAX_INPUT];
    int pos = 0;

    interrupts_enable();

    serial_puts("\n========================================\n");
    serial_puts("    kacchiOS - Multi-Tasking Kernel\n");
    serial_puts("========================================\n");
    serial_puts("Type 'help' for available commands.\n\n");

    while (1) {
        serial_puts("kacchiOS> ");
        pos = 0;

        while (1) {
            char c = serial_getc();
            if (c == '\r' || c == '\n') {
                input[pos] = '\0';
                serial_puts("\n");
                break;
            } else if ((c == '\b' || c == 0x7F) && pos > 0) {
                pos--;
                serial_puts("\b \b");
            } else if (c >= 32 && c < 127 && pos < MAX_INPUT - 1) {
                input[pos++] = c;
                serial_putc(c);
            }
        }

        handle_command(input);
    }
}

void kmain(void) {
    gdt_init();
    serial_init();
    mem_init();
    process_init();
    scheduler_init(DEFAULT_TIME_QUANTUM);
    interrupts_init(DEFAULT_TICK_HZ);
    scheduler_start();

    process_create("shell", shell_process, 5U);
    interrupts_enable();

    /* Null/Idle Process loop (PID 0) */
    for (;;) {
        process_reap_terminated();
        __asm__ volatile ("hlt");
    }
}
