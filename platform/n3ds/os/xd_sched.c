/* The game's CPU: interrupts and threads.
 *
 * The GameCube has one processor. Its OS runs the ready thread with the best
 * priority until that thread waits, yields, or an interrupt wakes a better one;
 * equal threads are never time-sliced. This file keeps those rules with stack
 * switches inside a single kernel thread. The one difference: an interrupt can
 * only arrive at a call into this layer, not between any two instructions. A
 * loop that waits on a plain variable without calling anything would hang, so
 * calls that the game polls all go through xd_irq_poll. */
#include "xd_internal.h"
#include <string.h>

#define STACK_EXTRA 0x2000u /* on top of the size the game asked for */
#define STACK_GUARD 64u
#define GUARD_WORD 0x5AFE57ACu

volatile uint32_t xd_irq_flag;

static OSThread s_main;
static OSThread s_idle;
static OSIdleFunction s_idle_func;
static OSThread* s_current = &s_main;
static OSThread* s_all;
static OSThread* s_dead; /* finished, stack still to be freed */
static OSThreadQueue s_ready[32];
static u32 s_ready_bits; /* bit 31-p set: priority p has a ready thread */
static int s_ints = 1;
static int s_irq_depth;
static int s_no_sched;
static int s_want_switch;

/* ---- stacks ------------------------------------------------------------ */

void* xd_stack_new(size_t size) {
    size = (size + 63) & ~(size_t)63;
    u8* s = xd_host_alloc(size, 64, XD_MEM_NORMAL);
    if (!s) xd_fatal("Out of memory for a thread stack of %u bytes", (unsigned)size);
    for (u32 i = 0; i < STACK_GUARD / 4; i++) ((u32*)s)[i] = GUARD_WORD;
    return s;
}

void xd_stack_free(void* stack) { xd_host_free(stack, XD_MEM_NORMAL); }

void xd_stack_check(const void* stack, const char* what) {
    for (u32 i = 0; i < STACK_GUARD / 4; i++)
        if (((const u32*)stack)[i] != GUARD_WORD) xd_fatal("Stack overflow in %s", what);
}

/* ---- queues ------------------------------------------------------------ */

/* Waiting queues are ordered by priority, first come first served inside one. */
static void queue_add(OSThreadQueue* q, OSThread* t) {
    OSThread* after = q->tail;
    while (after && after->priority > t->priority) after = after->prev;
    t->queue = q;
    t->prev = after;
    t->next = after ? after->next : q->head;
    if (t->next) t->next->prev = t; else q->tail = t;
    if (after) after->next = t; else q->head = t;
}

static void queue_remove(OSThread* t) {
    OSThreadQueue* q = t->queue;
    if (!q) return;
    if (t->prev) t->prev->next = t->next; else q->head = t->next;
    if (t->next) t->next->prev = t->prev; else q->tail = t->prev;
    t->queue = NULL;
    t->next = t->prev = NULL;
}

static void make_ready(OSThread* t) {
    t->state = OS_THREAD_STATE_READY;
    if (t->suspend > 0) return;
    queue_add(&s_ready[t->priority], t);
    s_ready_bits |= 0x80000000u >> t->priority;
    s_want_switch = 1;
}

static void unready(OSThread* t) {
    OSThreadQueue* q = t->queue;
    if (!q) return;
    queue_remove(t);
    if (!q->head) s_ready_bits &= ~(0x80000000u >> t->priority);
}

static OSThread* best_ready(void) { return s_ready_bits ? s_ready[__builtin_clz(s_ready_bits)].head : NULL; }

/* ---- switching --------------------------------------------------------- */

static void reap(void) {
    while (s_dead) {
        OSThread* t = s_dead;
        s_dead = t->next;
        t->next = NULL;
        xd_stack_free(t->stack);
        t->stack = NULL;
        if (t->attr & OS_THREAD_ATTR_DETACH) t->state = 0;
    }
}

static void switch_to(OSThread* t) {
    OSThread* from = s_current;
    unready(t);
    t->state = OS_THREAD_STATE_RUNNING;
    if (t == from) return;
    if (from->stack) xd_stack_check(from->stack, "a game thread");
    from->ints = s_ints;
    s_current = t;
    xd_ctx_swap(&from->sp, t->sp);
    /* back on `from`, possibly much later */
    s_ints = from->ints;
    reap();
}

/* Pick who runs next. yield: let an equal thread go first. */
static void reschedule(int yield) {
    if (s_irq_depth || s_no_sched > 0) {
        s_want_switch = 1;
        return;
    }
    s_want_switch = 0;
    OSThread* self = s_current;
    OSThread* best = best_ready();
    if (self->state == OS_THREAD_STATE_RUNNING) {
        if (!best || best->priority > self->priority || (!yield && best->priority == self->priority)) return;
        /* To the end of its line, as on the console, even when it did not yield. */
        make_ready(self);
        s_want_switch = 0;
        best = best_ready();
    } else {
        /* This thread waits. With nobody else ready, stand by for an interrupt.
         * s_no_sched keeps the poll from switching threads behind our back. */
        while (!best) {
            int ints = s_ints;
            s_ints = 1;
            s_no_sched++;
            xd_sleep_until_event();
            xd_irq_poll();
            s_no_sched--;
            s_ints = ints;
            best = best_ready();
        }
        s_want_switch = 0;
    }
    switch_to(best);
}

/* ---- interrupts -------------------------------------------------------- */

static xd_irq *s_post_head, *s_post_tail;

void xd_irq_post(xd_irq* irq) {
    xd_host_lock();
    if (!irq->queued) {
        irq->queued = 1;
        irq->next = NULL;
        if (s_post_tail) s_post_tail->next = irq; else s_post_head = irq;
        s_post_tail = irq;
    }
    xd_irq_flag = 1;
    xd_host_unlock();
    xd_host_wake();
}

/* Everything posted up to now, in order. */
static xd_irq* take_posted(void) {
    xd_host_lock();
    xd_irq* list = s_post_head;
    s_post_head = s_post_tail = NULL;
    xd_host_unlock();
    return list;
}

static xd_irq* next_posted(xd_irq* irq) {
    xd_host_lock();
    xd_irq* next = irq->next;
    irq->next = NULL;
    irq->queued = 0; /* from here on it can be posted again */
    xd_host_unlock();
    return next;
}

/* Interrupts have a stack of their own. They arrive on whichever thread is
 * running, some of the game's threads have 12 KB, and one of these handlers is
 * the whole renderer. 0x5AFE57AC fills what was never used. */
#ifdef __SANITIZE_ADDRESS__ /* the PC tests' memory checks need far more */
#define IRQ_STACK 0x80000u
#else
#define IRQ_STACK 0x10000u
#endif
static u32 s_irq_stack[IRQ_STACK / 4] __attribute__((aligned(64)));

uint32_t xd_irq_stack_used(uint32_t* size) {
    u32 free_words = 0;
    while (free_words < IRQ_STACK / 4 && s_irq_stack[free_words] == GUARD_WORD) free_words++;
    if (size) *size = IRQ_STACK;
    return IRQ_STACK - free_words * 4;
}

static void enter_irq(void) { s_irq_depth++, s_ints = 0; }
static void leave_irq(void) { s_irq_depth--, s_ints = 1; }

static int64_t next_due(void) {
    int64_t a = xd_alarm_due(), p = xd_pad_due();
    return p < a ? p : a;
}

#define MAX_CATCH_UP 8

static void irq_round(void) {
    int refreshes = 0;
    do {
        if (xd_pad_due() <= xd_host_ticks()) xd_pad_run(xd_host_ticks());
    } while (++refreshes <= MAX_CATCH_UP && xd_vi_run());
    if (refreshes > MAX_CATCH_UP) xd_irq_flag = 1;
    for (xd_irq *irq = take_posted(), *next; irq; irq = next) {
        next = next_posted(irq);
        irq->run(irq);
    }
    if (xd_alarm_due() != INT64_MAX) xd_alarm_run(xd_host_ticks());
}

/* One round of whatever is waiting. Work that arrives meanwhile leaves the flag
 * set for the next call: a chain of quick disc reads, each started by the last
 * one's callback, must not keep the game from running. */
void xd_irq_poll(void) {
    if (!s_ints) return;
    if (!xd_irq_flag && !s_want_switch) {
        int64_t due = next_due();
        if (due == INT64_MAX || xd_host_ticks() < due) return;
    }
    /* Clear first: whatever is posted from here on sets it again. */
    __atomic_exchange_n(&xd_irq_flag, 0, __ATOMIC_ACQ_REL);
    enter_irq();
    if (s_irq_depth > 1) irq_round(); /* a handler let more in: already on that stack */
    else {
        xd_ctx_call(s_irq_stack + IRQ_STACK / 4, irq_round);
        xd_stack_check(s_irq_stack, "an interrupt handler");
    }
    leave_irq();
    if (s_want_switch && !s_irq_depth) reschedule(0);
}

int xd_in_irq(void) { return s_irq_depth != 0; }

int (*xd_chip_busy)(void);
void (*xd_chip_asked)(xd_chip_work*);
static void nap_until(int64_t time) {
    const int was = xd_time_in(xd_chip_busy && xd_chip_busy() ? XD_TIME_CHIP : XD_TIME_FREE);
    xd_host_wait(time);
    xd_time_in(was);
}

void xd_sleep_until_event(void) {
    if (xd_irq_flag) return;
    nap_until(next_due());
}

BOOL OSDisableInterrupts(void) {
    int was = s_ints;
    s_ints = 0;
    return was;
}

BOOL OSEnableInterrupts(void) {
    int was = s_ints;
    s_ints = 1;
    xd_irq_poll();
    return was;
}

/* The idle thread is an endless loop that ends each round here with nothing
 * left to do. Sleeping when no event is waiting keeps it from burning the CPU;
 * the price is that background jobs, which XD never creates, would advance by
 * one such round per event. */
BOOL OSRestoreInterrupts(BOOL level) {
    int was = s_ints;
    s_ints = level != 0;
    if (level) {
        if (s_current == &s_idle && !s_irq_depth) xd_sleep_until_event();
        xd_irq_poll();
    }
    return was;
}

/* ---- threads ----------------------------------------------------------- */

static void list_thread(OSThread* t) {
    t->allPrev = NULL;
    t->allNext = s_all;
    if (s_all) s_all->allPrev = t;
    s_all = t;
}

static void unlist_thread(OSThread* t) {
    if (t->allPrev) t->allPrev->allNext = t->allNext; else s_all = t->allNext;
    if (t->allNext) t->allNext->allPrev = t->allPrev;
}

static void thread_start(void) {
    /* First arrival on this stack: finish what switch_to does after a swap. */
    s_ints = s_current->ints;
    reap();
    xd_irq_poll();
    OSExitThread(s_current->func(s_current->arg));
}

BOOL OSCreateThread(OSThread* t, void* (*func)(void*), void* param, void* stack, u32 stackSize, OSPriority priority,
                    u16 attr) {
    (void)stack; /* the caller's block is too small for ARM code plus the C library */
    if (priority < OS_PRIORITY_MIN || priority > OS_PRIORITY_MAX) return FALSE;
    int level = OSDisableInterrupts();
    reap();
    memset(t, 0, sizeof *t);
    t->stackSize = stackSize + STACK_EXTRA;
    t->stack = xd_stack_new(t->stackSize);
    t->sp = xd_ctx_make(t->stack, t->stackSize & ~63u, thread_start);
    t->state = OS_THREAD_STATE_READY;
    t->attr = attr & OS_THREAD_ATTR_DETACH;
    t->suspend = 1;
    t->priority = t->base = priority;
    t->ints = 1;
    t->func = func;
    t->arg = param;
    list_thread(t);
    OSRestoreInterrupts(level);
    return TRUE;
}

static void finish(OSThread* t, void* result) {
    if (t->coroutine) xd_fatal("A thread ended while a GSthread was still running on it");
    s_no_sched++; /* the thread must be off every list before anyone else runs */
    t->result = result;
    t->state = OS_THREAD_STATE_MORIBUND;
    unlist_thread(t);
    while (t->held) {
        OSMutex* m = t->held;
        t->held = m->nextHeld;
        m->thread = NULL;
        m->count = 0;
        OSWakeupThread(&m->queue);
    }
    OSWakeupThread(&t->joiners);
    if (t->stack) {
        t->next = s_dead;
        s_dead = t;
    }
    s_no_sched--;
}

void OSExitThread(void* val) {
    if (s_current == &s_main) xd_fatal("The game's main thread ended");
    if (s_irq_depth) xd_fatal("OSExitThread inside an interrupt");
    OSDisableInterrupts();
    finish(s_current, val);
    reschedule(0);
    xd_fatal("A finished thread was resumed");
}

void OSCancelThread(OSThread* t) {
    if (t == s_current) OSExitThread((void*)-1);
    int level = OSDisableInterrupts();
    if (t->state == OS_THREAD_STATE_READY) unready(t);
    else if (t->state == OS_THREAD_STATE_WAITING) queue_remove(t);
    else {
        OSRestoreInterrupts(level);
        return;
    }
    finish(t, (void*)-1);
    reap();
    OSRestoreInterrupts(level);
}

void OSDetachThread(OSThread* t) {
    int level = OSDisableInterrupts();
    t->attr |= OS_THREAD_ATTR_DETACH;
    if (t->state == OS_THREAD_STATE_MORIBUND) t->state = 0;
    OSWakeupThread(&t->joiners);
    OSRestoreInterrupts(level);
}

BOOL OSJoinThread(OSThread* t, void** val) {
    int level = OSDisableInterrupts();
    BOOL ok = FALSE;
    if (!(t->attr & OS_THREAD_ATTR_DETACH)) {
        while (t->state != 0 && t->state != OS_THREAD_STATE_MORIBUND) OSSleepThread(&t->joiners);
        if (t->state == OS_THREAD_STATE_MORIBUND && !(t->attr & OS_THREAD_ATTR_DETACH)) {
            if (val) *val = t->result;
            t->state = 0;
            ok = TRUE;
        }
    }
    OSRestoreInterrupts(level);
    return ok;
}

s32 OSResumeThread(OSThread* t) {
    int level = OSDisableInterrupts();
    s32 was = t->suspend;
    if (was > 0 && --t->suspend == 0 && t->state == OS_THREAD_STATE_READY) {
        make_ready(t);
        reschedule(0);
    }
    OSRestoreInterrupts(level);
    return was;
}

s32 OSSuspendThread(OSThread* t) {
    int level = OSDisableInterrupts();
    s32 was = t->suspend++;
    if (was == 0) {
        if (t->state == OS_THREAD_STATE_RUNNING) {
            if (s_irq_depth) xd_fatal("OSSuspendThread on the running thread inside an interrupt");
            t->state = OS_THREAD_STATE_READY; /* but on no queue until resumed */
            reschedule(0);
        } else if (t->state == OS_THREAD_STATE_READY) {
            unready(t);
        }
    }
    OSRestoreInterrupts(level);
    return was;
}

/* The renderer waits for the screen or the GPU by yielding in a loop. With no
 * other thread to run, give the core back for up to half a millisecond. An
 * event ends the nap early; the limit is for conditions nobody posts. */
#define YIELD_NAP (XD_TICKS_PER_SEC / 2000)

void OSYieldThread(void) {
    int level = OSDisableInterrupts();
    s_ints = 1;
    xd_irq_poll();
    s_ints = 0;
    if (!s_irq_depth && s_no_sched == 0) {
        OSThread* best = best_ready();
        if (best && best->priority <= s_current->priority) reschedule(1);
        else if (!xd_irq_flag) {
            int64_t due = next_due(), nap = xd_host_ticks() + YIELD_NAP;
            nap_until(due < nap ? due : nap);
        }
    }
    OSRestoreInterrupts(level);
}

OSThread* OSGetCurrentThread(void) { return s_current; }
BOOL OSIsThreadTerminated(OSThread* t) { return t->state == 0 || t->state == OS_THREAD_STATE_MORIBUND; }
BOOL OSIsThreadSuspended(OSThread* t) { return t->suspend > 0; }
s32 OSGetThreadPriority(OSThread* t) { return t->base; }

s32 OSDisableScheduler(void) { return s_no_sched++; }
s32 OSEnableScheduler(void) {
    s32 was = s_no_sched--;
    if (s_no_sched == 0) xd_irq_poll();
    return was;
}

OSThread* OSSetIdleFunction(OSIdleFunction idle, void* param, void* stack, u32 stackSize) {
    if (idle) {
        s_idle_func = idle;
        if (s_idle.state == 0) {
            OSCreateThread(&s_idle, (void* (*)(void*))(void*)idle, param, stack, stackSize, OS_PRIORITY_IDLE,
                           OS_THREAD_ATTR_DETACH);
            OSResumeThread(&s_idle);
        }
        return &s_idle;
    }
    s_idle_func = NULL;
    if (s_idle.state != 0) OSCancelThread(&s_idle);
    return NULL;
}
OSThread* OSGetIdleFunction(void) { return s_idle.state ? &s_idle : NULL; }

/* ---- waiting ----------------------------------------------------------- */

void OSInitThreadQueue(OSThreadQueue* q) { q->head = q->tail = NULL; }

void OSSleepThread(OSThreadQueue* q) {
    if (s_irq_depth) xd_fatal("OSSleepThread inside an interrupt");
    if (s_no_sched > 0) xd_fatal("OSSleepThread while thread switching is off");
    int level = OSDisableInterrupts();
    s_current->state = OS_THREAD_STATE_WAITING;
    queue_add(q, s_current);
    reschedule(0);
    OSRestoreInterrupts(level);
}

void OSWakeupThread(OSThreadQueue* q) {
    int level = OSDisableInterrupts();
    while (q->head) {
        OSThread* t = q->head;
        queue_remove(t);
        make_ready(t);
    }
    if (s_want_switch) reschedule(0);
    OSRestoreInterrupts(level);
}

/* ---- priorities and mutexes -------------------------------------------- */

static OSPriority wanted_priority(const OSThread* t) {
    OSPriority p = t->base;
    for (const OSMutex* m = t->held; m; m = m->nextHeld)
        if (m->queue.head && m->queue.head->priority < p) p = m->queue.head->priority;
    return p;
}

/* Move a thread to a priority, and whoever holds what it waits for with it. */
static void set_effective(OSThread* t, OSPriority p) {
    while (t && t->priority != p) {
        if (t->state == OS_THREAD_STATE_READY && t->queue) {
            unready(t);
            t->priority = p;
            make_ready(t);
        } else if (t->state == OS_THREAD_STATE_WAITING) {
            OSThreadQueue* q = t->queue;
            queue_remove(t);
            t->priority = p;
            queue_add(q, t);
        } else {
            t->priority = p;
            s_want_switch = 1;
        }
        t = t->waitingFor ? t->waitingFor->thread : NULL;
        if (t) p = wanted_priority(t);
    }
}

BOOL OSSetThreadPriority(OSThread* t, OSPriority priority) {
    if (priority < OS_PRIORITY_MIN || priority > OS_PRIORITY_MAX) return FALSE;
    int level = OSDisableInterrupts();
    t->base = priority;
    set_effective(t, wanted_priority(t));
    if (s_want_switch) reschedule(0);
    OSRestoreInterrupts(level);
    return TRUE;
}

void OSInitMutex(OSMutex* m) { memset(m, 0, sizeof *m); }

static void own(OSMutex* m, OSThread* t) {
    m->thread = t;
    m->count = 1;
    m->nextHeld = t->held;
    t->held = m;
}

BOOL OSTryLockMutex(OSMutex* m) {
    int level = OSDisableInterrupts();
    BOOL ok = TRUE;
    if (!m->thread) own(m, s_current);
    else if (m->thread == s_current) m->count++;
    else ok = FALSE;
    OSRestoreInterrupts(level);
    return ok;
}

void OSLockMutex(OSMutex* m) {
    int level = OSDisableInterrupts();
    while (!OSTryLockMutex(m)) {
        s_current->waitingFor = m;
        if (s_current->priority < m->thread->priority) set_effective(m->thread, s_current->priority);
        OSSleepThread(&m->queue);
        s_current->waitingFor = NULL;
    }
    OSRestoreInterrupts(level);
}

static void release(OSMutex* m) {
    OSThread* t = m->thread;
    OSMutex** p = &t->held;
    while (*p != m) p = &(*p)->nextHeld;
    *p = m->nextHeld;
    m->thread = NULL;
    m->count = 0;
    m->nextHeld = NULL;
    set_effective(t, wanted_priority(t));
}

void OSUnlockMutex(OSMutex* m) {
    int level = OSDisableInterrupts();
    if (m->thread == s_current && --m->count == 0) {
        release(m);
        OSWakeupThread(&m->queue);
    }
    OSRestoreInterrupts(level);
}

/* ---- messages ---------------------------------------------------------- */

void OSInitMessageQueue(OSMessageQueue* q, OSMessage* room, s32 slots) {
    *q = (OSMessageQueue){.slot = room, .slots = slots};
}

/* Interrupts are off. Sleep until the ring holds something else than `bad`
 * messages; 0 if the caller does not want to sleep. */
static int until_not(OSMessageQueue* q, s32 bad, OSThreadQueue* sleepers, s32 flags) {
    for (; q->waiting == bad; OSSleepThread(sleepers))
        if (!(flags & OS_MESSAGE_BLOCK)) return 0;
    return 1;
}

static s32 wrap(const OSMessageQueue* q, s32 i) { return i < 0 ? i + q->slots : i >= q->slots ? i - q->slots : i; }

/* To the back of the ring, or in front of everything. */
static BOOL put_message(OSMessageQueue* q, OSMessage message, s32 flags, int urgent) {
    BOOL ints = OSDisableInterrupts();
    BOOL room = until_not(q, q->slots, &q->writers, flags);
    if (room) {
        if (urgent) q->next = wrap(q, q->next - 1);
        q->slot[urgent ? q->next : wrap(q, q->next + q->waiting)] = message;
        q->waiting++;
        OSWakeupThread(&q->readers);
    }
    OSRestoreInterrupts(ints);
    return room;
}

BOOL OSSendMessage(OSMessageQueue* q, OSMessage message, s32 flags) { return put_message(q, message, flags, 0); }
BOOL OSJamMessage(OSMessageQueue* q, OSMessage message, s32 flags) { return put_message(q, message, flags, 1); }

BOOL OSReceiveMessage(OSMessageQueue* q, OSMessage* message, s32 flags) {
    BOOL ints = OSDisableInterrupts();
    BOOL got = until_not(q, 0, &q->readers, flags);
    if (got) {
        if (message) *message = q->slot[q->next];
        q->next = wrap(q, q->next + 1);
        q->waiting--;
        OSWakeupThread(&q->writers);
    }
    OSRestoreInterrupts(ints);
    return got;
}

/* ---- start ------------------------------------------------------------- */

void xd_sched_init(void) {
    s_main.state = OS_THREAD_STATE_RUNNING;
    s_main.priority = s_main.base = 16;
    s_main.ints = 1;
    list_thread(&s_main);
    for (u32 i = 0; i < IRQ_STACK / 4; i++) s_irq_stack[i] = GUARD_WORD;
}
