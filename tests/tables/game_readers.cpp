// The game's own functions read tables that the converter has turned round.
//
// Every number they are given is made up. What they must answer is worked out
// here from the module's bytes as they were before, read as the console would.
// Declarations of the game's functions are written out; no header is needed.
#include "../../platform/n3ds/os/xd_internal.h"
#include "fake_disc.h"
#include "fill.h"
#include "getters.h"
#include "module_maker.h"
#include "test.h"
#include "variables.h"
#include <stdio.h>
#include <string.h>

// ---- the game's variables, at their true places -------------------------------
extern "C" {
#define TABLE(name, size, row) extern void* name; extern u32* name##_number;
#define SINGLE(name, size, row) extern void* name;
#define NO_READER(name) extern void* name; extern u32* name##_number;
#include "../../platform/n3ds/tables/xd_table_list.h"
#undef TABLE
#undef SINGLE
#undef NO_READER
const TestTable test_tables[] = {
#define TABLE(name, size, row) {#name, &name, &name##_number, row, size},
#define SINGLE(name, size, row) {#name, &name, nullptr, row, size},
#define NO_READER(name) {#name, &name, &name##_number, "", 0},
#include "../../platform/n3ds/tables/xd_table_list.h"
    {}};

static u32 console_address(const void* ours) {
    for (u32 i = 0; i < xd_dol_map_count; i++)
        if (xd_dol_map[i].ours == ours) return xd_dol_map[i].address;
    CHECK(!"the address list has this variable");
    return 0;
}
u32 rows_address(int t) { return console_address(test_tables[t].rows); }
u32 number_address(int t) { return console_address(test_tables[t].number); }
int table_named(const char* name) {
    for (int i = 0; test_tables[i].name; i++)
        if (!strcmp(test_tables[i].name, name)) return i;
    CHECK(!"no such table");
    return -1;
}

// ---- the game -------------------------------------------------------------------
void* GSmemInit(void* start, void* end, s32 heaps);
s32 GSmemCreateHeap(void* start, void* end);
s32 GSmemSetCurrentHeap(s32 heap);
void* GSmemAlloc(u32 size);
void GSmemFree(void* p);
void GSflagInit(u32* bits1, u32 num1, u32* bits2, u32 num2, u32* bits3, u32 num3);
u32 GSflagGet(u32 id);
void GSflagSet(u32 id, u32 value);
u8* itemDataBiosGetPtr(u16 index);
u32 itemDataBiosGetName(u8* item);
void* floorDataBiosGetPtr(u32 id);
u32 floorDataBiosGetMainFunc(void* floor);
u32 floorDataBiosGetCharNum(void* floor);
u8* floorDataBiosGetCharInfo(void* floor, u32 index);
s32 floorDataBiosGetPosListData(u32 index, f32* xyz, f32* angle);
u32 floorDataBiosGetSunResID(void* floor);
u32 floorDataBiosGetShadowReciveID(void* floor, u32 index);
s32 floorTresureGetResID(u16 index);
s32 floorEventChangeTresure(u32 index, u16 item, u8 count);
s32 floorEventExecScript(s8 type, u32 arg);
u8* floorSound_SearchTable(u32 floor, u8* start);
u32 esabaGetDigestRate(u32 place);
u32 esabaGetPokemonMax(u16 place);
u8* peopleInfoBiosGetPtr(u32 model);
void* tableResBiosGetResPtr(u32 index);
u32 mballBiosGetSpriteID(u16 id);
s8* pokemonDpFilterDataBiosGetPtr(u16 index);
void soundOpenWave(u32 index);
u8 menuModelGetPokemonAnimationIndexByID(u16 id);
u8 GSsndInit(u32, u32, u32, u32, u32);
u8 GSsndCheckEnv(u32 id);
u8 GSsndCheckStream(u32 id);
u8 GSsndCheckSE(u32 id);

// Put in place of the game's: there is no room, no script engine, no sound here.
static u32 s_floor;
u32 GSfloorGetCurrent(void) { return s_floor; }
static u32 s_script[5], s_scripts;
void floorExecScriptInteger(u32 script, u32 a, u32 b, u32 c, u32 d) {
    u32 v[5] = {script, a, b, c, d};
    memcpy(s_script, v, sizeof v), s_scripts++;
}
void EvlogSet(s8, u32) {}
void scriptSetEventColID(u32) {}
static u32 s_wave[7];
void GSsndOpenWaveDVD(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g) {
    u32 v[7] = {a, b, c, d, e, f, g};
    memcpy(s_wave, v, sizeof v);
}
// The sound library's own calls, as far as starting the game's sound part goes.
static void* s_reverb;
void sndSetHooks(void*) {}
s32 sndInit(u8, u8, u8, u8, u32, u32) { return 0; }
u8 sndAuxCallbackPrepareReverbHI(void* reverb) { return s_reverb = reverb, 1; }
void sndAuxCallbackReverbHI(u8, void*, void*) {}
void sndSetAuxProcessingCallbacks(u8, void*, void*, u8, u32, void*, void*, u8, u32) {}
void sndSetReceiveMessageCallback(void*) {}
void sndMasterVolume(u8, u16, u8, u8) {}
void sndOutputMode(u32) {}
u32 sndStreamAllocEx(...) { static u32 next = 1; return next++; }
void sndStreamDeactivate(u32) {}
void sndVolume(u8, u16, u8) {}
void* GSgappCreate(u32, u32, u32, void*) { return nullptr; }
void GSgappSetName(void*, const char*) {}
void GSlogWrite(const char*, ...) {}
void C_MTXIdentity(f32 m[3][4]) {
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) m[r][c] = r == c;
}
}
void* operator new(size_t n) { return GSmemAlloc(n); }
void* operator new[](size_t n) { return GSmemAlloc(n); }
void operator delete(void* p) noexcept { GSmemFree(p); }
void operator delete[](void* p) noexcept { GSmemFree(p); }
void operator delete(void* p, size_t) noexcept { GSmemFree(p); }
void operator delete[](void* p, size_t) noexcept { GSmemFree(p); }

struct Pokemon {
    u8 bytes[0xC4];
    u16 getPokemonDataId() const;
    bool isLegend() const;
};
struct BINGO_DATA_dd_;
struct bingo_bios {
    u16 getScore(BINGO_DATA_dd_*, u8);
    static u8 getPanelHoseiKind(BINGO_DATA_dd_*, u32);
    u16 getPanelWaza(BINGO_DATA_dd_*, u32);
    u16 getPanelNo(BINGO_DATA_dd_*, u32);
    u8 getPanelTokusei(BINGO_DATA_dd_*, u32);
    static BINGO_DATA_dd_* getStaticSheet();
    static void setStaticNo(u8);
};
struct underTakerBios { static u32 getPlaceMsg(); };
struct GSvec { f32 x, y, z; };
struct WorldMapData;
struct WorldMap {
    u8 bytes[0x4000];
    s32 GetDataNum();
    WorldMapData* SearchData(s32);
    s32 SearchFloorID(u16);
    s32 GetInfoLevel();
    void GetCameraData(s32, GSvec*, f32*, f32*, f32*, f32*);
};
struct pdaMemoList { u16 SortGojyuonDataSet(u16); };
struct CReliveHall { bool isOpen(); };

// ---- the made-up module ----------------------------------------------------------
static u8 *s_file, *s_before;
enum { FLAGS = 2400 };

static u8* field(const char* table, u32 row, u32 at) {
    int t = table_named(table);
    CHECK(row < rows_in[t] && at < test_tables[t].size);
    return mod_at(rows_at[t] + row * test_tables[t].size + at);
}
static void put8(const char* t, u32 row, u32 at, u32 v) { *field(t, row, at) = (u8)v; }
static void put16(const char* t, u32 row, u32 at, u32 v) { xd_put16(field(t, row, at), (u16)v); }
static void put32(const char* t, u32 row, u32 at, u32 v) { xd_put32(field(t, row, at), v); }
/* As the console would have read it from the module's file. */
static u32 was(const char* table, u32 row, u32 at, u32 size) {
    int t = table_named(table);
    const u8* p = s_before + (mod_data(s_file) - s_file) + rows_at[t] + row * test_tables[t].size + at;
    return size == 1 ? *p : size == 2 ? xd_be16(p) : xd_be32(p);
}
static f32 as_float(u32 v) { f32 f; memcpy(&f, &v, 4); return f; }
static u8* row_of(const char* table, u32 row) {
    int t = table_named(table);
    return (u8*)*test_tables[t].rows + row * test_tables[t].size;
}

static void start() {
    start_system(DISC_FOLDER);
    mod_begin(88);
    for (int t = 0; test_tables[t].name; t++)
        if (test_tables[t].size && !special(t)) add_table(t, !strcmp(test_tables[t].name, "flag_data") ? FLAGS : 5 + dice() % 30);
    add_wild(), add_flag_levels();
    // Flags that fit: level 1 to 3, up to 32 bits long.
    for (u32 i = 0; i < FLAGS; i++) {
        u32 length = i % 7 ? 1 + dice() % 32 : 1;
        put8("flag_data", i, 0, (1 + dice() % 3) << 6 | length);
    }
}
static void link() {
    s_file = mod_finish(nullptr, nullptr);
    u8* bss = (u8*)xd_host_alloc(0x1000, 32, XD_MEM_LINEAR);
    s_before = (u8*)xd_host_alloc(mod_file_size(), 32, XD_MEM_LINEAR);
    memcpy(s_before, s_file, mod_file_size());
    CHECK(OSLinkFixed(s_file, bss));
}
static u32 s_bits[3][FLAGS + 8];
static void init_flags() {
    GSflagInit(s_bits[0], FLAGS + 8, s_bits[1], FLAGS + 8, s_bits[2], FLAGS + 8);
}
static u32 mask(u32 bits) { return bits >= 32 ? 0xFFFFFFFF : (1u << bits) - 1; }

// ---- every small reader ------------------------------------------------------------
// Mail 0 is never asked for.
static u32 first_row(const char* function) { return !strncmp(function, "mail", 4); }
static void all_getters() {
    start();
    // Item numbers lead straight to the row of that number here.
    int ids = table_named("item_data_index");
    rows_in[ids] = rows_in[ids] < rows_in[table_named("item_data_prime")] ? rows_in[ids] : rows_in[table_named("item_data_prime")];
    for (u32 i = 0; i < rows_in[ids]; i++) put16("item_data_index", i, 0, i);
    xd_put32(mod_at(number_at[ids]), rows_in[ids]);
    link();
    int tried = 0, exact = 1;
    for (const Getter* g = getters; g->name; g++) {
        int t = table_named(g->table);
        if (!strncmp(g->name, "GSsndCheck", 10)) continue; // needs the sound started, see sounds()
        u32 rows = rows_in[t];
        if (!strncmp(g->name, "itemDB_", 7)) rows = rows_in[ids];
        for (u32 row = first_row(g->name); row < rows; row++) {
            u8* p = row_of(g->table, row);
            u32 a = g->pointer ? (u32)p : row, got;
            long long want;
            if (g->size == 0) {
                got = ((u32(*)(u32, u32))g->call)(a, 0), want = (u32)p;
            } else {
                u32 v = was(g->table, row, (u32)g->at, (u32)g->size);
                // An address is empty in the file; it must come out as it was filled in.
                if (letter(test_tables[t].row, (u32)g->at) == 'a') v = *(u32*)(p + g->at);
                if (g->bits) v = v >> g->shift & mask((u32)g->bits);
                if (g->back_float) {
                    f32 is = ((f32(*)(u32, u32))g->call)(a, (u32)g->index);
                    f32 should = g->is_float ? as_float(v) * g->times : (f32)v;
                    // A random number can be no number at all; then compare nothing but that.
                    int same = should != should ? is != is : is == should || (is - should) / should < 1e-6f;
                    if (!same) t_failed(__FILE__, __LINE__, g->name, row, 0);
                    t_checks++, tried++;
                    continue;
                }
                want = g->is_signed ? (g->size == 1 ? (s8)v : g->size == 2 ? (s16)v : (s32)v) : v;
                if (g->truth) want = v != 0;
                got = ((u32(*)(u32, u32))g->call)(a, (u32)g->index);
                want = (u32)want & mask((u32)g->back_size * 8), got &= mask((u32)g->back_size * 8);
            }
            if (got != (u32)want) {
                char text[200];
                snprintf(text, sizeof text, "%s, row %u of %s: %08X, not %08X", g->name, row, g->table, got, (u32)want);
                t_print(text), t_print("\n"), exact = 0;
                break;
            }
            t_checks++, tried++;
        }
    }
    CHECK(exact), CHECK(tried > 2000);
}

// ---- items and moves through their real way in ----------------------------------------
static void items() {
    start();
    int use = 0;
    extern char menu_recover[] __asm__("menuUseItemRecovery"), menu_ball[] __asm__("menuUseItemBattleBall");
    int t = table_named("item_data_prime");
    for (u32 i = 0; i < rows_in[table_named("item_data_index")]; i++) put16("item_data_index", i, 0, i * 7 % rows_in[t]);
    for (u32 r = 0; r < rows_in[t]; r++)
        for (u32 at = 0x1C; at <= 0x20; at += 4) {
            // Real functions in place of the made-up addresses.
            u32 place = rows_at[t] + r * 0x28 + at;
            if (!mod_has_link(place)) continue;
            mod_unlink(place), use++;
            mod_link_main(place, console_address(at == 0x1C ? menu_recover : menu_ball));
        }
    CHECK(use > 5);
    link();
    u32 count = rows_in[table_named("item_data_index")];
    for (u32 i = 0; i < count; i++) {
        u32 slot = i * 7 % rows_in[t];
        u8* p = itemDataBiosGetPtr((u16)i);
        CHECK(p == row_of("item_data_prime", slot));
        EQ(itemDataBiosGetName(p), was("item_data_prime", slot, 0x10, 4));
        for (u32 at = 0x1C; at <= 0x20; at += 4) {
            u32 f = *(u32*)(p + at);
            CHECK(f == 0 || f == (u32)(at == 0x1C ? menu_recover : menu_ball));
        }
    }
    CHECK(itemDataBiosGetPtr((u16)count) == nullptr);
}

// ---- story flags --------------------------------------------------------------------------
static void flags() {
    start(), link(), init_flags();
    // Written to every flag, then read back: shows that lengths and levels are right.
    static u32 value[FLAGS];
    for (u32 i = 0; i < FLAGS; i++) {
        u32 length = was("flag_data", i, 0, 1) & 0x3F;
        value[i] = (dice() << 16 | dice()) & mask(length);
        GSflagSet(i, value[i]);
    }
    for (u32 i = 0; i < FLAGS; i++) EQ(GSflagGet(i), value[i]);
    // And the places themselves, counted as the console would.
    u32 pos[3] = {};
    for (u32 i = 0; i < FLAGS; i++) {
        u32 b = was("flag_data", i, 0, 1), level = (b >> 6) - 1, length = b & 0x3F, p = pos[level];
        u32 low = s_bits[level][p / 32] >> p % 32, high = p % 32 ? s_bits[level][p / 32 + 1] << (32 - p % 32) : 0;
        EQ((low | high) & mask(length), value[i]);
        pos[level] += length;
    }
}

// A battle's, a story's and a map's worth of lookups that need flags or lists.
static void story_tables() {
    start();
    u32 lengths[8], n = 0;
    for (u32 i = 1; i < FLAGS && n < 8; i++)
        if ((*field("flag_data", i, 0) & 0x3F) == 16) lengths[n++] = i;
    CHECK(n == 8);
    for (u32 at = 0x0C; at < 0x34; at += 4) put32("undertakerdata", 0, at, lengths[(at / 4) % 8]);
    for (u32 k = 0; k < 7; k++) put16("undertakerdata", 0, 0x36 + k * 8, 0x100 + k);
    int legends = (int)rows_in[table_named("legendPokemonData")];
    for (int i = 0; i < legends; i++) put16("legendPokemonData", (u32)i, 0, 300 + i * 3);
    int sorted = (int)rows_in[table_named("pdapokemonsortdata")];
    for (int i = 0; i < sorted; i++) put16("pdapokemonsortdata", (u32)i, 0, 100 + i * 2);
    int anims = (int)rows_in[table_named("pokemon_menu_animation")];
    for (int i = 0; i < anims; i++) put16("pokemon_menu_animation", (u32)i, 2, 1000 + i);
    for (u32 i = 0; i < rows_in[table_named("worldmapXD_data")]; i++) put32("worldmapXD_data", i, 4, i % 3 ? 0 : lengths[i % 8]);
    u32 infos = rows_in[table_named("worldmapXD_msgdata")], etcs = rows_in[table_named("flag_etc")];
    for (u32 i = 0; i < infos; i++) put32("worldmapXD_msgdata", i, 0, i ? i % etcs : 0);
    for (u32 i = 0; i < etcs; i++) put32("flag_etc", i, 8, i * 10);
    put8("flag_data", 0x3C4, 0, 1 << 6 | 12);
    link(), init_flags();

    for (u32 which = 0; which < 8; which++) GSflagSet(lengths[which], 0x104);
    EQ(underTakerBios::getPlaceMsg(), was("undertakerdata", 0, 0x38 + 4 * 8, 4));

    for (int i = 0; i < legends; i++) {
        Pokemon p = {};
        // Where the game keeps the number is its own business: find the byte it reads.
        for (u32 at = 0; at < sizeof p.bytes - 1 && p.getPokemonDataId() != 300 + i * 3; at += 2) {
            memset(p.bytes, 0, sizeof p.bytes);
            *(u16*)(p.bytes + at) = (u16)(300 + i * 3);
        }
        EQ(p.getPokemonDataId(), 300 + i * 3);
        CHECK(p.isLegend());
        for (u32 at = 0; at < sizeof p.bytes; at += 2)
            if (*(u16*)(p.bytes + at)) *(u16*)(p.bytes + at) = 299;
        CHECK(!p.isLegend());
    }
    pdaMemoList list;
    for (int i = 0; i < sorted; i++) EQ(list.SortGojyuonDataSet((u16)(100 + i * 2)), i);
    for (int i = 0; i < anims; i++)
        EQ(menuModelGetPokemonAnimationIndexByID((u16)(1000 + i)), (u8)(was("pokemon_menu_animation", (u32)i, 0, 1) - 1));

    WorldMap& map = *(WorldMap*)xd_host_alloc(sizeof(WorldMap), 32, XD_MEM_LINEAR);
    s32 places = map.GetDataNum();
    EQ(places, rows_in[table_named("worldmapXD_data")]);
    for (s32 i = 0; i < places; i++) {
        CHECK((u8*)map.SearchData(i) == row_of("worldmapXD_data", (u32)i));
        if (i % 3) EQ(map.SearchFloorID((u16)i), (s32)was("worldmapXD_data", (u32)i, 0x1C, 4));
    }
    for (u32 story = 0; story < 400; story += 7) {
        GSflagSet(0x3C4, story);
        s32 level = 0;
        for (u32 i = 0; i < infos; i++) level += was("worldmapXD_msgdata", i, 0, 4) && story >= was("worldmapXD_msgdata", i, 0, 4) * 10;
        EQ(map.GetInfoLevel(), level - 1);
    }
    for (u32 i = 0; i < rows_in[table_named("worldmap_cameradata")]; i++) {
        GSvec at;
        f32 v[4];
        map.GetCameraData((s32)i, &at, &v[0], &v[1], &v[2], &v[3]);
        f32 got[7] = {at.x, at.y, at.z, v[0], v[1], v[2], v[3]};
        for (u32 k = 0; k < 7; k++) {
            u32 bits;
            memcpy(&bits, &got[k], 4);
            u32 want = was("worldmap_cameradata", i, k * 4, 4);
            if ((want & 0x7F800000) != 0x7F800000) EQ(bits, want);
        }
    }
}

// ---- wild Pokemon ---------------------------------------------------------------------------
static void wild_pokemon() {
    static const char* const lists[] = {"esabapokemondata_E1", "esabapokemondata_E2", "esabapokemondata_E3", "esabapokemondata_EX"};
    start();
    u32 flag[4], n = 0;
    for (u32 i = 1; i < FLAGS && n < 4; i++)
        if ((*field("flag_data", i, 0) & 0x3F) == 16) flag[n++] = i;
    for (u32 r = 0; r < 4; r++)
        for (u32 at = 0; at < 0x18; at += 4) put32("esabadata", r, at, flag[r]);
    u32 id = 200;
    for (u32 r = 0; r < 4; r++)
        for (u32 k = 0; k < rows_in[table_named(lists[r])]; k++) put16(lists[r], k, 2, id++);
    link(), init_flags();
    for (u32 r = 0; r < 4; r++) {
        u32 count = rows_in[table_named(lists[r])];
        EQ(esabaGetPokemonMax((u16)r), count);
        for (u32 k = 0; k < count; k++) {
            if (r == 3 && k > 1) break; // the game looks at the first two of this list by themselves
            GSflagSet(flag[r], was(lists[r], k, 2, 2));
            EQ(esabaGetDigestRate(r), was(lists[r], k, 8, 4));
        }
    }
}

// ---- lists that go by the room the player is in ------------------------------------------------
static void in_a_room() {
    start();
    int doors = table_named("floor_door_list"), chests = table_named("floor_tresure_list"), events = table_named("floor_event_list");
    int sounds = table_named("floorsoundTbl"), people = table_named("peopleInfoData"), waves = table_named("snd_wave_data");
    (void)doors;
    s_floor = 77;
    for (u32 i = 0; i < rows_in[chests]; i++) put16("floor_tresure_list", i, 4, i % 3 ? 77 : 5);
    for (u32 i = 0; i < rows_in[events]; i++)
        put8("floor_event_list", i, 0, i), put16("floor_event_list", i, 2, 77), put32("floor_event_list", i, 8, 0x5960000 + i);
    for (u32 i = 0; i < rows_in[sounds]; i++) put16("floorsoundTbl", i, 2, 600 + i);
    for (u32 i = 0; i < rows_in[people]; i++) put32("peopleInfoData", i, 4, 0x1000000 + i);
    for (u32 i = 0; i < rows_in[table_named("floordata")]; i++) put16("floordata", i, 2, 70 + i);
    link();
    u32 seen = 0;
    for (u32 i = 0; i < rows_in[chests]; i++) {
        EQ(floorTresureGetResID((u16)i), 0x7FFF0000 | seen);
        seen += i % 3 != 0;
    }
    EQ(floorEventChangeTresure(2, 0x123, 9), 0);
    EQ(*(u32*)(row_of("floor_tresure_list", 2) + 0x0C), 0x123);
    EQ(floorEventChangeTresure(rows_in[chests], 1, 1), -1);
    for (u32 i = 0; i < rows_in[events]; i++) {
        s_scripts = 0;
        EQ(floorEventExecScript((s8)i, was("floor_event_list", i, 4, 4)), 1);
        EQ(s_scripts, 1);
        for (u32 k = 0; k < 5; k++) EQ(s_script[k], was("floor_event_list", i, 8 + k * 4, 4));
    }
    for (u32 i = 0; i < rows_in[sounds]; i++) CHECK(floorSound_SearchTable(600 + i, nullptr) == row_of("floorsoundTbl", i));
    for (u32 i = 0; i < rows_in[people]; i++) CHECK(peopleInfoBiosGetPtr(0x1000000 + i) == row_of("peopleInfoData", i));
    for (u32 i = 0; i < rows_in[table_named("floordata")]; i++) CHECK(floorDataBiosGetPtr(70 + i) == row_of("floordata", i));
    for (u32 i = 0; i < rows_in[waves]; i++) {
        soundOpenWave(i);
        EQ(s_wave[0], i), EQ(s_wave[1], *(u32*)(row_of("snd_wave_data", i) + 0x14)), EQ(s_wave[2], 0);
        for (u32 k = 0; k < 4; k++) EQ(s_wave[3 + k], was("snd_wave_data", i, 4 + k * 4, 4));
    }
}

static void sounds() {
    start(), link();
    void* low = GSmemInit(OSGetArenaLo(), OSGetArenaHi(), 4);
    GSmemSetCurrentHeap(GSmemCreateHeap(low, OSGetArenaHi()));
    CHECK(GSsndInit(8, 4, 8, 1, 1));
    for (u32 i = 0; i < rows_in[table_named("snd_data")]; i++) {
        u32 b = was("snd_data", i, 2, 1); // the console packs the first name into the top bit
        EQ(GSsndCheckEnv(i), b >> 7), EQ(GSsndCheckStream(i), b >> 6 & 1), EQ(GSsndCheckSE(i), b >> 5 & 1);
    }
    // The first reverb setting went to the library: its six numbers in a row.
    u32 want[6], found = 0;
    for (u32 k = 0; k < 6; k++) want[k] = was("snd_rev_data", 0, k * 4, 4);
    for (u32 at = 0; at < 0x400; at += 4) found += !memcmp((u8*)s_reverb + at, want, sizeof want);
    EQ(found, 1);
}

static void small_ones() {
    start(), link();
    u32 balls = rows_in[table_named("mball_data")], filters = rows_in[table_named("pokemon_dp_filter_data")];
    for (u32 i = 0; i < balls; i++) EQ(mballBiosGetSpriteID((u16)i), was("mball_data", i, 0, 2));
    EQ(mballBiosGetSpriteID((u16)balls), 0);
    for (u32 i = 0; i < filters; i++) EQ(*pokemonDpFilterDataBiosGetPtr((u16)i), (s8)was("pokemon_dp_filter_data", i, 0, 1));
    CHECK(!pokemonDpFilterDataBiosGetPtr((u16)filters));
    for (u32 i = 0; i < rows_in[table_named("table_res")]; i++) {
        // Each was either left empty or pointed at made-up bytes of main.dol, where byte n is n.
        const u8* p = (const u8*)tableResBiosGetResPtr(i);
        if (p) EQ(p[1], (u8)(p[0] + 1));
    }
}

static void battle_bingo() {
    start(), link();
    bingo_bios b;
    for (u32 i = 0; i < rows_in[table_named("bingo_data")]; i++) {
        bingo_bios::setStaticNo((u8)i);
        BINGO_DATA_dd_* s = bingo_bios::getStaticSheet();
        CHECK((u8*)s == row_of("bingo_data", i));
        for (u32 k = 0; k < 10; k++) EQ(b.getScore(s, (u8)k), was("bingo_data", i, 0x10 + k * 2, 2));
        for (u32 k = 0; k < 14; k++) {
            u32 at = 0x24 + k * 10;
            EQ(b.getPanelTokusei(s, k), was("bingo_data", i, at + 1, 1));
            EQ(b.getPanelNo(s, k), was("bingo_data", i, at + 4, 2));
            EQ(b.getPanelWaza(s, k), was("bingo_data", i, at + 6, 2));
            EQ(bingo_bios::getPanelHoseiKind(s, k), was("bingo_data", i, at + 8, 2) >> 12);
        }
    }
}

// ---- a room's own module: its lists hang on the room table -------------------------------------
extern "C" u8 relglobal_unk270[];
static void a_room_arrives() {
    start();
    u32 base = console_address(relglobal_unk270);
    EQ(base, 0x804E8A38u);
    int t = table_named("floordata");
    // Row 3 has three lists, in variables that the room's module fills later.
    for (u32 at = 8; at < 0x18; at += 4) {
        u32 place = rows_at[t] + 3 * 0x40 + at;
        while (mod_has_link(place)) mod_unlink(place);
        mod_link_main(place, base + 0x1000 + at);
    }
    put16("floordata", 3, 2, 555);
    link();
    s_floor = 555;
    void* floor = floorDataBiosGetPtr(555);
    CHECK(floor == row_of("floordata", 3));
    EQ(floorDataBiosGetCharNum(floor), 0); // not here yet

    mod_begin(301);
    u32 people = mod_room(3 * 0x24, 4), people_n = mod_room(4, 4), people_list = mod_room(8, 4);
    for (u32 i = 0; i < 3 * 0x24; i++) *mod_at(people + i) = (u8)(i * 7);
    xd_put32(mod_at(people_n), 3), mod_link(people_list, people_n), mod_link(people_list + 4, people);
    u32 doors = mod_room(2 * 16, 4), doors_n = mod_room(4, 4), doors_list = mod_room(8, 4);
    static const f32 where[2][3] = {{1.5f, -20.25f, 300.0f}, {-4.0f, 0.5f, 77.75f}};
    for (u32 i = 0; i < 2; i++) {
        xd_put16(mod_at(doors + i * 16), (u16)(s16)(i ? -90 : 45));
        for (u32 k = 0; k < 3; k++) { u32 v; memcpy(&v, &where[i][k], 4); xd_put32(mod_at(doors + i * 16 + 4 + k * 4), v); }
    }
    xd_put32(mod_at(doors_n), 2), mod_link(doors_list, doors_n), mod_link(doors_list + 4, doors);
    u32 light = mod_room(0x40, 4);
    for (u32 i = 0; i < 16; i++) xd_put32(mod_at(light + i * 4), 0x1000 + i);
    mod_store(base + 0x1008, light), mod_store(base + 0x100C, people_list), mod_store(base + 0x1010, doors_list);
    u8* bss = (u8*)xd_host_alloc(0x1000, 32, XD_MEM_LINEAR);
    u8* room = mod_finish(nullptr, nullptr);
    CHECK(OSLinkFixed(room, bss));

    EQ(floorDataBiosGetCharNum(floor), 3);
    for (u32 i = 0; i < 3; i++) {
        const u8* c = floorDataBiosGetCharInfo(floor, i);
        for (u32 k = 0; k < 0x24; k++) EQ(c[k], (u8)((i * 0x24 + k) * 7));
    }
    for (u32 i = 0; i < 2; i++) {
        f32 at[3], angle;
        EQ(floorDataBiosGetPosListData(i, at, &angle), 1);
        for (int k = 0; k < 3; k++) CHECK(at[k] == where[i][k]);
        f32 want = 0.017453292f * (i ? -90 : 45);
        CHECK(angle - want < 1e-6f && want - angle < 1e-6f);
    }
    EQ(floorDataBiosGetSunResID(floor), 0x1000);
    EQ(floorDataBiosGetShadowReciveID(floor, 5), 0x1007);
}

extern "C" const Test t_bare[] = {{"all_getters", all_getters}, {"items", items}, {"flags", flags}, {"story_tables", story_tables},
                                  {"wild_pokemon", wild_pokemon}, {"in_a_room", in_a_room}, {"sounds", sounds}, {"battle_bingo", battle_bingo}, {"small_ones", small_ones},
                                  {"a_room_arrives", a_room_arrives}, TEST_LIST_END};
