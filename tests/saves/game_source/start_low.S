/* 32-bit x86, Linux: no C library. */
.section .note.GNU-stack,"",@progbits
.text
.globl _start, sys3, probe_mark, probe_back
_start:
    andl $-16, %esp
    call probe_main
sys3:
    pushl %ebx
    movl 8(%esp), %eax
    movl 12(%esp), %ebx
    movl 16(%esp), %ecx
    movl 20(%esp), %edx
    int $0x80
    popl %ebx
    ret
probe_mark:
    movl 4(%esp), %eax
    movl %ebx, 0(%eax)
    movl %esi, 4(%eax)
    movl %edi, 8(%eax)
    movl %ebp, 12(%eax)
    movl %esp, 16(%eax)
    movl (%esp), %ecx
    movl %ecx, 20(%eax)
    xorl %eax, %eax
    ret
probe_back:
    movl 4(%esp), %eax
    movl 0(%eax), %ebx
    movl 4(%eax), %esi
    movl 8(%eax), %edi
    movl 12(%eax), %ebp
    movl 16(%eax), %esp
    movl 20(%eax), %ecx
    movl %ecx, (%esp)
    movl $1, %eax
    ret
