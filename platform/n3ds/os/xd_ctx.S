/* Switching between stacks.
 *
 *   void  xd_ctx_swap(void** save, void* load);
 *   void* xd_ctx_make(void* stack, size_t size, void (*entry)(void));
 *   void  xd_ctx_call(void* top, void (*work)(void));   work on another stack, then back
 *
 * A switched-out stack holds, from its saved stack pointer upwards, exactly
 * what the restore half pops. xd_ctx_make writes the same shape by hand.
 *
 * ARM (3DS): fpscr, padding, d8-d15, r4-r11, return address = 108 bytes, plus
 * the pad word that keeps sp a multiple of 8. */

#if defined(__arm__)
    .syntax unified
    .arch armv6k
    .fpu vfpv2
    .arm
    .text
    .balign 4
    .global xd_ctx_swap
    .type xd_ctx_swap, %function
xd_ctx_swap:
    push {r3, r4-r11, lr}       /* 40 bytes, r3 only keeps the alignment */
    vpush {d8-d15}              /* 64 bytes */
    vmrs r2, fpscr
    push {r2, r3}               /* 8 bytes */
    str sp, [r0]
    mov sp, r1
    pop {r2, r3}
    vmsr fpscr, r2
    vpop {d8-d15}
    pop {r3, r4-r11, pc}
    .size xd_ctx_swap, .-xd_ctx_swap

    .global xd_ctx_make
    .type xd_ctx_make, %function
xd_ctx_make:
    add r3, r0, r1
    bic r3, r3, #7              /* top of the stack */
    sub r0, r3, #112
    mov r12, #0
    mov r1, #112
1:  subs r1, r1, #4
    str r12, [r0, r1]
    bne 1b
    vmrs r12, fpscr             /* new code starts with the creator's float mode */
    str r12, [r0]
    str r2, [r0, #108]          /* popped into pc */
    bx lr
    .size xd_ctx_make, .-xd_ctx_make

    .global xd_ctx_call
    .type xd_ctx_call, %function
xd_ctx_call:
    push {r4, lr}
    mov r4, sp
    bic sp, r0, #7
    blx r1
    mov sp, r4
    pop {r4, pc}
    .size xd_ctx_call, .-xd_ctx_call

#elif defined(__i386__)
    .text
    .globl xd_ctx_swap
xd_ctx_swap:
    movl 4(%esp), %eax
    movl 8(%esp), %edx
    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    movl %esp, (%eax)
    movl %edx, %esp
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret
    .globl xd_ctx_make
xd_ctx_make:
    movl 4(%esp), %eax
    addl 8(%esp), %eax
    andl $-16, %eax
    movl 12(%esp), %edx
    movl $0, -4(%eax)
    movl %edx, -8(%eax)         /* entry sees sp = 16n - 4, as after a call */
    movl $0, -12(%eax)
    movl $0, -16(%eax)
    movl $0, -20(%eax)
    movl $0, -24(%eax)
    subl $24, %eax
    ret
    .globl xd_ctx_call
xd_ctx_call:
    movl 4(%esp), %eax
    movl 8(%esp), %edx
    pushl %ebx
    movl %esp, %ebx
    andl $-16, %eax
    movl %eax, %esp
    call *%edx
    movl %ebx, %esp
    popl %ebx
    ret

#elif defined(__x86_64__)
    .text
    .globl xd_ctx_swap
xd_ctx_swap:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, (%rdi)
    movq %rsi, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
    .globl xd_ctx_make
xd_ctx_make:
    leaq (%rdi,%rsi), %rax
    andq $-16, %rax
    movq $0, -8(%rax)
    movq %rdx, -16(%rax)
    movq $0, -24(%rax)
    movq $0, -32(%rax)
    movq $0, -40(%rax)
    movq $0, -48(%rax)
    movq $0, -56(%rax)
    movq $0, -64(%rax)
    subq $64, %rax
    ret
    .globl xd_ctx_call
xd_ctx_call:
    pushq %rbx
    movq %rsp, %rbx
    andq $-16, %rdi
    movq %rdi, %rsp
    call *%rsi
    movq %rbx, %rsp
    popq %rbx
    ret
#else
#error "xd_ctx.S: no stack switch written for this processor"
#endif

#if defined(__linux__) && defined(__ELF__)
    .section .note.GNU-stack,"",%progbits
#endif
