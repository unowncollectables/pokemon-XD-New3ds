/* Memory: the heap arena, the low-memory window, the locked cache, ARAM. */
#include "xd_internal.h"
#include <string.h>

/* What a retail GameCube leaves between the end of XD's program and the top of
 * its 24 MB is about 19 MB. The game's own structures are larger here where the
 * graphics part's objects are, so the default is the full 24 MB. */
#define ARENA_DEFAULT 0x01800000u

static u8* s_window;
static u8* s_lc;
static u8* s_aram;
static u8 *s_arena_lo, *s_arena_hi;

void xd_mem_init(uint32_t arena_bytes) {
    if (!arena_bytes) arena_bytes = ARENA_DEFAULT;
    s_window = xd_host_alloc(XD_WINDOW_SIZE, 32, XD_MEM_NORMAL);
    s_lc = xd_host_alloc(XD_LC_SIZE, 0x1000, XD_MEM_LINEAR);
    s_arena_lo = xd_host_alloc(arena_bytes, 0x1000, XD_MEM_LINEAR);
    if (!s_window || !s_lc || !s_arena_lo)
        xd_fatal("Not enough memory: the game needs %u MB for its heap", (unsigned)(arena_bytes >> 20));
    s_arena_hi = s_arena_lo + arena_bytes;
    /* GSthread.cpp asks GSscratchIsPtr(NULL) and expects no. That function only
     * compares the top four address bits with the locked cache's. */
    if (((uintptr_t)s_lc & 0xF0000000u) == 0) xd_fatal("The locked cache must not lie below 0x10000000");
    /* Low memory the game reads directly. */
    *(u32*)(s_window + 0xF8) = OS_BUS_CLOCK;
    *(u32*)(s_window + 0xFC) = OS_CORE_CLOCK;
    *(u32*)(s_window + 0x28) = OSGetPhysicalMemSize();
    *(u32*)(s_window + 0xF0) = OSGetConsoleSimulatedMemSize();
}

void* xd_gc_ptr(u32 a) {
    u32 region = a >> 28;
    if (region == 0x8 || region == 0xC) {
        u32 off = a & 0x0FFFFFFFu;
        if (off < XD_WINDOW_SIZE) return s_window + off;
    } else if (region == 0xE && (a & 0x0FFFFFFFu) < XD_LC_SIZE) {
        return s_lc + (a & 0x0FFFFFFFu);
    }
    xd_fatal("The game used GameCube address %08X, which has no memory behind it on the 3DS", a);
}

u32 xd_gc_address(const void* p) {
    uintptr_t off = (uintptr_t)p - (uintptr_t)s_window;
    return s_window && off < XD_WINDOW_SIZE ? 0x80000000u + (u32)off : 0;
}

void* OSGetArenaLo(void) { return s_arena_lo; }
void* OSGetArenaHi(void) { return s_arena_hi; }
void OSSetArenaLo(void* lo) { s_arena_lo = lo; }
void OSSetArenaHi(void* hi) { s_arena_hi = hi; }

/* A retail console: 24 MB, not the 48 MB of a development unit. main() picks
 * another heap layout above 24. */
u32 OSGetPhysicalMemSize(void) { return 0x01800000; }
u32 OSGetConsoleSimulatedMemSize(void) { return 0x01800000; }

u8* xd_aram(void) {
    if (!s_aram) {
        s_aram = xd_host_alloc(XD_ARAM_SIZE, 32, XD_MEM_NORMAL);
        if (!s_aram) xd_fatal("Not enough memory for the 16 MB of sound memory");
    }
    return s_aram;
}

/* ---- caches ------------------------------------------------------------ */

/* On the GameCube these keep the CPU cache in step with DMA. Here nothing but
 * CPUs writes the game's memory: the storage thread's reads are kept coherent
 * by the hardware. Throwing lines away for DCInvalidateRange would lose data,
 * so none of these touch the cache. The graphics and sound parts flush their
 * own buffers when they hand them to the GPU or DSP. But the graphics part has
 * to know that something may have changed. */
void (*xd_memory_written)(const void* p, size_t bytes);
static void written(const void* a, u32 n) {
    if (n && xd_memory_written) xd_memory_written(a, n);
}
void DCInvalidateRange(void* a, u32 n) { written(a, n); }
void DCFlushRange(void* a, u32 n) { written(a, n); }
void DCStoreRange(void* a, u32 n) { written(a, n); }
void DCFlushRangeNoSync(void* a, u32 n) { written(a, n); }
void DCStoreRangeNoSync(void* a, u32 n) { written(a, n); }
void DCTouchRange(void* a, u32 n) { (void)a, (void)n; }
void DCZeroRange(void* a, u32 n) {
    uintptr_t from = (uintptr_t)a & ~(uintptr_t)31;
    memset((void*)from, 0, (((uintptr_t)a + n + 31) & ~(uintptr_t)31) - from);
}
void ICInvalidateRange(void* a, u32 n) { (void)a, (void)n; }
void PPCSync(void) { __sync_synchronize(); }

/* The locked cache is ordinary memory, so its DMA is a copy that has finished
 * when the call returns, and its queue is always empty. */
void LCEnable(void) {}
void LCDisable(void) {}
static u32 lc_copy(void* dst, void* src, u32 n) {
    memcpy(dst, src, n);
    return (n + 0xFFF) / 0x1000; /* DMA blocks of 4 KB, as the caller counts them */
}
u32 LCStoreData(void* dst, void* src, u32 n) { return lc_copy(dst, src, n); }
u32 LCLoadData(void* dst, void* src, u32 n) { return lc_copy(dst, src, n); }
u32 LCQueueLength(void) { return 0; }
void LCQueueWait(u32 len) { (void)len; }
