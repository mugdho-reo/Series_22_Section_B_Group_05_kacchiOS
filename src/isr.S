/* isr.S - GDT/IDT reload stubs, CPU exception stubs, and IRQ0 timer stub */
.section .text

.global gdt_flush
gdt_flush:
    movl 4(%esp), %eax
    lgdt (%eax)
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    ljmp $0x08, $.gdt_done
.gdt_done:
    ret

.global idt_flush
idt_flush:
    movl 4(%esp), %eax
    lidt (%eax)
    ret

.extern pit_irq_handler
.global irq0_stub
irq0_stub:
    pushal
    cld
    call pit_irq_handler
    popal
    iret

.global irq_master_spurious
irq_master_spurious:
    pushl %eax
    movb $0x20, %al
    outb %al, $0x20
    popl %eax
    iret

.global irq_slave_spurious
irq_slave_spurious:
    pushl %eax
    movb $0x20, %al
    outb %al, $0xA0
    outb %al, $0x20
    popl %eax
    iret

.extern cpu_exception_handler

.macro ISR_NOERR num
isr_\num:
    cli
    pushl $0
    pushl $\num
    jmp isr_common
.endm

.macro ISR_ERR num
isr_\num:
    cli
    pushl $\num
    jmp isr_common
.endm

isr_common:
    /* Stack on entry: [vector, err_code, eip, cs, eflags] */
    movl 8(%esp), %eax      /* eip */
    movl 4(%esp), %ecx      /* err_code */
    movl 0(%esp), %edx      /* vector */
    pushl %eax
    pushl %ecx
    pushl %edx
    cld
    call cpu_exception_handler
.halt_exc:
    hlt
    jmp .halt_exc

ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_NOERR 21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_NOERR 29
ISR_ERR   30
ISR_NOERR 31

.section .rodata
.global isr_stub_table
isr_stub_table:
    .long isr_0,  isr_1,  isr_2,  isr_3,  isr_4,  isr_5,  isr_6,  isr_7
    .long isr_8,  isr_9,  isr_10, isr_11, isr_12, isr_13, isr_14, isr_15
    .long isr_16, isr_17, isr_18, isr_19, isr_20, isr_21, isr_22, isr_23
    .long isr_24, isr_25, isr_26, isr_27, isr_28, isr_29, isr_30, isr_31
