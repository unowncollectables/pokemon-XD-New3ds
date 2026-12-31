/* Coroutines for the game's own GSthread system.
 *
 * GSthread.cpp keeps its scheduler in C++ and leaves five things to the port:
 * make a stack, set a start argument, run a thread until it switches back,
 * switch back, and throw the stack away. Its stacks came from the game heap on
 * the GameCube; that block is still allocated by the game but not used, since
 * its size was chosen for PowerPC code. */
#include "xd_internal.h"

#define STACK_EXTRA 0x2000u
#define MAX_ARGS 16

typedef struct Co {
    struct Co* next;
    void* thread; /* the game's GSthread, used as the key */
    void* sp;
    void* caller; /* stack pointer of whoever called Run */
    struct Co* outer; /* Run inside Run */
    u8* stack;
    void* entry;
    void (*exit)(u32);
    uintptr_t args[MAX_ARGS];
    int running;
} Co;

static Co* s_list;

static Co* find(void* thread) {
    for (Co* c = s_list; c; c = c->next)
        if (c->thread == thread) return c;
    return NULL;
}

static Co* need(void* thread) {
    Co* c = find(thread);
    if (!c) xd_fatal("GSthread %p has no stack", thread);
    return c;
}

static void co_start(void) {
    Co* c = OSGetCurrentThread()->coroutine;
    const uintptr_t* a = c->args;
    /* Extra arguments are harmless in the ARM calling convention. */
    typedef u32 (*Entry)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                         uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
    u32 result = ((Entry)c->entry)(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], a[10], a[11], a[12],
                                   a[13], a[14], a[15]);
    c->exit(result); /* marks the thread finished and switches away for good */
    xd_fatal("A finished GSthread was run again");
}

void PortGSthread_Create(void* thread, void* entry, void (*exitFunc)(u32), u32 stackSize) {
    if (find(thread)) xd_fatal("GSthread %p was created twice", thread);
    Co* c = xd_host_alloc(sizeof *c, 8, XD_MEM_NORMAL);
    if (!c) xd_fatal("Out of memory for a GSthread");
    size_t size = (stackSize + STACK_EXTRA + 63) & ~63u;
    c->stack = xd_stack_new(size);
    c->sp = xd_ctx_make(c->stack, size, co_start);
    c->thread = thread;
    c->entry = entry;
    c->exit = exitFunc;
    c->next = s_list;
    s_list = c;
}

void PortGSthread_SetArg(void* thread, int index, uintptr_t value) {
    if (index < 0 || index >= MAX_ARGS) xd_fatal("GSthread start argument %d is more than %d", index, MAX_ARGS);
    need(thread)->args[index] = value;
}

void PortGSthread_Run(void* thread) {
    OSThread* self = OSGetCurrentThread();
    Co* c = need(thread);
    if (c->running) xd_fatal("GSthread %p is already running", thread);
    c->running = 1;
    c->outer = self->coroutine;
    self->coroutine = c;
    xd_ctx_swap(&c->caller, c->sp);
    self->coroutine = c->outer;
    c->running = 0;
    xd_stack_check(c->stack, "a GSthread");
}

void PortGSthread_SwitchToScheduler(void) {
    Co* c = OSGetCurrentThread()->coroutine;
    if (!c) xd_fatal("GSthreadSwitch outside a GSthread");
    xd_ctx_swap(&c->sp, c->caller);
}

void PortGSthread_Destroy(void* thread) {
    for (Co** p = &s_list; *p; p = &(*p)->next) {
        Co* c = *p;
        if (c->thread != thread) continue;
        if (c->running) xd_fatal("A running GSthread was destroyed");
        *p = c->next;
        xd_stack_free(c->stack);
        xd_host_free(c, XD_MEM_NORMAL);
        return;
    }
}
