/* Memory, auxiliary RAM, settings, reset. */
#include "../../platform/n3ds/os/xd_internal.h"
#include "fake_disc.h"
#include "host_virtual.h"
#include "test.h"
#include <dolphin/ar.h>
#include <string.h>

static void memory(void) {
    start_system(DISC_FOLDER);
    u8 *lo = OSGetArenaLo(), *hi = OSGetArenaHi();
    EQ(hi - lo, 0x800000);
    EQ((uintptr_t)lo & 31, 0);
    memset(lo, 0x5A, 0x800000);
    u8* lc = xd_gc_ptr(0xE0000000);
    CHECK((uintptr_t)lc >> 28 != 0);
    CHECK(xd_gc_ptr(0x80001800) == xd_gc_ptr(0xC0001800)); /* cached and uncached */
    EQ(xd_gc_address(xd_gc_ptr(0x80123456)), 0x80123456);
    EQ(xd_gc_address(lo), 0);
    u8* z = lo + 0x100;
    DCInvalidateRange(z, 64); /* must not lose data */
    EQ(z[0], 0x5A);
    DCZeroRange(z, 1);
    EQ(z[31], 0), EQ(z[32], 0x5A);
    LCStoreData(lo, lc, 0x2000);
    EQ(lo[0x1FFF], 0), EQ(lo[0x2000], 0x5A);
}

static int s_order[8], s_n;
static ARQRequest Q[4];
static void moved(uintptr_t r) { CHECK(xd_in_irq()); s_order[s_n++] = (int)((ARQRequest*)r - Q); }
static void aram_queue(void) {
    static u8 src[0x9000], back[0x9000];
    start_system(DISC_FOLDER);
    for (u32 i = 0; i < sizeof src; i++) src[i] = (u8)(i * 13 + (i >> 8));
    ARInit(0, 0);
    ARQInit();
    ARQSetChunkSize(0x1000);
    int l = OSDisableInterrupts();
    ARQPostRequest(&Q[0], 1, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_LOW, (uintptr_t)src, 0x10000, 0x9000, moved);
    ARQPostRequest(&Q[1], 1, ARQ_TYPE_ARAM_TO_MRAM, ARQ_PRIORITY_LOW, 0x10000, (uintptr_t)back, 0x9000, moved);
    ARQPostRequest(&Q[2], 1, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_HIGH, (uintptr_t)src, 0x40000, 0x100, moved);
    EQ(s_n, 0);
    OSRestoreInterrupts(l);
    while (s_n < 3) xd_irq_poll();
    EQ(s_order[0], 2), EQ(s_order[1], 0), EQ(s_order[2], 1); /* urgent first, the rest in turn */
    CHECK(!memcmp(back, src, sizeof src));
    CHECK(!memcmp(xd_aram() + 0x40000, src, 0x100));
    EQ(xd_aram()[0x40100], 0);
    EQ(ARGetDMAStatus(), 0);
}
static void aram_outside_stops(void) {
    static u8 b[64];
    start_system(DISC_FOLDER);
    ARQInit();
    expect_stop("outside its 16 MB");
    ARQPostRequest(&Q[0], 1, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_HIGH, (uintptr_t)b, 0x00FFFFE0, 64, moved);
}

static void settings(void) {
    start_system(DISC_FOLDER);
    EQ(OSGetSoundMode(), 1);
    CHECK(vh_get("save/console.bin", 0) == NULL);
    OSSetSoundMode(0);
    CHECK(vh_get("save/console.bin", 0) != NULL);
    OSSetSoundMode(1);
    OSSetProgressiveMode(1);
    vh_get("save/console.bin", 0)[4] = 0;
    xd_settings_init("save"); /* the next start */
    EQ(OSGetSoundMode(), 0), EQ(OSGetProgressiveMode(), 1);
    vh_reset = 0x80000003;
    EQ(OSGetResetCode(), 0x80000003);
}
static void reset_leaves(void) {
    start_system(DISC_FOLDER);
    expect_exit(1, 0x80000005);
    OSResetSystem(0, 5, FALSE);
}
static void panic_stops(void) {
    expect_stop("bad 7\nin file.cpp line 12");
    OSPanic("file.cpp", 12, "bad %d", 7);
}

const Test t_io[] = {{"memory", memory}, {"aram_queue", aram_queue}, {"aram_outside_stops", aram_outside_stops},
                     {"settings", settings}, {"reset_restarts", reset_leaves}, {"panic_stops", panic_stops}, TEST_LIST_END};
