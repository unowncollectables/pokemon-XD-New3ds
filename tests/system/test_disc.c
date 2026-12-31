/* Disc files from a folder, an .iso and a .ciso, and main.dol. */
#include "../../platform/n3ds/os/xd_internal.h"
#include "fake_disc.h"
#include "host_virtual.h"
#include "test.h"
#include <dolphin/dvd.h>
#include <string.h>

static ATTRIBUTE_ALIGN(32) u8 B[0x11200], B2[0x1000];

static void content(int kind) {
    start_system(kind);
    DVDInit();
    static const struct { const char* p; int e; u32 n; } f[] = {
        {"/gsfsys.toc", 1, 100}, {"dir/one.fsys", 3, 70000}, {"DIR/SUB/two.BIN", 5, 32}, {"empty.dat", 6, 0},
        {"/last.bin", 7, 5000}};
    for (int i = 0; i < 5; i++) {
        DVDFileInfo fi;
        EQ(DVDConvertPathToEntrynum(f[i].p), f[i].e);
        CHECK(DVDOpen(f[i].p, &fi));
        EQ(fi.length, f[i].n);
        u32 n = (f[i].n + 31) & ~31u;
        memset(B, 0xAA, sizeof B);
        EQ(DVDReadPrio(&fi, B, (s32)n, 0, 2), n);
        for (u32 k = 0; k < f[i].n; k++) if (B[k] != fake_byte(f[i].e, k)) EQ(k, -1);
        for (u32 k = f[i].n; k < n; k++) EQ(B[k], 0); /* no filler */
        EQ(B[n], 0xAA);
        DVDClose(&fi);
    }
    DVDFileInfo fi;
    DVDFastOpen(3, &fi);
    EQ(DVDReadPrio(&fi, B, 0x40, 0x7FE4, 2), 0x40); /* across a .ciso block */
    for (u32 k = 0; k < 0x40; k++) EQ(B[k], fake_byte(3, 0x7FE4 + k));
    EQ(DVDConvertPathToEntrynum("dir/none"), -1);
    EQ(DVDConvertPathToEntrynum("dir/one.fsys/x"), -1);
    EQ(DVDConvertPathToEntrynum("dir/one"), -1);
    CHECK(!DVDFastOpen(2, &fi)); /* a folder */
    CHECK(!DVDFastOpen(-1, &fi));
    CHECK(!memcmp(DVDGetCurrentDiskID(), "GXXE01", 6));
}
static void folder(void) { content(DISC_FOLDER); }
static void iso(void) { content(DISC_ISO); }
static void ciso(void) { content(DISC_CISO); }

static int s_order[8], s_results[8], s_n;
static DVDFileInfo F[4];
static void done(s32 r, DVDFileInfo* fi) {
    EQ(OSDisableInterrupts(), 0); /* a cancelled command's callback runs inside DVDCancel */
    s_results[s_n] = r;
    s_order[s_n++] = (int)(fi - F);
}
static void queue_order(void) {
    start_system(DISC_FOLDER);
    for (int i = 0; i < 4; i++) DVDFastOpen(7, &F[i]);
    DVDReadAsyncPrio(&F[0], B, 32, 0, done, 2);
    EQ(s_n, 0); /* never from inside the call */
    DVDReadAsyncPrio(&F[1], B + 32, 32, 0, done, 3);
    DVDReadAsyncPrio(&F[2], B + 64, 32, 0, done, 2);
    DVDReadAsyncPrio(&F[3], B + 96, 32, 0, done, 0);
    EQ(DVDGetCommandBlockStatus(&F[0]), DVD_STATE_BUSY);
    EQ(DVDGetCommandBlockStatus(&F[1]), DVD_STATE_WAITING);
    EQ(DVDGetDriveStatus(), DVD_STATE_BUSY);
    while (s_n < 4) OSGetTick();
    int want[] = {0, 3, 2, 1};
    for (int i = 0; i < 4; i++) EQ(s_order[i], want[i]), EQ(s_results[i], 32);
    EQ(DVDGetDriveStatus(), DVD_STATE_END);
    EQ(DVDGetTransferredSize(&F[1]), 32);
}

/* What GSdvd does: the callback starts the next piece of the same file. */
static u32 s_at;
static void next_piece(s32 r, DVDFileInfo* fi) {
    EQ(r, 0x1000);
    s_at += 0x1000;
    if (s_at < 0x11000) CHECK(DVDReadAsyncPrio(fi, B + s_at, 0x1000, (s32)s_at, next_piece, 2));
}
static void chained(void) {
    start_system(DISC_CISO);
    DVDFastOpen(3, &F[0]);
    DVDReadAsyncPrio(&F[0], B, 0x1000, 0, next_piece, 2);
    while (s_at < 0x11000) OSGetTick();
    for (u32 k = 0; k < 0x11000; k++) if (B[k] != fake_byte(3, k)) EQ(k, -1);
}

static void cancel(void) {
    start_system(DISC_FOLDER);
    for (int i = 0; i < 2; i++) DVDFastOpen(7, &F[i]);
    DVDReadAsyncPrio(&F[0], B, 32, 0, done, 2);
    DVDReadAsyncPrio(&F[1], B2, 32, 0, done, 2);
    EQ(DVDCancel(&F[1]), 0);
    EQ(s_n, 1), EQ(s_order[0], 1), EQ(s_results[0], DVD_RESULT_CANCELED);
    EQ(F[1].state, DVD_STATE_CANCELED);
    DVDClose(&F[0]); /* waits for the running one */
    EQ(s_n, 2), EQ(s_results[1], DVD_RESULT_CANCELED);
    EQ(B2[0], 0);
}

static void read_error(void) {
    start_system(DISC_FOLDER);
    DVDFastOpen(7, &F[0]);
    vh_fail_reads = 1;
    EQ(DVDReadPrio(&F[0], B, 32, 0, 2), DVD_RESULT_FATAL_ERROR);
    EQ(DVDGetDriveStatus(), DVD_STATE_FATAL_ERROR);
}

static void bad_read(s32 len, s32 off, u8* at) {
    start_system(DISC_FOLDER);
    DVDFastOpen(7, &F[0]);
    DVDReadAsyncPrio(&F[0], at, len, off, 0, 2);
}
static void past_end_stops(void) { expect_stop("outside its file"); bad_read(32, 5024, B); }
static void too_long_stops(void) { expect_stop("outside its file"); bad_read(5056, 0, B); }
static void alignment_stops(void) { expect_stop("wrong alignment"); bad_read(32, 0, B + 4); }
static void busy_stops(void) {
    expect_stop("still busy");
    bad_read(32, 0, B);
    DVDReadAsyncPrio(&F[0], B, 32, 0, 0, 2);
}

static void start_with(const char* id) {
    fake_disc(DISC_FOLDER);
    u8* boot = vh_get("game/sys/boot.bin", 0);
    memcpy(boot, id, 6);
    xd_dol_allow_any();
    xd_config c = {.game_dir = "game", .save_dir = "save", .arena_bytes = 0x100000};
    xd_system_init(&c);
}
static void other_region_stops(void) { expect_stop("GXXP01"); start_with("GXXP01"); }
static void no_game_stops(void) {
    expect_stop("sys/boot.bin is missing");
    xd_config c = {.game_dir = "nothing", .save_dir = "save"};
    xd_system_init(&c);
}
static void changed_dol_stops(void) {
    expect_stop("not the original USA one");
    fake_disc(DISC_FOLDER);
    xd_config c = {.game_dir = "game", .save_dir = "save"};
    xd_system_init(&c);
}
/* A table with nonsense in it must stop, never read outside itself. */
static void damaged_table_stops(void) {
    expect_stop("file table is damaged");
    fake_disc(DISC_FOLDER);
    xd_put32(vh_get("game/sys/fst.bin", 0) + 2 * 12 + 8, 1); /* a folder that ends before itself */
    xd_config c = {.game_dir = "game", .save_dir = "save"};
    xd_system_init(&c);
}

static void sha1_known(void) {
    u8 out[20];
    static const u8 abc[20] = {0xa9, 0x99, 0x3e, 0x36, 0x47, 0x06, 0x81, 0x6a, 0xba, 0x3e,
                               0x25, 0x71, 0x78, 0x50, 0xc2, 0x6c, 0x9c, 0xd0, 0xd8, 0x9d};
    static const u8 million[20] = {0x34, 0xaa, 0x97, 0x3c, 0xd4, 0xc4, 0xda, 0xa4, 0xf6, 0x1e,
                                   0xeb, 0x2b, 0xdb, 0xad, 0x27, 0x31, 0x65, 0x34, 0x01, 0x6f};
    xd_sha1((const u8*)"abc", 3, out);
    CHECK(!memcmp(out, abc, 20));
    u8* a = t_alloc(1000000, 8, 0);
    memset(a, 'a', 1000000);
    xd_sha1(a, 1000000, out);
    CHECK(!memcmp(out, million, 20));
}

void* PortXD_GameAddress(u32 a);
u32 PortXD_GameAddressOf(const void* p);
static int s_var;
static void* resolve(u32 a, int is_store) { return a == FAKE_BSS + 8 ? &s_var : is_store ? NULL : NULL; }
static void dol_addresses(void) {
    start_system(DISC_ISO);
    const u8* p = PortXD_GameAddress(FAKE_DATA + 5);
    EQ(*p, 5);
    EQ(PortXD_GameAddressOf(p), FAKE_DATA + 5);
    xd_rel_set_resolver(resolve);
    CHECK(PortXD_GameAddress(FAKE_BSS + 8) == &s_var); /* ours, not the dead copy */
    CHECK(PortXD_GameAddress(0) == NULL);
    EQ(*(u32*)xd_gc_ptr(0x800000F8), 162000000);
}
static void dead_variable_stops(void) {
    start_system(DISC_ISO);
    expect_stop("variable at 80005000, which is not mapped");
    PortXD_GameAddress(FAKE_BSS);
}
static void dead_function_stops(void) {
    start_system(DISC_ISO);
    expect_stop("function at 80003104");
    PortXD_GameAddress(FAKE_TEXT + 4);
}
static void wild_address_stops(void) {
    start_system(DISC_ISO);
    expect_stop("80900000");
    xd_gc_ptr(0x80900000);
}

/* The generated lists, by hand. */
static u32 s_array[4];
const xd_dol_entry xd_dol_map[] = {{FAKE_TEXT + 0x10, 0, (void*)dol_addresses}, {FAKE_BSS + 0x20, 4, &s_var},
                                   {FAKE_BSS + 0x40, 16, s_array}};
const u32 xd_dol_map_count = 3;
const xd_dol_symbol xd_dol_symbols[] = {{"some_table", FAKE_DATA + 0x30, 0x40}};
const u32 xd_dol_symbol_count = 1;
void* PortXD_GetDolTable(const char* name);
static void dol_map(void) {
    start_system(DISC_ISO);
    CHECK(PortXD_GameAddress(FAKE_TEXT + 0x10) == (void*)dol_addresses);
    CHECK(PortXD_GameAddress(FAKE_BSS + 0x20) == &s_var);
    CHECK(PortXD_GameAddress(FAKE_BSS + 0x4C) == &s_array[3]);
    EQ(*(u8*)PortXD_GetDolTable("some_table"), 0x30);
}
static void dol_beside_variable_stops(void) {
    start_system(DISC_ISO);
    expect_stop("variable at 80005024");
    PortXD_GameAddress(FAKE_BSS + 0x24);
}
static void dol_unknown_name_stops(void) {
    start_system(DISC_ISO);
    expect_stop("\"other_table\" is not in the build's list");
    PortXD_GetDolTable("other_table");
}

const Test t_disc[] = {{"disc_folder", folder}, {"disc_iso", iso}, {"disc_ciso", ciso}, {"disc_queue_order", queue_order},
                       {"disc_callback_chains", chained}, {"disc_cancel", cancel}, {"disc_read_error", read_error},
                       {"disc_past_end_stops", past_end_stops}, {"disc_too_long_stops", too_long_stops},
                       {"disc_alignment_stops", alignment_stops}, {"disc_busy_file_stops", busy_stops},
                       {"disc_other_region_stops", other_region_stops}, {"disc_no_game_stops", no_game_stops},
                       {"disc_changed_dol_stops", changed_dol_stops}, {"disc_damaged_table_stops", damaged_table_stops},
                       {"sha1", sha1_known}, {"dol_map", dol_map}, {"dol_beside_variable_stops", dol_beside_variable_stops},
                       {"dol_unknown_name_stops", dol_unknown_name_stops}, {"dol_addresses", dol_addresses}, {"dol_dead_variable_stops", dead_variable_stops},
                       {"dol_dead_function_stops", dead_function_stops}, {"dol_wild_address_stops", wild_address_stops},
                       TEST_LIST_END};
