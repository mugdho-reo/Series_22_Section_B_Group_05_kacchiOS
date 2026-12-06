/* interrupts.c - IDT, 8259 PIC remapping, and PIT (IRQ0) setup */
#include "interrupts.h"
#include "gdt.h"
#include "io.h"
#include "serial.h"
#include "scheduler.h"

#define PIC1_CMD  0x20
#define PIC1_DATA 0x21
#define PIC2_CMD  0xA0
#define PIC2_DATA 0xA1
#define PIC_EOI   0x20

#define PIT_CH0   0x40
#define PIT_CMD   0x43

struct idt_entry {
    uint16_t base_low;
    uint16_t selector;
    uint8_t  zero;
    uint8_t  flags;
    uint16_t base_high;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

static struct idt_entry idt_entries[256];
static struct idt_ptr   idt_descriptor;
static uint32_t         g_tick_hz = DEFAULT_TICK_HZ;

/* Implemented in isr.S */
extern void idt_flush(uint32_t idt_ptr_addr);
extern void irq0_stub(void);
extern void irq_master_spurious(void);
extern void irq_slave_spurious(void);
extern void* isr_stub_table[32];

static void idt_set_gate(uint8_t num, uint32_t base, uint16_t sel, uint8_t flags) {
    idt_entries[num].base_low  = (uint16_t)(base & 0xFFFF);
    idt_entries[num].base_high = (uint16_t)((base >> 16) & 0xFFFF);
    idt_entries[num].selector  = sel;
    idt_entries[num].zero      = 0;
    idt_entries[num].flags     = flags;
}

static void pic_remap(void) {
    /* Start initialization sequence in cascade mode */
    outb(PIC1_CMD, 0x11);
    outb(PIC2_CMD, 0x11);

    /* Remap IRQs: master -> 32..39, slave -> 40..47 */
    outb(PIC1_DATA, 0x20);
    outb(PIC2_DATA, 0x28);

    /* Tell master PIC about slave at IRQ2, and slave its cascade identity */
    outb(PIC1_DATA, 0x04);
    outb(PIC2_DATA, 0x02);

    /* 8086/88 mode */
    outb(PIC1_DATA, 0x01);
    outb(PIC2_DATA, 0x01);

    /* Unmask only IRQ0 (PIT timer); mask all other IRQs */
    outb(PIC1_DATA, 0xFE);
    outb(PIC2_DATA, 0xFF);
}

void pit_set_frequency(uint32_t tick_hz) {
    uint32_t divisor;

    if (tick_hz < 19U) {
        tick_hz = 19U;   /* Minimum 16-bit PIT divisor (~18.2 Hz) */
    }
    if (tick_hz > 1000U) {
        tick_hz = 1000U;
    }

    g_tick_hz = tick_hz;
    divisor = PIT_BASE_FREQ_HZ / tick_hz;

    outb(PIT_CMD, 0x36); /* Channel 0, lobyte/hibyte, mode 3 square wave */
    outb(PIT_CH0, (uint8_t)(divisor & 0xFF));
    outb(PIT_CH0, (uint8_t)((divisor >> 8) & 0xFF));
}

uint32_t pit_get_frequency(void) {
    return g_tick_hz;
}

void pit_irq_handler(void) {
    /* Send EOI before scheduler_tick() so context switches do not stall PIC */
    outb(PIC1_CMD, PIC_EOI);
    scheduler_tick();
}

void cpu_exception_handler(uint32_t vector, uint32_t err_code, uint32_t eip) {
    (void)err_code;
    interrupts_disable();
    serial_puts("\n[KERNEL PANIC] CPU Exception #");
    serial_put_dec(vector);
    serial_puts(" at EIP=");
    serial_put_hex(eip);
    serial_puts(" - halting.\n");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}

void interrupts_init(uint32_t tick_hz) {
    int i;

    idt_descriptor.limit = (uint16_t)(sizeof(idt_entries) - 1);
    idt_descriptor.base  = (uint32_t)&idt_entries;

    for (i = 0; i < 256; i++) {
        idt_set_gate((uint8_t)i, 0, 0, 0);
    }

    for (i = 0; i < 32; i++) {
        idt_set_gate((uint8_t)i, (uint32_t)isr_stub_table[i],
                     GDT_KERNEL_CODE_SEL, 0x8E);
    }

    pic_remap();

    idt_set_gate(32, (uint32_t)irq0_stub, GDT_KERNEL_CODE_SEL, 0x8E);
    for (i = 33; i < 40; i++) {
        idt_set_gate((uint8_t)i, (uint32_t)irq_master_spurious,
                     GDT_KERNEL_CODE_SEL, 0x8E);
    }
    for (i = 40; i < 48; i++) {
        idt_set_gate((uint8_t)i, (uint32_t)irq_slave_spurious,
                     GDT_KERNEL_CODE_SEL, 0x8E);
    }

    idt_flush((uint32_t)&idt_descriptor);
    pit_set_frequency(tick_hz);
}
