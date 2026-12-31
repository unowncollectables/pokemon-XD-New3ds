// The game's own code on this layer. Declarations are written out here, so no
// header of the game is needed.
#include "../../../platform/n3ds/os/xd_internal.h"
#include "fake_disc.h"
#include "host_virtual.h"
#include "test.h"
#include <dolphin/card.h>
#include <dolphin/vi.h>
#include <string.h>

extern "C" {
void xd_game_main(int argc, char** argv);
void* GSmemInit(void* start, void* end, s32 heaps);
s32 GSmemCreateHeap(void* start, void* end);
s32 GSmemSetCurrentHeap(s32 heap);
void* GSmemAlloc(u32 size);
void* GSmemAllocAlign(u32 size, u16 align);
void GSmemFree(void* p);
u32 GSmemGetLargestFree(void);
s32 GSmemCheckHeap(s32 heap);
void GSmemInitSysdolAllocator(void);
void GSscratchInit(s32);
u32 GSthreadInit(u32 max);
struct GSthread;
GSthread* GSthreadCreate(u8 affinity, u32 group, u32 stackSize, u8 usesFPU, u8 autoStart, void* entry);
void GSthreadSetArgs(GSthread* t, s32 count, ...);
u32 GSthreadClose(GSthread* t);
void GSthreadExecuteAll(void);
void GSthreadSwitch(void);
void GSgappInit(u32 jobs, u32 background);
void GSgappUpdate(void);
u32 GSdvdInit(u32 max);
struct GSDVDWork;
GSDVDWork* GSdvdOpen(const char* path);
s32 GSdvdClose(GSDVDWork* w);
u32 GSdvdGetLength(GSDVDWork* w);
s32 GSdvdRead(GSDVDWork* w, void* buf, s32 len, s32 offset);
u8 GSdvdReadAsync(GSDVDWork* w, void* buf, s32 len, s32 offset, void (*cb)(s32, GSDVDWork*));
void GSinputInit(void);
s32 GSinputOpen(s32 mode);
s32 GSinputRead(s32 pad);
void GSinputReadStart(void);
void GSinputReadEnd(void);
u32 GSinputButtonsPressed(s32 pad);
void memcardInitialize(void);
void memcardSetupTask(s32 kind, s32 type, s32 arg);
s32 memcardGetTaskResult(void);
void memcardFinalizeTask(void);
void* savedataGetStatus(void* save, s32 kind);
void* savedataBiosGetSavedataBufferPtr(void);
void savedataBiosSetNowSavedataPtr(void* p);
u32 gamedatasaveGetStatus(void* save, u16 kind);
void pokecoloInitRomVersion(void);

// What the tests put in place of the game's windows, which need the graphics.
static int s_questions;
static u8 s_answer = 0; // the first line, "yes"
static int s_messages[64], s_message_n;
void winMsgOpen(s32 win, s32 msg, s32, s32) { (void)win; if (s_message_n < 64) s_messages[s_message_n++] = msg; }
void winMsgClose(s32) {}
u8 menuSubOpenYesNo(s32, s32, s32, s32) { return s_questions++, s_answer; }
void floorMemoryCardSaveCallback(void) {} // there is no map loaded
u8 floorMakeSaveData(u8** data, u32* size) { return *data = nullptr, *size = 0, 0; }
void hero_position(void*) __asm__("_ZN4Hero13setRestertPosEv");
void hero_position(void*) {} // nor a hero standing in it
void GSlogWrite(const char*, ...) {}
// Two constructors of the game's globals need this one from the math part.
void C_MTXIdentity(f32 m[3][4]) {
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) m[r][c] = r == c;
}
}
// The build's list of names in main.dol; here they point into the made-up one.
extern "C" const xd_dol_symbol xd_dol_symbols[] = {{"_memcardBannerImage", FAKE_DATA, 0x1800},
                                                   {"_memcardIconImage", FAKE_DATA, 0x2200}};
extern "C" const u32 xd_dol_symbol_count = 2;

void* operator new(size_t n) { return GSmemAlloc(n); }
void* operator new[](size_t n) { return GSmemAlloc(n); }
void operator delete(void* p) noexcept { GSmemFree(p); }
void operator delete[](void* p) noexcept { GSmemFree(p); }
void operator delete(void* p, size_t) noexcept { GSmemFree(p); }
void operator delete[](void* p, size_t) noexcept { GSmemFree(p); }

static s32 s_heap;
static void boot(void) {
    start_system(DISC_FOLDER);
    pokecoloInitRomVersion();
    void* lo = GSmemInit(OSGetArenaLo(), OSGetArenaHi(), 4);
    s_heap = GSmemCreateHeap(lo, OSGetArenaHi());
    GSmemSetCurrentHeap(s_heap);
    GSscratchInit(0);
}

// The real main(), from its first line, until it needs the graphics part.
static void main_reaches_graphics(void) {
    start_system(DISC_FOLDER);
    expect_stop("GX");
    static char* argv[] = {(char*)"xd", nullptr};
    xd_game_main(1, argv);
}

static void heaps(void) {
    boot();
    u32 before = GSmemGetLargestFree(), rnd = 7;
    static struct { u8* p; u32 n; } a[200];
    for (int i = 0; i < 20000; i++) {
        rnd = rnd * 1103515245 + 12345;
        int k = (rnd >> 16) % 200;
        if (a[k].p) {
            for (u32 j = 0; j < a[k].n; j += 97) EQ(a[k].p[j], k);
            GSmemFree(a[k].p);
            a[k].p = nullptr;
        } else {
            a[k].n = (rnd >> 8) % 3000 + 1;
            a[k].p = (u8*)GSmemAllocAlign(a[k].n, 32);
            CHECK(a[k].p && ((uintptr_t)a[k].p & 31) == 0);
            memset(a[k].p, k, a[k].n);
        }
    }
    for (int k = 0; k < 200; k++) if (a[k].p) GSmemFree(a[k].p);
    EQ(GSmemGetLargestFree(), before);
}

static int s_sum, s_steps[4];
static void count_to(int id, int n, int step, int extra) {
    for (int i = 0; i < n; i++) {
        s_steps[id]++;
        s_sum += step + extra;
        GSthreadSwitch();
    }
}
static void threads(void) {
    boot();
    EQ(GSthreadInit(8), 1);
    GSthread* t[3];
    for (int i = 0; i < 3; i++) {
        t[i] = GSthreadCreate(1, 1, 0x1000, 1, 1, (void*)count_to);
        CHECK(t[i] != nullptr);
        GSthreadSetArgs(t[i], 4, i, i + 2, 10 * i, 1);
    }
    for (int i = 0; i < 6; i++) GSthreadExecuteAll();
    EQ(s_steps[0], 2), EQ(s_steps[1], 3), EQ(s_steps[2], 4);
    EQ(s_sum, 2 * 1 + 3 * 11 + 4 * 21);
    // Stacks of finished threads are given back: thousands fit in 8 MB.
    for (int i = 0; i < 3000; i++) {
        GSthread* g = GSthreadCreate(1, 1, 0x4000, 0, 1, (void*)count_to);
        CHECK(g != nullptr);
        GSthreadSetArgs(g, 4, 3, 1, 0, 0);
        for (int k = 0; k < 3; k++) GSthreadExecuteAll();
        GSthreadClose(g);
    }
    EQ(s_steps[3], 3000);
}

static int s_got;
static u8* s_to;
static void piece(s32 r, GSDVDWork* w) {
    EQ(r, 0x2000);
    s_got += r;
    if (s_got < 0x10000) CHECK(GSdvdReadAsync(w, s_to + s_got, 0x2000, s_got, piece));
}
static void files(void) {
    boot();
    GSthreadInit(8);
    VIInit();
    GSgappInit(16, 4);
    EQ(GSdvdInit(8), 1);
    CHECK(GSdvdOpen("nothing.bin") == nullptr);
    GSDVDWork* w = GSdvdOpen("gsfsys.toc");
    CHECK(w != nullptr);
    EQ(GSdvdGetLength(w), 100);
    u8* b = (u8*)GSmemAllocAlign(0x20000, 32);
    EQ(GSdvdRead(w, b, 128, 0), 128);
    for (u32 i = 0; i < 100; i++) EQ(b[i], fake_byte(1, i));
    GSdvdClose(w);
    w = GSdvdOpen("dir/one.fsys");
    s_to = b;
    CHECK(GSdvdReadAsync(w, b, 0x2000, 0, piece));
    EQ(s_got, 0);
    while (s_got < 0x10000) VIWaitForRetrace();
    for (u32 i = 0; i < 0x10000; i++) if (b[i] != fake_byte(3, i)) EQ(i, -1);
    GSdvdClose(w);
}

static void controller(void) {
    boot();
    VIInit();
    GSinputInit();
    EQ(GSinputOpen(1), 0);
    for (int i = 0; i < 10; i++) VIWaitForRetrace();
    static const struct { u32 key, want; } k[] = {{XD_KEY_A, 0x100}, {XD_KEY_START, 0x1000}, {XD_KEY_L, 0x40}, {XD_KEY_R, 0x20}};
    for (auto& e : k) {
        vh_buttons = {e.key, 0, 0, 0, 0};
        VIWaitForRetrace(), VIWaitForRetrace();
        GSinputReadStart(), GSinputRead(1), GSinputReadEnd();
        u32 pressed = GSinputButtonsPressed(1);
        CHECK(pressed != 0);
        CHECK(pressed & e.want);
        vh_buttons = {};
        VIWaitForRetrace(), VIWaitForRetrace();
        GSinputReadStart(), GSinputRead(1), GSinputReadEnd();
        EQ(GSinputButtonsPressed(1) & e.want, 0);
    }
}

static s32 card_task(s32 kind) {
    memcardSetupTask(kind, 0, 0);
    s32 r = 0;
    for (int i = 0; i < 3000 && r == 0; i++) {
        GSgappUpdate();
        VIWaitForRetrace();
        r = memcardGetTaskResult();
    }
    memcardFinalizeTask();
    return r;
}
static void start_saving(void) {
    boot();
    GSmemInitSysdolAllocator();
    GSthreadInit(8);
    VIInit();
    GSgappInit(16, 4);
    memcardInitialize();
}
static void saving(void) {
    start_saving();
    // First start: the game finds an empty card, asks, and makes its file.
    s32 r = card_task(1);
    EQ(r, 2);
    CHECK(s_questions >= 1);
    CARDStat st;
    static u8 work[CARD_WORKAREA_SIZE] ATTRIBUTE_ALIGN(32);
    EQ(CARDMountAsync(0, work, nullptr, nullptr), 0);
    while ((r = CARDGetResultCode(0)) == -1) VIWaitForRetrace();
    EQ(r, 0);
    CARDFileInfo fi;
    EQ(CARDOpen(0, "PokemonXD", &fi), 0);
    EQ(fi.length, 0x56000);
    CARDGetStatus(0, fi.fileNo, &st);
    EQ(st.iconAddr, 0x40), EQ(st.bannerFormat & 3, 2);
    CARDClose(&fi);
    CARDUnmount(0);
}

// Save through the game's own code, start over with empty memory, load.
static void save_and_load(void) {
    start_saving();
    u8* save = (u8*)savedataBiosGetSavedataBufferPtr();
    savedataBiosSetNowSavedataPtr(save);
    // savedataInit fills in a new game from tables on the disc; zeros do here.
    memset(save, 0, 0x28000);
    u8* box = (u8*)savedataGetStatus(nullptr, 3); // the PC boxes, 25 KB
    static u8 kept[0x6000];
    for (u32 i = 0; i < sizeof kept; i++) kept[i] = box[i] = (u8)(i * 7 + (i >> 8));
    EQ(card_task(1), 2);
    for (int i = 1; i <= 3; i++) {
        EQ(card_task(4), 4);
        EQ(gamedatasaveGetStatus(nullptr, 4), i); // the game counts its saves
        box[0] = kept[0] = (u8)(100 + i);
    }
    EQ(card_task(4), 4);
    memset(save, 0, 0x28000);
    CHECK(card_task(2) > 0);
    EQ(gamedatasaveGetStatus(nullptr, 4), 4);
    box = (u8*)savedataGetStatus(nullptr, 3);
    // A box is 5900 bytes; the two after its name are padding, which the game's
    // copy leaves out.
    for (u32 i = 0; i < sizeof kept; i++)
        if (box[i] != kept[i] && i % 5900 != 18 && i % 5900 != 19) EQ(i, -1);
}

extern const Test t_bare[] = {{"real_main_runs_until_graphics", main_reaches_graphics}, {"real_heaps", heaps},
                              {"real_gsthread", threads}, {"real_gsdvd", files}, {"real_gsinput", controller},
                              {"real_memory_card_setup", saving},
                              {"real_save_and_load", save_and_load}, TEST_LIST_END};
