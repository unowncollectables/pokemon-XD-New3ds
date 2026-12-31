/* Tests that need real threads, a real clock and real files: the hand-over
 * between the game's thread and the storage and refresh threads. */
#define _GNU_SOURCE
#include "../../platform/n3ds/os/xd_internal.h"
#include "test.h"
#include <dolphin/card.h>
#include <dolphin/dvd.h>
#include <dolphin/pad.h>
#include <dolphin/si.h>
#include <dolphin/vi.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int t_checks;
char host_dir[200];
void t_print(const char* s) { fputs(s, stdout); fflush(stdout); }
void t_stop(const char* s, int code) {
    puts(s);
    fflush(stdout);
    char cmd[260];
    if (host_dir[0]) {
        snprintf(cmd, sizeof cmd, "rm -r '%s'", host_dir);
        if (system(cmd)) code = code ? code : 1;
    }
    _exit(code);
}
void t_failed(const char* f, int l, const char* w, long long a, long long b) {
    printf("FAILED %s:%d: %s (%lld, %lld)\n", f, l, w, a, b);
    t_stop("", 1);
}

static void put(const char* name, const void* d, size_t n) {
    char p[300];
    snprintf(p, sizeof p, "%s/%s", host_dir, name);
    FILE* f = fopen(p, "wb");
    CHECK(f && fwrite(d, 1, n, f) == n && fclose(f) == 0);
}
static void sub(const char* name) {
    char p[300];
    snprintf(p, sizeof p, "%s/%s", host_dir, name);
    CHECK(mkdir(p, 0700) == 0);
}
#define BIG 0x180000u
static u8 big(u32 i) { return (u8)(i * 7 + (i >> 10)); }

static void start(void) {
    strcpy(host_dir, "/tmp/xdsys.XXXXXX");
    CHECK(mkdtemp(host_dir) != NULL);
    sub("game"), sub("game/sys"), sub("game/files"), sub("save");
    u8 boot[0x440] = "GXXE01";
    xd_put32(boot + 0x1C, 0xC2339F3D);
    put("game/sys/boot.bin", boot, sizeof boot);
    u8 fst[24 + 10] = {1};
    xd_put32(fst + 8, 2);
    xd_put32(fst + 12, 1), xd_put32(fst + 20, BIG);
    strcpy((char*)fst + 25, "big.bin");
    put("game/sys/fst.bin", fst, 33);
    u8 dol[0x100] = {0};
    put("game/sys/main.dol", dol, sizeof dol);
    u8* b = malloc(BIG);
    for (u32 i = 0; i < BIG; i++) b[i] = big(i);
    put("game/files/big.bin", b, BIG);
    free(b);
    static char g[220], s[220];
    snprintf(g, sizeof g, "%s/game", host_dir), snprintf(s, sizeof s, "%s/save", host_dir);
    xd_dol_allow_any();
    xd_config c = {.game_dir = g, .save_dir = s, .arena_bytes = 0x400000};
    xd_system_init(&c);
    VIInit();
    PADInit();
}

static volatile int s_samples, s_reads;
static void sample(void) { s_samples++; }
static u32 s_at;
static u8* s_buf;
static void piece(s32 r, DVDFileInfo* fi) {
    if (r == DVD_RESULT_CANCELED) return;
    EQ(r, 0x8000);
    s_at += 0x8000, s_reads++;
    if (s_at == BIG) s_at = 0, memset(s_buf, 0, BIG);
    DVDReadAsyncPrio(fi, s_buf + s_at, 0x8000, (s32)s_at, piece, 2);
}

/* Half a second with everything going at once. */
static void busy(void) {
    start();
    static ATTRIBUTE_ALIGN(32) u8 work[CARD_WORKAREA_SIZE], data[0x4000], back[0x4000];
    DVDFileInfo fi;
    CARDFileInfo ci;
    s_buf = OSGetArenaLo();
    SISetSamplingRate(11);
    PADSetSamplingCallback(sample);
    CHECK(DVDOpen("big.bin", &fi));
    EQ(CARDMountAsync(0, work, 0, 0), 0);
    DVDReadAsyncPrio(&fi, s_buf, 0x8000, 0, piece, 2);
    while (CARDGetResultCode(0) == -1) OSYieldThread();
    EQ(CARDGetResultCode(0), 0);
    EQ(CARDCreateAsync(0, "x", 0x4000, &ci, 0), 0);
    while (CARDGetResultCode(0) == -1) OSYieldThread();
    OSTime t = OSGetTime();
    u32 c0 = VIGetRetraceCount();
    int n = 0;
    while (VIGetRetraceCount() - c0 < 30) {
        memset(data, ++n, sizeof data);
        EQ(CARDWriteAsync(&ci, data, sizeof data, 0, 0), 0);
        while (CARDGetResultCode(0) == -1) OSYieldThread();
        EQ(CARDReadAsync(&ci, back, sizeof back, 0, 0), 0);
        while (CARDGetResultCode(0) == -1) OSYieldThread();
        CHECK(!memcmp(data, back, sizeof back));
        int l = OSDisableInterrupts();
        for (u32 i = 0; i < s_at; i += 4093) if (s_buf[i] != big(i)) EQ(i, -1);
        OSRestoreInterrupts(l);
    }
    double sec = (double)(OSGetTime() - t) / XD_TICKS_PER_SEC;
    CHECK(sec > 0.4 && sec < 1.5); /* 30 refreshes */
    CHECK(s_reads > 10 && n > 2);
    CHECK(s_samples > 40);
    DVDCancel(&fi);
}

/* A loop that only looks at the refresh counter must end: the flag is raised
 * by another thread, not by anything this loop does. */
static void spin(void) {
    start();
    u32 c = VIGetRetraceCount();
    while (VIGetRetraceCount() - c < 5) {}
}

/* Posting from many threads at once: nothing lost, nothing twice. */
static xd_irq s_irqs[8][64];
static int s_got;
static void got(xd_irq* i) { (void)i; s_got++; }
static void* poster(void* p) {
    for (int i = 0; i < 64; i++) ((xd_irq*)p)[i].run = got, xd_irq_post((xd_irq*)p + i);
    return 0;
}
static void posting(void) {
    start();
    pthread_t t[8];
    for (int i = 0; i < 8; i++) pthread_create(&t[i], 0, poster, s_irqs[i]);
    for (int i = 0; i < 200000 && s_got < 512; i++) OSYieldThread();
    for (int i = 0; i < 8; i++) pthread_join(t[i], 0);
    xd_irq_poll();
    EQ(s_got, 512);
}

/* A waiting thread uses next to no processor time. */
static void sleeping(void) {
    start();
    struct timespec a, b;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a);
    for (int i = 0; i < 20; i++) VIWaitForRetrace();
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
    CHECK((double)(b.tv_sec - a.tv_sec) + (double)(b.tv_nsec - a.tv_nsec) / 1e9 < 0.05);
}

int main(int argc, char** argv) {
    static const Test k[] = {{"everything_at_once", busy}, {"polling_loop_ends", spin}, {"posting", posting},
                             {"waiting_sleeps", sleeping}};
    for (int i = 0; i < 4; i++) {
        if (argc < 2) puts(k[i].name);
        else if (!strcmp(argv[1], k[i].name)) {
            k[i].run();
            char text[40];
            snprintf(text, sizeof text, "ok %d checks", t_checks);
            t_stop(text, 0);
        }
    }
    return argc < 2 ? 0 : 2;
}
