/* The five calls the game's GSthread system leaves to the port. */
#include "../../platform/n3ds/os/xd_internal.h"
#include "host_virtual.h"
#include "test.h"

void PortGSthread_Create(void* thread, void* entry, void (*exitFunc)(u32), u32 stackSize);
void PortGSthread_SetArg(void* thread, int index, uintptr_t value);
void PortGSthread_Run(void* thread);
void PortGSthread_SwitchToScheduler(void);
void PortGSthread_Destroy(void* thread);

static int s_key[4], s_sum, s_done, s_order[8], s_n;
static void on_exit(u32 r) {
    s_done = (int)r;
    PortGSthread_SwitchToScheduler();
}
static u32 worker(int a, void* p, int c, int d, int e, int f) {
    CHECK(p == &s_sum);
#ifdef __arm__ /* where GCC's frame address is not a place that has to be aligned */
    uintptr_t at;
    __asm__("mov %0, sp" : "=r"(at));
#else
    uintptr_t at = (uintptr_t)__builtin_frame_address(0);
#endif
    CHECK((at & 7) == 0);
    for (int i = 0; i < 3; i++) {
        s_sum += a + c * 10 + d * 100 + e * 1000 + f * 10000;
        PortGSthread_SwitchToScheduler();
    }
    return 77;
}
static void run_to_end(void) {
    xd_sched_init();
    PortGSthread_Create(&s_key[0], (void*)worker, on_exit, 0x1000);
    int v[6] = {1, 0, 2, 3, 4, 5};
    for (int i = 0; i < 6; i++) PortGSthread_SetArg(&s_key[0], i, i == 1 ? (uintptr_t)&s_sum : (uintptr_t)v[i]);
    EQ(s_sum, 0);
    for (int i = 1; i <= 3; i++) {
        PortGSthread_Run(&s_key[0]);
        EQ(s_sum, 54321 * i);
    }
    EQ(s_done, 0);
    PortGSthread_Run(&s_key[0]);
    EQ(s_done, 77);
    PortGSthread_Destroy(&s_key[0]);
    PortGSthread_Destroy(&s_key[0]); /* the game does this for threads without a stack too */
}

static void mark(int id) {
    for (;;) s_order[s_n++] = id, PortGSthread_SwitchToScheduler();
}
static u32 nester(void) {
    s_order[s_n++] = 9;
    PortGSthread_Run(&s_key[1]); /* a thread that runs another */
    s_order[s_n++] = 8;
    PortGSthread_SwitchToScheduler();
    return 0;
}
static void several_and_nested(void) {
    xd_sched_init();
    PortGSthread_Create(&s_key[1], (void*)mark, on_exit, 0x1000);
    PortGSthread_SetArg(&s_key[1], 0, 1);
    PortGSthread_Create(&s_key[2], (void*)nester, on_exit, 0x1000);
    PortGSthread_Run(&s_key[1]);
    PortGSthread_Run(&s_key[2]);
    PortGSthread_Run(&s_key[1]);
    int want[] = {1, 9, 1, 8, 1};
    EQ(s_n, 5);
    for (int i = 0; i < 5; i++) EQ(s_order[i], want[i]);
    PortGSthread_Destroy(&s_key[2]);
    PortGSthread_Destroy(&s_key[1]);
}

/* A GSthread that waits for the screen while another OS thread is busy. */
static OSThreadQueue s_q;
static xd_irq s_irq;
static void wake(xd_irq* i) { (void)i; OSWakeupThread(&s_q); }
static void* other(void* a) {
    (void)a;
    s_order[s_n++] = 5;
    xd_irq_post(&s_irq);
    OSYieldThread();
    s_order[s_n++] = 6;
    return 0;
}
static u32 waiter(void) {
    OSSleepThread(&s_q);
    s_order[s_n++] = 7;
    PortGSthread_SwitchToScheduler();
    return 0;
}
static void sleeps_as_its_thread(void) {
    static OSThread t;
    xd_sched_init();
    s_irq.run = wake;
    OSCreateThread(&t, other, 0, 0, 0x1000, 20, 0);
    OSResumeThread(&t);
    PortGSthread_Create(&s_key[0], (void*)waiter, on_exit, 0x1000);
    PortGSthread_Run(&s_key[0]);
    EQ(s_n, 2), EQ(s_order[0], 5), EQ(s_order[1], 7);
}

static void unknown_stops(void) {
    xd_sched_init();
    expect_stop("has no stack");
    PortGSthread_Run(&s_key[3]);
}
static void switch_outside_stops(void) {
    xd_sched_init();
    expect_stop("outside a GSthread");
    PortGSthread_SwitchToScheduler();
}

const Test t_gsthread[] = {{"gsthread_runs_to_its_end", run_to_end}, {"gsthread_several_and_nested", several_and_nested},
                           {"gsthread_sleeps_as_its_os_thread", sleeps_as_its_thread},
                           {"gsthread_unknown_stops", unknown_stops},
                           {"gsthread_switch_outside_stops", switch_outside_stops}, TEST_LIST_END};
