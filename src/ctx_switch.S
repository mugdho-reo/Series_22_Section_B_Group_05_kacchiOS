/* ctx_switch.S - Low-level x86 context switch between process kernel stacks */
.section .text

/*
 * void ctx_switch(uint32_t **old_esp, uint32_t *new_esp);
 *
 * Saves callee-saved registers and EFLAGS onto the current stack,
 * stores the resulting stack pointer into *old_esp, switches ESP
 * to new_esp, and restores EFLAGS and callee-saved registers before
 * returning into the target process.
 */
.global ctx_switch
ctx_switch:
    movl 4(%esp), %eax      /* eax = &prev->esp */
    movl 8(%esp), %edx      /* edx = next->esp */

    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    pushfl

    movl %esp, (%eax)       /* *old_esp = current ESP */
    movl %edx, %esp         /* switch to new stack */

    popfl
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp

    ret
