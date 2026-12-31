/* Drives the game's own save code, for run.py. Built twice from the same decomp
 * checkout: low byte first, as the port is, and high byte first, as the console.
 *
 *   input:  one command byte, a 32-bit seed (low byte first) and, for all but
 *           'f', the 0x56000 bytes of a save file
 *     f  fill everything through the game's own setters, list it, save
 *     l  load, list everything
 *     r  load, then save over the older slot, list everything
 *   output: the list on file 1; on file 3 the save file and the game's memory
 *   for all that is saved
 *
 * No disc and no game data: tables are missing or made up here. A function of
 * another part of the game ends the call that led to it (see missing()). */
#include "room.h"
#include <dolphin/card.h>
#include <dolphin/os.h>

typedef u16 char16;
extern "C" {
long sys3(long n, long a, long b, long c);
__attribute__((returns_twice)) int probe_mark(void* buf); /* setjmp and longjmp, in start_*.S */
[[noreturn]] void probe_back(void* buf);
void* memcpy(void* d, const void* s, size_t n) { for (size_t i = 0; i < n; i++) ((u8*)d)[i] = ((const u8*)s)[i]; return d; }
void* memset(void* d, int v, size_t n) { for (size_t i = 0; i < n; i++) ((u8*)d)[i] = (u8)v; return d; }
void* memmove(void* d, const void* s, size_t n) {
    if (d < s) return memcpy(d, s, n);
    while (n--) ((u8*)d)[n] = ((const u8*)s)[n];
    return d;
}
int memcmp(const void* a, const void* b, size_t n) {
    for (size_t i = 0; i < n; i++) if (((const u8*)a)[i] != ((const u8*)b)[i]) return ((const u8*)a)[i] - ((const u8*)b)[i];
    return 0;
}
int strcmp(const char* a, const char* b) { while (*a && *a == *b) a++, b++; return (u8)*a - (u8)*b; }
char* strcpy(char* d, const char* s) { for (char* p = d; (*p++ = *s++);) {} return d; }
}

/* ---- output -------------------------------------------------------------------------- */

static char s_text[4096];
static u32 s_text_used;
static void write_all(int fd, const void* p, u32 n) {
    for (const u8* b = (const u8*)p; n;) {
        long k = sys3(4, fd, (long)b, (long)n);
        if (k <= 0) sys3(1, 9, 0, 0);
        b += k, n -= (u32)k;
    }
}
static void put(char c) {
    if (s_text_used == sizeof s_text) write_all(1, s_text, s_text_used), s_text_used = 0;
    s_text[s_text_used++] = c;
}
static void put(const char* s) { while (*s) put(*s++); }
static void hex(u32 v, int digits) { while (digits--) put("0123456789abcdef"[v >> (4 * digits) & 15]); }
[[noreturn]] static void leave(int code) {
    write_all(1, s_text, s_text_used);
    for (;;) sys3(1, code, 0, 0);
}
[[noreturn]] static void give_up(const char* why, u32 number = 0) {
    put("STOPPED: "), put(why), put(" "), hex(number, 8), put('\n');
    leave(3);
}

static u32 s_rnd;
static u32 rnd() {
    s_rnd = s_rnd * 1664525u + 1013904223u;
    return s_rnd >> 13 ^ s_rnd << 19;
}

/* Calls of functions and use of tables that are not in this program. */
static u32 s_place[32];
static const char* s_missing;
static int s_can_return;
extern "C" [[noreturn]] __attribute__((used)) void missing(const char* name) {
    s_missing = name;
    if (s_can_return) probe_back(s_place);
    give_up(name);
}
static u32 s_left_out;
#define TRY(call) \
    do { \
        s_can_return = 1; \
        if (!probe_mark(s_place)) { call; } else { s_left_out++, put(" needs "), put(s_missing), put(' '); } \
        s_can_return = 0; \
    } while (0)

/* Every kind of value prints its bits. */
static void show(u8 v) { hex(v, 2); }
static void show(s8 v) { hex((u8)v, 2); }
static void show(bool v) { hex(v, 1); }
static void show(u16 v) { hex(v, 4); }
static void show(s16 v) { hex((u16)v, 4); }
static void show(u32 v) { hex(v, 8); }
static void show(s32 v) { hex((u32)v, 8); }
static void show(u64 v) { hex((u32)(v >> 32), 8), hex((u32)v, 8); }
static void show(f32 v) { u32 b; memcpy(&b, &v, 4), hex(b, 8); }
static void show(f64 v) { union { f64 d; u64 u; } b = {v}; show(b.u); }
static void show_text(const void* name, int most) {
    const u16* p = (const u16*)name;
    for (int i = 0; i < most && p[i]; i++) hex(p[i], 4);
}

static const char* s_what = "";
static int s_index = -1;
static void line(const char* name, int i = -1) {
    put(s_what);
    if (s_index >= 0) hex((u32)s_index, 3);
    put(' '), put(name);
    if (i >= 0) put(' '), hex((u32)i, 2);
    put(": ");
}

struct any_value { /* what a setter is given: random bits of its own type */
    operator u8() { return (u8)rnd(); }
    operator s8() { return (s8)rnd(); }
    operator u16() { return (u16)rnd(); }
    operator s16() { return (s16)rnd(); }
    operator u32() { return rnd(); }
    operator s32() { return (s32)rnd(); }
    operator u64() { u64 hi = rnd(); return hi << 32 | rnd(); }
    operator bool() { return rnd() & 1; }
    operator f64() { return (f64)rnd() * 1.25 + 0.1; }
};
static u16 s_name[12];
static u16* new_name(int most) {
    int n = most - (int)(rnd() % 3);
    for (int i = 0; i < 12; i++) s_name[i] = i < n ? (u16)(0x100 + rnd() % 0xFD00) : 0;
    return s_name;
}

/* The tables of setters and getters, made by run.py from the decomp's sources:
 *   set_pokemon(void*), list_pokemon(void*), and the same for shadow, hero,
 *   game and attest; and the battle rule's struct as the game declares it. */
#include "generated.h"

/* ---- the console around the game --------------------------------------------------------- */

extern "C" {
void* savedataGetStatus(void*, s32);
void savedataBiosSetNowSavedataPtr(void*);
void* savedataBiosGetSavedataBufferPtr();
void memcardInitialize();
void memcardSetupTask(s32, s32, s32);
s32 memcardGetTaskResult();
void memcardFinalizeTask();

static u32 s_heap[0x100000 / 4];
static u32 s_heap_used, s_heap_kept;
void* GSmemAllocAlign(u32 n, u32 a) {
    if (a < 32) a = 32;
    u32 at = ((u32)s_heap + s_heap_used + a - 1) & ~(a - 1);
    s_heap_used = at + n - (u32)s_heap;
    if (s_heap_used > sizeof s_heap) give_up("out of memory");
    return (void*)at;
}
void* GSmemAlloc(u32 n) { return GSmemAllocAlign(n, 32); }
void* GSmemAllocClr(u32 n) { return memset(GSmemAlloc(n), 0, n); }
void GSmemFree(void*) {}
static void (*s_job)(u32, u32);
s32 GSgappCreate(s32, u8, void*, void* f) { s_job = (void (*)(u32, u32))f; return 1; }
void GSgappTerminate(s32) { s_job = 0; }
void GSthreadSwitch() {}
u32 HSD_Rand() { return rnd() & 0xFFFF; }
u8 GSgfxResetDisable() { return 0; }
void GSgfxResetRestore(u8) {}
void GSsndPlay(s32, s32, s32) {}
static s32 s_message; /* the last thing the game told the player */
s32 winMsgOpen(s8, s32 id, bool, bool) { s_message = id; return 0; }
void winMsgClose(bool) {}
s8 menuSubOpenYesNo(u8, s16, s16, s32) { return 0; } /* yes */
void msgctrlSetValue(s32, u32) {}
void GSlogWrite(const char* s, ...) { put("log "), put(s); }
s32 pokecoloGetCountryCode() { return 1; }
bool gbaCommandIsConnected(s32) { return true; }
int __cntlzw(unsigned v) { return v ? __builtin_clz(v) : 32; }
static u32 s_low_memory[0x800]; /* the console's first 8 KB; the game adds part of it up */
void* xd_gc_ptr(u32 a) {
    if (a < 0x80000000u || a >= 0x80002000u) give_up("an address of the console", a);
    s_low_memory[0x700] = 0x01020304;
    return (u8*)s_low_memory + (a & 0x1FFF);
}
u8* PortXD_GetDolTable(const char*) {
    static u8 picture[0x2200];
    for (u32 i = 0; i < sizeof picture; i++) picture[i] = (u8)(i * 7 + (i >> 8));
    return picture;
}
OSTime OSGetTime() { return 0x123456789ll; }
void OSTicksToCalendarTime(OSTime, OSCalendarTime* t) { memset(t, 0, sizeof *t), t->year = 2027, t->mday = 1; }

/* A memory card with one place for one file; every call is done at once. */
static u8 s_file[0x56000];
static int s_there;
static s32 s_last;
static s32 done(s32 r, CARDCallback cb) {
    s_last = r;
    if (cb) cb(0, r);
    return 0;
}
void CARDInit() {}
s32 CARDProbeEx(s32, s32* size, s32* sector) { *size = 16, *sector = 0x2000; return 0; }
s32 CARDMountAsync(s32, void*, CARDCallback, CARDCallback cb) { return done(0, cb); }
s32 CARDCheckAsync(s32, CARDCallback cb) { return done(0, cb); }
s32 CARDUnmount(s32) { return 0; }
s32 CARDFormatAsync(s32, CARDCallback) { give_up("the game wants to format the card"); }
s32 CARDDeleteAsync(s32, const char*, CARDCallback cb) { return done(CARD_RESULT_NOFILE, cb); }
s32 CARDCancel(CARDFileInfo*) { return 0; }
s32 CARDGetResultCode(s32) { return s_last; }
s32 CARDFreeBlocks(s32, s32* bytes, s32* files) { *bytes = 0x100000, *files = 100; return 0; }
s32 CARDGetSerialNo(s32, u64* n) { *n = 0x1122334455667788ull; return 0; }
s32 CARDCreateAsync(s32, const char* name, u32 size, CARDFileInfo* f, CARDCallback cb) {
    if (strcmp(name, "PokemonXD") || size != sizeof s_file) give_up("a file of another name or size");
    s_there = 1, f->chan = 0, f->fileNo = 0, f->offset = 0, f->length = (s32)size;
    return done(0, cb);
}
s32 CARDFastOpen(s32, s32 n, CARDFileInfo* f) {
    if (n || !s_there) return CARD_RESULT_NOFILE;
    f->chan = 0, f->fileNo = 0, f->length = sizeof s_file;
    return 0;
}
s32 CARDClose(CARDFileInfo*) { return 0; }
s32 CARDGetAttributes(s32, s32, u8* a) { *a = 4; return 0; }
s32 CARDSetAttributesAsync(s32, s32, u8, CARDCallback cb) { return done(0, cb); }
s32 CARDSetStatusAsync(s32, s32, CARDStat*, CARDCallback cb) { return done(0, cb); }
s32 CARDGetStatus(s32, s32, CARDStat* s) {
    memset(s, 0, sizeof *s);
    memcpy(s->fileName, "PokemonXD", 9), memcpy(s->gameName, "GXXE", 4), memcpy(s->company, "01", 2);
    s->length = sizeof s_file, s->iconAddr = 0x40;
    return 0;
}
static void check_range(s32 length, s32 offset, s32 unit) {
    if (length % unit || offset % unit || offset < 0 || offset + length > (s32)sizeof s_file) give_up("a bad range");
}
s32 CARDReadAsync(CARDFileInfo*, void* p, s32 n, s32 at, CARDCallback cb) {
    check_range(n, at, 0x200);
    memcpy(p, s_file + at, (u32)n);
    return done(0, cb);
}
s32 CARDWriteAsync(CARDFileInfo*, const void* p, s32 n, s32 at, CARDCallback cb) {
    check_range(n, at, 0x2000);
    memcpy(s_file + at, p, (u32)n);
    return done(0, cb);
}

static f32 s_where[3];
void heroMoveGetHeroPos(f32* v) { for (int i = 0; i < 3; i++) v[i] = s_where[i]; }
void heroMoveGetHeroRot(f32* v) { v[0] = v[2] = 0, v[1] = 77.5f; }
}
void* operator new(size_t n) { return GSmemAllocClr((u32)n); }
void* operator new[](size_t n) { return GSmemAllocClr((u32)n); }
void operator delete(void*) {}
void operator delete[](void*) {}
void operator delete(void*, size_t) {}
void operator delete[](void*, size_t) {}
extern "C" {
void* room_script();
u32 probe_rnd() { return rnd(); }
f32 probe_float() { return (f32)((s32)rnd() >> 8) * 0.0078125f; }
void probe_line(const char* name, int i) { put('\n'), line(name, i); }
void probe_show(u32 v) { show(v), put(' '); }
void probe_show_float(f32 v) { show(v), put(' '); }
}

static s32 card_task(s32 kind) {
    s_heap_used = s_heap_kept;
    memcardSetupTask(kind, 0, 0);
    s32 r = 0;
    for (int i = 0; i < 3000 && !r; i++) {
        if (s_job) s_job(0, 0);
        r = memcardGetTaskResult();
    }
    memcardFinalizeTask();
    return r;
}

/* ---- all that is saved, filled and listed -------------------------------------------------- */

struct Pokemon;
struct Hero;
extern "C" {
struct ITEM;
void* heroBiosGetPokemonPtr(void*, u16);
void heroBiosSetNamePtr(void*, const u16*);
u16* heroBiosGetNamePtr(void*);
void heroBiosSetPokedoru(void*, s32);
void heroBiosSetPokecoupon(void*, s32);
void heroBiosSetPokecouponAll(void*, s32);
void heroBiosSetHizukiNamePtr(void*, const u16*);
u16* heroBiosGetHizukiNamePtr(void*);
void* heroBiosGetItemNormalPtr(void*, u16);
void* heroBiosGetExtraItemPtr(void*, u16);
void* heroBiosGetItemBallPtr(void*, u16);
void* heroBiosGetItemSkillPtr(void*, u16);
void* heroBiosGetItemSeedPtr(void*, u16);
void* heroBiosGetItemKoronPtr(void*, u16);
void* heroBiosGetHizukiItemPtr(void*, u16);
void* pcboxGetItem(void*, s16);
void* pcboxGetPokemonBoxName(void*, s8);
s32 pcboxSetPokemonBoxName(void*, s8, u16*);
void itemSetStatus(void*, u16, u16, u16, s32);
u32 itemGetStatus(void*, u16, u16, u16);
void pokemonBiosSetNicknamePtr(void*, void*);
void* pokemonBiosGetNicknamePtr(void*);
void pokemonBiosSetNicknameOrgPtr(void*, void*);
void* pokemonBiosGetNicknameOrgPtr(void*);
void pokemonBiosSetCatchTrainerNamePtr(void*, void*);
void* pokemonBiosGetCatchTrainerNamePtr(void*);
void pokemonBiosSetDarkpokemonDataId(void*, u16);
void pokemonBiosSetPokemonWazaDataId(void*, u32, u32);
void pokemonBiosSetPokemonWazaPp(void*, u32, u8);
void pokemonBiosSetPokemonWazaPpCount(void*, u32, u8);
void* pokemonBiosGetAttest(void*);
void* gamedataBiosGetGamedataAtttestPtr(void*);
void* gamedatasaveBiosGetPtr(void*);
void gamedatasaveBiosSetSavecount(void*, u32);
u8* sodateyaGetPokemonPtr(void*);
s32 sodateyaGetPokemonLevelUpValue();
void memoDataSet(void*, void*);
void memoDataSetPokemonID(void*, u16);
u32 memoDataSetMemoFlag(void*);
u16 memoDataGetPokemonID(void*, u16);
u16 memoDataGetCount(void*);
u32 memoDataGetPokemonRndFromID(void*, u16);
u32 memoDataGetPokemonTrainerRndFromID(void*, u16);
int mailAddMailbox(int);
u32 mailGetOpenFlag(int);
u8 mailGetSortMode();
u16 mailGetSendCnt();
s32 mailGetMailIDInMailbox(int);
u32 mailGetNbMailInMailbox();
int mailChkReceiveMail(int);
void GSflagInit(u32*, u32, u32*, u32, u32*, u32);
u32 GSflagGet(u32);
void GSflagSet(u32, u32);
s32 savedataGetBattleDiskSellOut(u32);
void exribbonSetNo(u32, u8);
u8 exribbonGetNo(u32);
u32 gamedataBiosGetFlag(void*, u16, u16);
void gamedataBiosSetZukanFLag(void*, u16, u16);
void* gamedatasaveBiosGetplaydata(void*);
void menuCBBios_RuleEditSaveON(u8);
void menuCBBios_CurrentlyWorkingToolBattleSet(s8);
u8 menuCBBios_CurrentlyWorkingToolBattle();
void* stage_dancer(void*, s32) __asm__("_ZN12CReliveStage16getDancerPointerEi");
void* stage_visitor(void*) __asm__("_ZN12CReliveStage17getVisitorPointerEv");
bool stage_bonus(void*) __asm__("_ZN12CReliveStage10isBonusGetEv");
void* hall_stage(void*, s32) __asm__("_ZN11CReliveHall8getStageEi");
void hero_restart(const void*, f32*, s16*) __asm__("_ZNK4Hero13getRestertPosEP5GSvecRs");
u16 hero_quantity(void*, u16) __asm__("_ZN4Hero12itemQuantityEt");
void* pc_pokemon(void*, s8, s8) __asm__("_ZN5PCBOX10getPokemonEaa");
void sell_out(u32) __asm__("savedataSetBattleDiskSellOut");
void shadow_set_name(void*, const u16*) __asm__("_ZN11DarkPokemon14setTrainerNameEPKt");
const u16* shadow_name(const void*) __asm__("_ZNK11DarkPokemon14getTrainerNameEv");
void shadow_set_place(void*, s32, u8) __asm__("_ZN11DarkPokemon8setPlaceE16darkPokemonWhereh");
void shadow_place(const void*, s32*, u8*) __asm__("_ZNK11DarkPokemon8getPlaceER16darkPokemonWhereRh");
void shadow_set_status(void*, s32) __asm__("_ZN11DarkPokemon9setStatusE17darkPokemonStatus");
void shadow_set_from(void*, s32) __asm__("_ZN11DarkPokemon16setSnatchFromWhoE20darkPokemonSnatchWho");
s32 shadow_from(const void*) __asm__("_ZNK11DarkPokemon16getSnatchFromWhoEv");

/* Made-up tables the code above needs. */
struct FlagEntry { u8 bits, unknown; u16 pos; s16 next; }; /* the game packs level and length into bits */
enum { FLAGS = 1200 };
static FlagEntry s_flags[FLAGS];
extern FlagEntry* const flag_data = s_flags;
static u32 s_flag_count = FLAGS;
extern u32* const flag_data_number = &s_flag_count;
static u32 s_levels[4][2];
extern void* const flag_level = s_levels;
static u32 s_mails[0x40][8];
extern void* const mailData = s_mails;
static u32 s_mail_count = 0x3F;
extern u32* const mailData_number = &s_mail_count;
void mailMainInit() {}
/* switches of the PC port, off */
s32 PortXD_IsXG() { return 0; }
u32 gc_size_note(u32 pc, u32) { return pc; }
void make_vector(void*) __asm__("_ZN5GSvecC1Ev");
void make_vector(void*) {}
s32 (*PortXD_StatusTurns)(u16, s32, void*) = 0;
u32 wazaGetMaxPP(u16, u8) { return 63; }
u32 wazaDataBiosGetPp(void*) { return 40; }
void* wazaDataBiosGetPtr(u16) { return s_mails; }
s32 PortXD_TextIsJapanese() { return 0; }
u32 deckGetDarkPokemonSize() { return 128; }
void* deckGetDeckDarkPokemon(u32 id) { return id && id < 128 ? s_mails : 0; }
u16 shadow_start(const void*) __asm__("_ZNK15DeckDarkPokemon16getInitDarkPointEv");
u16 shadow_start(const void*) { return 4000; }
}

enum { POKEMON = 0xC4 };
static void* part(s32 kind) { return savedataGetStatus(0, kind); }

static void fill_pokemon(void* p) {
    set_pokemon(p);
    set_attest(pokemonBiosGetAttest(p));
    pokemonBiosSetNicknamePtr(p, new_name(10));
    pokemonBiosSetNicknameOrgPtr(p, new_name(10));
    pokemonBiosSetCatchTrainerNamePtr(p, new_name(10));
    pokemonBiosSetDarkpokemonDataId(p, 0); /* the game hides some moves of a Shadow Pokemon, even from its own setters */
    for (u32 i = 0; i < 4; i++) {
        pokemonBiosSetPokemonWazaDataId(p, i, rnd() & 0xFFFF);
        pokemonBiosSetPokemonWazaPp(p, i, (u8)(rnd() % 40)), pokemonBiosSetPokemonWazaPpCount(p, i, (u8)(rnd() % 4));
    }
    u32 kind = rnd() % 3; /* an ordinary one, one from the list, or a number the game doesn't know */
    if (kind < 2) pokemonBiosSetDarkpokemonDataId(p, (u16)(kind ? 1 + rnd() % 127 : 0));
}
static void tell_pokemon(const char* what, int index, void* p) {
    s_what = what, s_index = index;
    if (!p) {
        line("nothing there"), put('\n');
        return;
    }
    list_pokemon(p);
    list_attest(pokemonBiosGetAttest(p));
    line("nickname"), show_text(pokemonBiosGetNicknamePtr(p), 11), put('\n');
    line("original name"), show_text(pokemonBiosGetNicknameOrgPtr(p), 11), put('\n');
    line("trainer"), show_text(pokemonBiosGetCatchTrainerNamePtr(p), 11), put('\n');
}
static void fill_item(void* item) {
    itemSetStatus(item, 0, 0x1B, 0, (s32)(rnd() & 0xFFFF));
    itemSetStatus(item, 0, 0x1C, 0, (s32)(rnd() & 0xFFFF));
}
static void tell_item(const char* what, int index, void* item) {
    s_what = what, s_index = index;
    line("id and number"), hex(itemGetStatus(item, 0, 0x1B, 0), 8), put(' '), hex(itemGetStatus(item, 0, 0x1C, 0), 8), put('\n');
}
static const struct { const char* name; void* (*at)(void*, u16); int n; } k_pockets[] = {
    {"item", heroBiosGetItemNormalPtr, 30}, {"key item", heroBiosGetExtraItemPtr, 43}, {"ball", heroBiosGetItemBallPtr, 16},
    {"machine", heroBiosGetItemSkillPtr, 64}, {"berry", heroBiosGetItemSeedPtr, 46}, {"cologne", heroBiosGetItemKoronPtr, 3},
    {"partner's item", heroBiosGetHizukiItemPtr, 10}};

static void set_up() {
    memcardInitialize();
    savedataBiosSetNowSavedataPtr(savedataBiosGetSavedataBufferPtr());
    memset(part(0), 0, 0x27FD0);
    for (int i = 0; i < FLAGS; i++) {
        /* 32, 128 and 1536 bytes; the last word of each has to stay free */
        int level = i < 100 ? 1 : i < 220 ? 2 : 3;
        int length = i % 3 ? 1 : 1 + i % (level == 1 ? 3 : level == 2 ? 17 : 23);
        s_flags[i].bits = PROBE_FLAG_BITS(level, length);
    }
    room_floor_start();
    s_heap_kept = s_heap_used;
    GSflagInit((u32*)part(4), 8, (u32*)part(5), 0x20, (u32*)part(6), 0x180);
}

static void fill() {
    set_up();
    set_game(gamedatasaveBiosGetPtr(part(1)));
    gamedatasaveBiosSetSavecount(gamedatasaveBiosGetPtr(part(1)), 0); /* a new game: the first save makes a slot */
    set_attest(gamedataBiosGetGamedataAtttestPtr(part(1)));
    for (u16 i = 0; i < 16; i++) gamedataBiosSetZukanFLag(gamedatasaveBiosGetplaydata(part(1)), i, rnd() & 1);

    void* hero = part(2);
    set_hero(hero);
    heroBiosSetPokedoru(hero, 1234567), heroBiosSetPokecoupon(hero, 7654321), heroBiosSetPokecouponAll(hero, 8765432);
    heroBiosSetNamePtr(hero, new_name(10));
    heroBiosSetHizukiNamePtr(hero, new_name(10));
    for (auto& e : k_pockets) for (u16 i = 0; i < e.n; i++) fill_item(e.at(hero, i));
    for (int i = 0; i < 60; i++) fill_item((u8*)hero + 0x7F0 + 4 * i); /* the CDs; the game reads them below */
    for (u16 i = 0; i < 6; i++) fill_pokemon(heroBiosGetPokemonPtr(hero, i));
    for (int i = 0; i < 3; i++) s_where[i] = probe_float();

    for (int b = 0; b < 8; b++) {
        pcboxSetPokemonBoxName(0, (s8)b, new_name(8));
        for (int i = 0; i < 30; i++) fill_pokemon(pc_pokemon(part(3), (s8)b, (s8)i));
    }
    for (s16 i = 0; i < 235; i++) fill_item(pcboxGetItem(0, i));
    DECLARED_PC(part(3))->lastViewBox = (s32)rnd();

    for (int i = 0; i < 26; i++) mailAddMailbox(1 + i * 2);
    for (int i = 0; i < 4; i++) DECLARED_MAIL(part(10))->unread[i] = (u8)rnd();
    DECLARED_MAIL(part(10))->sortMode = (u8)rnd(), DECLARED_MAIL(part(10))->sendCnt = (u16)rnd();
    DECLARED_DAYCARE(part(11))->active = 1, DECLARED_DAYCARE(part(11))->level = (u8)rnd();
    DECLARED_DAYCARE(part(11))->steps = (u16)rnd(), DECLARED_DAYCARE(part(11))->dp = (s32)rnd();
    fill_pokemon(sodateyaGetPokemonPtr(0));

    static u8 one[0xC8];
    for (int i = 0; i < 400; i++) { fill_pokemon(one), memoDataSet(0, one); }
    memoDataSetMemoFlag(0);
    for (int i = 0; i < 60; i++) memoDataSetPokemonID(0, (u16)(rnd() & 0x3FFF));

    menuCBBios_RuleEditSaveON(1);
    for (int i = 0; i < 6; i++) set_rule((u8*)part(14) + 0x90 * i);
    menuCBBios_CurrentlyWorkingToolBattleSet((s8)rnd());

    for (int i = 0; i < 128; i++) {
        void* s = (u8*)part(15) + 0x48 * i;
        shadow_set_status(s, 1 + (s32)(rnd() % 4));
        set_shadow(s);
        shadow_set_name(s, new_name(10));
        shadow_set_place(s, 1 + (s32)(rnd() % 6), (u8)(rnd() % 30));
        shadow_set_from(s, (s32)(rnd() % 3));
    }
    for (u32 i = 0; i < FLAGS; i++) GSflagSet(i, rnd() & PROBE_FLAG_MASK(s_flags[i].bits));
    for (u32 i = 0; i < 60; i++) if (rnd() & 1) sell_out(i);
    for (int i = 0; i < 2; i++) ((u32*)part(0x1B))[i] = rnd();
    for (u32 i = 0; i < 11; i++) exribbonSetNo(i, (u8)rnd());
    for (int i = 0; i < 9; i++) {
        void* stage = hall_stage(part(21), i);
        for (int k = 0; k < 5; k++) fill_pokemon((u8*)stage + POKEMON * k); /* the getters hide empty places */
        ((u8*)stage)[0x3D4] = (u8)(rnd() & 1);
    }
    room_people_fill(), room_camera_fill(), room_colsys_fill(), room_script_fill(room_script());
}

static void tell() {
    s_what = "game", s_index = -1;
    list_game(gamedatasaveBiosGetPtr(part(1)));
    list_attest(gamedataBiosGetGamedataAtttestPtr(part(1)));
    for (u16 i = 0; i < 16; i++) line("flag", i), show((bool)gamedataBiosGetFlag(0, 0xE, i)), put('\n');

    void* hero = part(2);
    s_what = "player";
    list_hero(hero);
    line("name"), show_text(heroBiosGetNamePtr(hero), 11), put('\n');
    line("partner"), show_text(heroBiosGetHizukiNamePtr(hero), 11), put('\n');
    f32 v[3];
    s16 turn;
    hero_restart(hero, v, &turn);
    for (int i = 0; i < 3; i++) line("position", i), show(v[i]), put('\n');
    line("turned"), show(turn), put('\n');
    for (auto& e : k_pockets) for (u16 i = 0; i < e.n; i++) tell_item(e.name, i, e.at(hero, i));
    for (int i = 0; i < 60; i++) tell_item("CD", i, (u8*)hero + 0x7F0 + 4 * i);
    for (u16 i = 0; i < 6; i++) tell_pokemon("party", i, heroBiosGetPokemonPtr(hero, i));

    s_what = "PC", s_index = -1;
    line("box last seen"), show(DECLARED_PC(part(3))->lastViewBox), put('\n');
    for (int b = 0; b < 8; b++) {
        s_what = "PC", s_index = -1;
        line("box name", b), show_text(pcboxGetPokemonBoxName(0, (s8)b), 9), put('\n');
        for (int i = 0; i < 30; i++) tell_pokemon("PC", b * 30 + i, pc_pokemon(part(3), (s8)b, (s8)i));
    }
    for (s16 i = 0; i < 235; i++) tell_item("PC item", i, pcboxGetItem(0, i));

    s_what = "mail", s_index = -1;
    line("count"), show(mailGetNbMailInMailbox()), put('\n');
    line("sent"), show(mailGetSendCnt()), put('\n');
    line("sorting"), show(mailGetSortMode()), put('\n');
    for (int i = 0; i < 32; i++) line("id", i), show(mailGetMailIDInMailbox(i)), put('\n');
    for (int i = 0; i < 0x3F; i++) line("open, received", i), show(mailGetOpenFlag(i)), show(mailChkReceiveMail(i)), put('\n');
    line("raw ids");
    for (int i = 0; i < 32; i++) show(DECLARED_MAIL(part(10))->ids[i]);
    put('\n');

    s_what = "day care";
    line("levels gained"), show(sodateyaGetPokemonLevelUpValue()), put('\n');
    line("in use"), show(DECLARED_DAYCARE(part(11))->active), put('\n');
    line("steps"), show(DECLARED_DAYCARE(part(11))->steps), put('\n');
    line("value"), show(DECLARED_DAYCARE(part(11))->dp), put('\n');
    tell_pokemon("day care", 0, sodateyaGetPokemonPtr(0));

    s_what = "memo", s_index = -1;
    line("count"), show(memoDataGetCount(0)), put('\n');
    for (u16 i = 0; i < 500; i++) {
        u16 id = memoDataGetPokemonID(0, i);
        line("entry", i), show(id), put(' '), show(memoDataGetPokemonRndFromID(0, id & 0x3FFF)), put(' ');
        show(memoDataGetPokemonTrainerRndFromID(0, id & 0x3FFF)), put('\n');
    }

    for (int i = 0; i < 6; i++) s_what = "rule", s_index = i, list_rule((u8*)part(14) + 0x90 * i);
    line("battle in progress"), show(menuCBBios_CurrentlyWorkingToolBattle()), put('\n');

    for (int i = 0; i < 128; i++) {
        void* s = (u8*)part(15) + 0x48 * i;
        s_what = "shadow", s_index = i;
        list_shadow(s);
        line("trainer"), show_text(shadow_name(s), 11), put('\n');
        s32 place = -1;
        u8 which = 0;
        shadow_place(s, &place, &which);
        line("place"), show(place), show(which), put('\n');
        line("from"), show(shadow_from(s)), put('\n');
    }

    s_what = "flags", s_index = -1;
    for (u32 i = 0; i < FLAGS; i++) line("flag", (int)i), show(GSflagGet(i)), put('\n');
    for (u32 i = 0; i < 64; i++) line("sold out", (int)i), show(savedataGetBattleDiskSellOut(i)), put('\n');
    for (int i = 0; i < 2; i++) line("bingo", i), show(((u32*)part(0x1B))[i]), put('\n');
    s_what = "ribbon";
    for (u32 i = 0; i < 11; i++) line("number", (int)i), show(exribbonGetNo(i)), put('\n');
    for (int i = 0; i < 9; i++) {
        void* stage = hall_stage(part(21), i);
        for (int k = 0; k < 4; k++) tell_pokemon("chamber", i * 5 + k, stage_dancer(stage, k));
        tell_pokemon("chamber", i * 5 + 4, stage_visitor(stage));
        s_what = "chamber", s_index = i;
        line("bonus, just purified"), show(stage_bonus(stage)), show(((u8*)stage)[0x3D4]), put('\n');
    }
    s_what = "room", s_index = -1;
    room_people_list(), room_camera_list(), room_colsys_list(), room_floor_list();
    put('\n');
}

static u32 read_all(void* p, u32 n) {
    u32 got = 0;
    while (got < n) {
        long k = sys3(3, 0, (long)((u8*)p + got), (long)(n - got));
        if (k <= 0) break;
        got += (u32)k;
    }
    return got;
}

extern "C" [[noreturn]] void probe_main() {
    extern void (*__init_array_start[])(void), (*__init_array_end[])(void);
    for (void (**f)(void) = __init_array_start; f < __init_array_end; f++) (*f)();
    u8 head[5];
    if (read_all(head, 5) != 5) give_up("no input");
    s_rnd = head[1] | head[2] << 8 | head[3] << 16 | (u32)head[4] << 24;
    if (head[0] == 'f') {
        fill();
        /* First the file, then saves into both slots. */
        s32 r = card_task(1);
        if (r != 2) give_up("the file was not made; the game shows message", (u32)s_message);
    } else {
        s_there = 1;
        if (read_all(s_file, sizeof s_file) != sizeof s_file) give_up("short input");
        set_up();
        s32 r = card_task(2);
        if (r != 3) put("load gives "), show(r), put('\n');
        room_floor_load();
    }
    if (head[0] != 'l') {
        put('\n');
        for (int i = 0; i < (head[0] == 'f' ? 2 : 1); i++)
            if (card_task(4) != 4) give_up("the game could not save and shows message", (u32)s_message);
    }
    tell();
    put("calls that need another part: "), show(s_left_out), put('\n');
    write_all(3, s_file, sizeof s_file);
    write_all(3, part(0), 0x27FD0);
    leave(0);
}
