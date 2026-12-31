/* 32-bit PowerPC, run by ppc_run.c; its system calls are Linux's. */
.section .note.GNU-stack,"",@progbits
.text
.globl _start, sys3, probe_mark, probe_back
_start:
    bl probe_main
sys3:
    mr 0, 3
    mr 3, 4
    mr 4, 5
    mr 5, 6
    sc
    blr
probe_mark:
    stmw 13, 0(3)
    stw 1, 76(3)
    stw 2, 80(3)
    mflr 0
    stw 0, 84(3)
    mfcr 0
    stw 0, 88(3)
    li 3, 0
    blr
probe_back:
    lmw 13, 0(3)
    lwz 1, 76(3)
    lwz 2, 80(3)
    lwz 0, 84(3)
    mtlr 0
    lwz 0, 88(3)
    mtcrf 255, 0
    li 3, 1
    blr
