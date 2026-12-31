/* Threads, interrupts, mutexes, messages: the GameCube's scheduling rules. */
#include "../../platform/n3ds/os/xd_internal.h"
#include "host_virtual.h"
#include "test.h"
#include <string.h>

static char s_log[256];
static int s_n;
static void note(char c) { if (s_n < 255) s_log[s_n++] = c, s_log[s_n] = 0; }
#define LOG_IS(text) do { t_checks++; if (strcmp(s_log, text)) { t_print(s_log); t_print("\n"); \
    t_failed(__FILE__, __LINE__, "log is " text, 0, 0); } } while (0)

static OSThread T[6];
static u8 S[6][0x1000];
static void begin(void) { xd_sched_init(); }
static OSThread* go(int i, void* (*f)(void*), int prio, void* arg) {
    CHECK(OSCreateThread(&T[i], f, arg, S[i] + sizeof S[i], sizeof S[i], prio, 0));
    OSResumeThread(&T[i]);
    return &T[i];
}
static void* say(void* a) { note((char)(uintptr_t)a); return a; }
#define C(c) ((void*)(uintptr_t)(c))

static void priority_order(void) {
    begin();
    note('m');
    go(0, say, 20, C('l'));      /* lower than main: waits */
    go(1, say, 16, C('e'));      /* equal: waits too, no time slices */
    go(2, say, 8, C('h'));       /* higher: runs at once */
    note('m');
    LOG_IS("mhem"); /* a thread pushed aside goes to the end of its line, behind e */
    void* v;
    CHECK(OSJoinThread(&T[2], &v));
    EQ((uintptr_t)v, 'h');
    CHECK(OSJoinThread(&T[0], &v)); 
    LOG_IS("mheml");
    CHECK(OSIsThreadTerminated(&T[0]));
    CHECK(!OSJoinThread(&T[0], &v)); /* only once */
}

static void* yielder(void* a) {
    for (int i = 0; i < 3; i++) note((char)(uintptr_t)a), OSYieldThread();
    return 0;
}
static void yield_round_robin(void) {
    begin();
    go(0, yielder, 16, C('a'));
    go(1, yielder, 16, C('b'));
    go(2, yielder, 17, C('z'));
    for (int i = 0; i < 4; i++) note('m'), OSYieldThread();
    LOG_IS("mabmabmabm"); /* z never runs while equals are ready */
    OSJoinThread(&T[2], 0);
    LOG_IS("mabmabmabmzzz");
}

static OSThreadQueue Q;
static void* sleeper(void* a) { OSSleepThread(&Q); note((char)(uintptr_t)a); return 0; }
static void wake_by_priority(void) {
    begin();
    OSInitThreadQueue(&Q);
    go(0, sleeper, 12, C('1'));
    go(1, sleeper, 10, C('2'));
    go(2, sleeper, 12, C('3'));
    LOG_IS("");
    int l = OSDisableInterrupts();
    OSWakeupThread(&Q);
    note('m'); /* waking does switch on the console, even with interrupts off */
    OSRestoreInterrupts(l);
    LOG_IS("213m");
}

static xd_irq I;
static void irq_wake(xd_irq* i) {
    (void)i;
    CHECK(xd_in_irq());
    EQ(OSDisableInterrupts(), 0);
    note('i');
    OSWakeupThread(&Q);
    note('j'); /* the woken thread waits until the interrupt has returned */
}
static void interrupt_switches_after(void) {
    begin();
    OSInitThreadQueue(&Q);
    go(0, sleeper, 10, C('h'));
    I.run = irq_wake;
    int l = OSDisableInterrupts();
    xd_irq_post(&I);
    xd_irq_post(&I); /* already waiting: once */
    xd_irq_poll();
    note('-');       /* held off */
    OSRestoreInterrupts(l);
    note('m');
    LOG_IS("-ijhm");
    CHECK(!xd_in_irq());
}

static void* locker(void* m) { OSLockMutex(m); note('L'); OSUnlockMutex(m); return 0; }
static void* middle(void* a) { (void)a; note('M'); return 0; }
static OSMutex M, M2;
static void* low_holder(void* a) {
    (void)a;
    OSLockMutex(&M);
    note('a');
    go(1, locker, 5, &M);   /* waits for M: we inherit 5 */
    EQ(OSGetCurrentThread()->priority, 5);
    EQ(OSGetThreadPriority(OSGetCurrentThread()), 20);
    go(2, middle, 10, 0);   /* must not get in between */
    note('b');
    OSUnlockMutex(&M);      /* L, then M, then us */
    note('c');
    EQ(OSGetCurrentThread()->priority, 20);
    return 0;
}
static void mutex_inheritance(void) {
    begin();
    OSInitMutex(&M);
    go(0, low_holder, 20, 0);
    OSJoinThread(&T[0], 0);
    LOG_IS("abLMc");
}
static void* chain_mid(void* a) {
    (void)a;
    OSLockMutex(&M2);
    OSLockMutex(&M); /* held by main */
    note('2');
    OSUnlockMutex(&M);
    OSUnlockMutex(&M2);
    return 0;
}
static void mutex_chain(void) {
    begin();
    OSInitMutex(&M), OSInitMutex(&M2);
    OSLockMutex(&M);
    OSLockMutex(&M); /* nests */
    go(0, chain_mid, 12, 0);
    EQ(OSGetCurrentThread()->priority, 12);
    go(1, locker, 4, &M2);
    EQ(T[0].priority, 4);
    EQ(OSGetCurrentThread()->priority, 4); /* through two mutexes */
    CHECK(!strcmp(s_log, ""));
    OSUnlockMutex(&M);
    LOG_IS("");
    OSUnlockMutex(&M);
    LOG_IS("2L");
    EQ(OSGetCurrentThread()->priority, 16);
}

static OSMessageQueue MQ;
static OSMessage MB[2];
static void* producer(void* a) {
    (void)a;
    for (int i = 1; i <= 5; i++) OSSendMessage(&MQ, C(i), OS_MESSAGE_BLOCK), note('s');
    return 0;
}
static void messages(void) {
    begin();
    OSMessage m;
    OSInitMessageQueue(&MQ, MB, 2);
    CHECK(!OSReceiveMessage(&MQ, &m, OS_MESSAGE_NOBLOCK));
    go(0, producer, 10, 0);
    LOG_IS("ss");
    CHECK(!OSSendMessage(&MQ, C(9), OS_MESSAGE_NOBLOCK));
    for (int i = 1; i <= 5; i++) {
        CHECK(OSReceiveMessage(&MQ, &m, OS_MESSAGE_BLOCK));
        EQ((uintptr_t)m, i);
    }
    LOG_IS("sssss");
    OSSendMessage(&MQ, C(1), 0), OSJamMessage(&MQ, C(2), 0);
    OSReceiveMessage(&MQ, &m, 0);
    EQ((uintptr_t)m, 2);
}

/* Against a plain list, with the ring going round many times. */
static void messages_ring(void) {
    begin();
    static OSMessage room[5];
    uintptr_t list[5], n = 0, next = 1;
    unsigned r = 1;
    OSInitMessageQueue(&MQ, room, 5);
    for (int i = 0; i < 2000; i++) {
        r = r * 1103515245u + 12345u;
        int what = r >> 16 & 3;
        OSMessage m = C(0);
        if (what < 2) {
            EQ(what ? OSJamMessage(&MQ, C(next), 0) : OSSendMessage(&MQ, C(next), 0), n < 5);
            if (n == 5) continue;
            if (what)
                for (uintptr_t k = n; k > 0; k--) list[k] = list[k - 1];
            list[what ? 0 : n] = next++;
            n++;
        } else {
            EQ(OSReceiveMessage(&MQ, &m, 0), n > 0);
            if (!n) continue;
            EQ((uintptr_t)m, list[0]);
            n--;
            for (uintptr_t k = 0; k < n; k++) list[k] = list[k + 1];
        }
    }
}

static void suspend_resume(void) {
    begin();
    OSInitThreadQueue(&Q);
    OSCreateThread(&T[0], sleeper, C('x'), S[0], 0x1000, 8, 0);
    CHECK(OSIsThreadSuspended(&T[0]));
    LOG_IS("");
    EQ(OSSuspendThread(&T[0]), 1);
    EQ(OSResumeThread(&T[0]), 2);
    EQ(OSResumeThread(&T[0]), 1); /* now runs and sleeps */
    OSSuspendThread(&T[0]);
    OSWakeupThread(&Q);
    LOG_IS(""); /* awake but suspended */
    OSResumeThread(&T[0]);
    LOG_IS("x");
}

static void cancel_and_reuse(void) {
    begin();
    OSInitThreadQueue(&Q);
    /* XD's boot screens use one static thread structure over and over. */
    for (int i = 0; i < 50; i++) {
        go(0, sleeper, 10, C('n'));
        OSCancelThread(&T[0]);
        CHECK(OSIsThreadTerminated(&T[0]));
        CHECK(Q.head == 0);
    }
    go(0, say, 10, C('y'));
    LOG_IS("y");
    CHECK(OSIsThreadTerminated(&T[0]));
}

static int s_idle_rounds;
static void idle(void* a) {
    (void)a;
    for (;;) {
        int l = OSDisableInterrupts();
        s_idle_rounds++;
        OSRestoreInterrupts(l);
    }
}
static void a_wake(OSAlarm* a, OSContext* c) { (void)a, (void)c; OSWakeupThread(&Q); }
static void idle_thread_sleeps(void) {
    begin();
    xd_time_init();
    OSInitThreadQueue(&Q);
    OSSetIdleFunction(idle, 0, S[0], 0x1000);
    EQ(s_idle_rounds, 0);
    OSAlarm al;
    OSCreateAlarm(&al);
    OSSetAlarm(&al, XD_TICKS_PER_SEC, a_wake);
    OSSleepThread(&Q); /* one second with only the idle thread */
    CHECK(s_idle_rounds > 0);
    CHECK(s_idle_rounds < 200); /* once per event, not a busy loop */
    CHECK(vh_waits >= 60);
}

static void float_registers(void) {
    begin();
    extern void* float_thread(void*);
    extern double float_main(void);
    go(0, float_thread, 16, 0);
    double r = float_main();
    CHECK(r == 1.5 + 2.5 + 3.5 + 4.5);
}
void* float_thread(void* a) {
    (void)a;
    for (volatile double x = 0; x < 50; x += 1) OSYieldThread();
    return 0;
}
double float_main(void) {
    volatile double s = 1.0;
    double a = 1.5 * s, b = 2.5 * s, c = 3.5 * s, d = 4.5 * s;
    for (int i = 0; i < 10; i++) OSYieldThread();
    return a + b + c + d;
}

static void* deep(void* a) {
    (void)a;
    memset((u8*)OSGetCurrentThread()->stack, 0, 32); /* what an overflow leaves */
    OSYieldThread();
    OSSleepThread(&Q);
    return 0;
}
static void stack_overflow_stops(void) {
    begin();
    expect_stop("Stack overflow");
    go(0, deep, 10, 0);
}
/* A handler needs far more stack than the thread that it interrupts has. */
static u32 s_handled;
static void big_handler(xd_irq* i) {
    (void)i;
    volatile u8 room[24 * 1024];
    const u8* mine = (const u8*)OSGetCurrentThread()->stack;
    CHECK((u8*)room < mine || (u8*)room >= mine + OSGetCurrentThread()->stackSize);
    for (u32 k = 0; k < sizeof room; k += 64) room[k] = 1;
    s_handled++;
    CHECK(OSRestoreInterrupts(1) == 0); /* lets the next one in, on the same stack */
    CHECK(xd_in_irq());
}
static xd_irq s_second = {.run = big_handler};
static void* small_thread(void* a) {
    (void)a;
    I.run = big_handler;
    xd_irq_post(&I);
    xd_irq_poll();
    CHECK(s_handled == 1 && !xd_in_irq());
    xd_irq_post(&s_second);
    xd_irq_poll();
    CHECK(s_handled == 2);
    return 0;
}
static void interrupts_have_a_stack(void) {
    begin();
    uint32_t size, before = xd_irq_stack_used(&size);
    CHECK(size >= 0x10000);
    go(0, small_thread, 10, 0);
    CHECK(s_handled == 2);
    CHECK(xd_irq_stack_used(NULL) > 24 * 1024 && before < 1024);
}
static void reach_its_end(xd_irq* i) {
    (void)i;
    const u32 unused = 0x5AFE57ACu;
    u32* p = (u32*)((uintptr_t)__builtin_frame_address(0) & ~(uintptr_t)63) - 1024;
    CHECK(*p == unused);
    while (p[-1] == unused) p--;
    p[1] = 0; /* what an overflow leaves */
}
static void interrupt_stack_overflow_stops(void) {
    begin();
    uint32_t size;
    xd_irq_stack_used(&size);
    if (size > 0x10000) return; /* with memory checks: they would find it first */
    expect_stop("Stack overflow in an interrupt handler");
    I.run = reach_its_end;
    xd_irq_post(&I);
    xd_irq_poll();
}

static void sleep_in_irq(xd_irq* i) { (void)i; OSSleepThread(&Q); }
static void sleep_in_interrupt_stops(void) {
    begin();
    expect_stop("OSSleepThread inside an interrupt");
    I.run = sleep_in_irq;
    xd_irq_post(&I);
    xd_irq_poll();
}

const Test t_sched[] = {
    {"threads_run_by_priority", priority_order}, {"yield_goes_round_equals", yield_round_robin},
    {"wakeup_order", wake_by_priority}, {"interrupt_wakes_thread_afterwards", interrupt_switches_after},
    {"mutex_priority_inheritance", mutex_inheritance}, {"mutex_chain", mutex_chain}, {"messages", messages},
    {"messages_ring", messages_ring}, {"suspend_resume", suspend_resume}, {"cancel_and_reuse_thread", cancel_and_reuse},
    {"idle_thread_does_not_spin", idle_thread_sleeps}, {"float_registers_survive_switch", float_registers},
    {"stack_overflow_stops", stack_overflow_stops}, {"interrupts_have_a_stack", interrupts_have_a_stack},
    {"interrupt_stack_overflow_stops", interrupt_stack_overflow_stops}, {"sleep_in_interrupt_stops", sleep_in_interrupt_stops},
    TEST_LIST_END};
