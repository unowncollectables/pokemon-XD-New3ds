/* The memory card, the way XD's save code uses it, then with the power cut at
 * every possible point. */
#include "../../platform/n3ds/os/xd_internal.h"
#include "../../platform/n3ds/card/card_fs.h"
#include "fake_disc.h"
#include "host_virtual.h"
#include "test.h"
#include <dolphin/card.h>
#include <string.h>

#define CARD_FILE "save/MemoryCardA.USA.raw"
#define SAVE_SIZE 0x56000
static ATTRIBUTE_ALIGN(32) u8 W[CARD_WORKAREA_SIZE], D[SAVE_SIZE], E[SAVE_SIZE];

static s32 wait(s32 r) {
    if (r < 0) return r;
    while ((r = CARDGetResultCode(0)) == CARD_RESULT_BUSY) OSYieldThread();
    return r;
}
static int s_called;
static void called(s32 chan, s32 r) { EQ(chan, 0); CHECK(xd_in_irq()); s_called++; (void)r; }
static void fill(int seed) { for (u32 i = 0; i < SAVE_SIZE; i++) D[i] = (u8)(i * 31 + (i >> 9) + seed); }

static void mount(void) {
    s32 size, sector;
    CARDInit();
    EQ(CARDProbeEx(0, &size, &sector), 0);
    EQ(size, 16), EQ(sector, 0x2000);
    EQ(CARDProbeEx(1, &size, &sector), CARD_RESULT_NOCARD);
    s_called = 0;
    EQ(CARDMountAsync(0, W, 0, called), 0);
    EQ(s_called, 0);
    EQ(CARDGetResultCode(0), CARD_RESULT_BUSY);
    EQ(wait(0), 0);
    EQ(s_called, 1);
    EQ(wait(CARDCheckAsync(0, 0)), 0);
}
static CARDFileInfo I;
static void create_save(void) {
    EQ(CARDOpen(0, "PokemonXD", &I), CARD_RESULT_NOFILE);
    EQ(wait(CARDCreateAsync(0, "PokemonXD", SAVE_SIZE, &I, 0)), 0);
    CARDStat st;
    EQ(CARDGetStatus(0, I.fileNo, &st), 0);
    st.bannerFormat = 2, st.iconAddr = 0x40, st.commentAddr = 0, st.iconFormat = 0x5, st.iconSpeed = 0xF;
    EQ(wait(CARDSetStatusAsync(0, I.fileNo, &st, 0)), 0);
    u8 a;
    EQ(CARDGetAttributes(0, I.fileNo, &a), 0);
    EQ(wait(CARDSetAttributesAsync(0, I.fileNo, (u8)(a | 0x18), 0)), 0);
    EQ(CARDGetAttributes(0, I.fileNo, &a), 0);
    EQ(a, 0x1C);
}

static void whole_life(void) {
    start_system(DISC_FOLDER);
    u32 size;
    CHECK(vh_get(CARD_FILE, &size) != NULL);
    EQ(size, 0x200000);
    mount();
    s32 bytes, files;
    EQ(CARDFreeBlocks(0, &bytes, &files), 0);
    EQ(bytes, 251 * 0x2000), EQ(files, 127);
    u64 serial, serial2;
    EQ(CARDGetSerialNo(0, &serial), 0);
    CHECK(serial != 0);
    create_save();
    EQ(CARDFreeBlocks(0, &bytes, &files), 0);
    EQ(bytes, (251 - 43) * 0x2000), EQ(files, 126);
    fill(1);
    EQ(CARDWriteAsync(&I, D, SAVE_SIZE, 0, 0), 0);
    EQ(CARDReadAsync(&I, E, 0x2000, 0, 0), CARD_RESULT_BUSY); /* one at a time */
    EQ(wait(0), 0);
    EQ(CARDGetXferredBytes(0), SAVE_SIZE + 0x2000);
    EQ(CARDClose(&I), 0);
    EQ(CARDUnmount(0), 0);
    EQ(CARDGetResultCode(0), CARD_RESULT_NOCARD);

    mount(); /* the next start */
    EQ(CARDGetSerialNo(0, &serial2), 0);
    CHECK(serial == serial2);
    EQ(CARDOpen(0, "PokemonXD", &I), 0);
    EQ(I.length, SAVE_SIZE);
    EQ(wait(CARDReadAsync(&I, E, SAVE_SIZE, 0, 0)), 0);
    CHECK(!memcmp(D, E, SAVE_SIZE));
    EQ(wait(CARDReadAsync(&I, E, 0x400, 0x5E00, 0)), 0); /* across blocks */
    CHECK(!memcmp(D + 0x5E00, E, 0x400));
    CARDStat st;
    CARDGetStatus(0, I.fileNo, &st);
    CHECK(!memcmp(st.gameName, "GXXE01", 6));
    EQ(st.iconAddr, 0x40), EQ(st.offsetBanner, 0x40), EQ(st.offsetIcon[0], 0x1840), EQ(st.offsetIconTlut, 0x2040);
    EQ(wait(CARDDeleteAsync(0, "PokemonXD", 0)), 0);
    EQ(CARDFreeBlocks(0, &bytes, &files), 0);
    EQ(bytes, 251 * 0x2000);
    EQ(CARDOpen(0, "PokemonXD", &I), CARD_RESULT_NOFILE);
}

/* Every kind of banner and icon, against places added up by hand. */
static void pictures(void) {
    start_system(DISC_FOLDER);
    mount();
    create_save();
    enum { NONE = 0xFFFFFFFFu };
    static const struct {
        u32 at, banner, icons, want_banner, want_colours, want_icon[3], want_icon_colours, want_data;
    } k[] = {
        {0x40, 0, 0, NONE, NONE, {NONE, NONE, NONE}, NONE, 0x40},
        {0x40, 1, 0x1, 0x40, 0xC40, {0xE40, NONE, NONE}, 0x1240, 0x1440},
        {0x40, 2, 0x2, 0x40, NONE, {0x1840, NONE, NONE}, NONE, 0x2040},
        {0, 2, 0x19, 0, NONE, {0x1800, 0x1C00, 0x2400}, 0x2800, 0x2A00},
        {0x80, 0, 0x22, NONE, NONE, {0x80, NONE, 0x880}, NONE, 0x1080},
        {0x80, 3, 0x3, NONE, NONE, {NONE, NONE, NONE}, NONE, 0x80}, /* 3 is no picture */
        {NONE, 2, 0x2, NONE, NONE, {NONE, NONE, NONE}, NONE, 0},
    };
    for (u32 i = 0; i < sizeof k / sizeof k[0]; i++) {
        CARDStat st;
        EQ(CARDGetStatus(0, I.fileNo, &st), 0);
        st.iconAddr = k[i].at, st.bannerFormat = (u8)k[i].banner, st.iconFormat = (u16)k[i].icons;
        EQ(wait(CARDSetStatusAsync(0, I.fileNo, &st, 0)), 0);
        EQ(CARDGetStatus(0, I.fileNo, &st), 0);
        EQ(st.offsetBanner, k[i].want_banner), EQ(st.offsetBannerTlut, k[i].want_colours);
        for (int f = 0; f < 3; f++) EQ(st.offsetIcon[f], k[i].want_icon[f]);
        EQ(st.offsetIconTlut, k[i].want_icon_colours), EQ(st.offsetData, k[i].want_data);
    }
}

static void limits(void) {
    start_system(DISC_FOLDER);
    mount();
    create_save();
    EQ(CARDCreateAsync(0, "PokemonXD", 0x2000, &I, 0), CARD_RESULT_EXIST);
    EQ(CARDCreateAsync(0, "big", 0x2000 * 209, &I, 0), CARD_RESULT_INSSPACE);
    EQ(CARDCreateAsync(0, "odd", 0x1000, &I, 0), CARD_RESULT_FATAL_ERROR);
    CARDOpen(0, "PokemonXD", &I);
    EQ(CARDWriteAsync(&I, D, 0x2000, SAVE_SIZE, 0), CARD_RESULT_LIMIT);
    EQ(CARDWriteAsync(&I, D, 0x200, 0, 0), CARD_RESULT_FATAL_ERROR);
    vh_fail_writes = 1;
    EQ(wait(CARDWriteAsync(&I, D, 0x2000, 0, 0)), CARD_RESULT_IOERROR);
    EQ(wait(CARDWriteAsync(&I, D, 0x2000, 0, 0)), 0);
    /* fill the directory */
    int n = 0;
    s32 r;
    for (;; n++) {
        char name[4] = {'f', (char)('a' + n / 26), (char)('a' + n % 26), 0};
        r = wait(CARDCreateAsync(0, name, 0x2000, &I, 0));
        if (r) break;
    }
    EQ(n, 126), EQ(r, CARD_RESULT_NOENT);
}

static void many_changes(void) {
    /* create, delete and write in a mixed order, check the map each time */
    start_system(DISC_FOLDER);
    mount();
    u32 rnd = 1, sizes[20] = {0};
    for (int step = 0; step < 300; step++) {
        rnd = rnd * 1664525 + 1013904223;
        int f = (int)(rnd >> 16) % 20;
        char name[3] = {'n', (char)('a' + f), 0};
        if (sizes[f]) {
            EQ(CARDOpen(0, name, &I), 0);
            EQ(I.length, sizes[f]);
            EQ(wait(CARDReadAsync(&I, E, (s32)sizes[f], 0, 0)), 0);
            for (u32 i = 0; i < sizes[f]; i += 511) EQ(E[i], (u8)(f + (sizes[f] >> 13)));
            EQ(wait(CARDDeleteAsync(0, name, 0)), 0);
            sizes[f] = 0;
        } else {
            u32 n = ((rnd >> 8) % 9 + 1) * 0x2000;
            EQ(wait(CARDCreateAsync(0, name, n, &I, 0)), 0);
            memset(D, f + (int)(n >> 13), n);
            EQ(wait(CARDWriteAsync(&I, D, (s32)n, 0, 0)), 0);
            sizes[f] = n;
        }
        if (step % 25 == 0) CARDUnmount(0), mount();
        EQ(wait(CARDCheckAsync(0, 0)), 0);
        u32 used = 0;
        for (int i = 0; i < 20; i++) used += sizes[i];
        s32 bytes;
        CARDFreeBlocks(0, &bytes, 0);
        EQ((u32)bytes, 251 * 0x2000 - used);
    }
}

/* Take the recorded writes up to `ops`, plus the first `sectors` 512-byte
 * sectors of the next one, and see whether the card can still be used. */
static void after_cut(const u8* before, u32 size, int ops, u32 sectors, u32 skip, int had_file, int may_have_file) {
    static u8* img;
    if (!img) img = t_alloc(size, 8, 0);
    memcpy(img, before, 0x60000), memcpy(img + 0x60000, before + 0x60000, size - 0x60000);
    for (int i = 0; i <= ops && i < vh_op_count; i++) {
        const vh_op* op = &vh_ops[i];
        if (!op->data) continue;
        u32 n = i < ops ? op->size : sectors * 512;
        if (n > op->size) n = op->size;
        /* `skip`: the SD card kept one sector back although later ones went in */
        for (u32 at = 0; at < n; at += 512)
            if (i < ops || at / 512 != skip) memcpy(img + op->offset + at, op->data + at, 512);
    }
    static u8 sys[XD_CARD_SYSTEM * XD_CARD_BLOCK];
    memcpy(sys, img, sizeof sys);
    xd_card_fs fs = {sys, size / XD_CARD_BLOCK, -1, -1};
    s32 r = xd_card_verify(&fs, 16);
    int dirty;
    if (r == CARD_RESULT_BROKEN) r = xd_card_check(&fs, 16, &dirty);
    else EQ(r, 0);
    EQ(r, 0);
    EQ(xd_card_check(&fs, 16, &dirty), 0);
    int found = 0;
    u32 used = 0;
    for (s32 f = 0; f < CARD_MAX_FILE; f++) {
        if (!xd_card_used(&fs, f)) continue;
        xd_card_entry e;
        xd_card_get(&fs, f, &e);
        CHECK(!strcmp(e.name, "PokemonXD") || !strcmp(e.name, "other"));
        found += !strcmp(e.name, "PokemonXD");
        used += e.length;
    }
    EQ(xd_card_free_blocks(&fs) + used, 251);
    if (had_file && !may_have_file) EQ(found, 1);
    else CHECK(found <= 1);
}

static void power_cut(void) {
    start_system(DISC_FOLDER);
    mount();
    EQ(wait(CARDCreateAsync(0, "other", 0x4000, &I, 0)), 0);
    u32 size;
    u8* live = vh_get(CARD_FILE, &size);
    static u8* before;
    before = t_alloc(size, 8, 0);
    fill(3);
    int cuts = 0;
    for (int act = 0; act < 5; act++) {
        memcpy(before, live, size);
        vh_op_count = 0, vh_record = 1;
        switch (act) {
        case 0: EQ(wait(CARDCreateAsync(0, "PokemonXD", SAVE_SIZE, &I, 0)), 0); break;
        case 1: EQ(wait(CARDWriteAsync(&I, D, SAVE_SIZE, 0, 0)), 0); break;
        case 2: EQ(wait(CARDSetAttributesAsync(0, I.fileNo, 0x18, 0)), 0); break;
        case 3: EQ(wait(CARDWriteAsync(&I, D, 0x2000, 0x4000, 0)), 0); break;
        case 4: EQ(wait(CARDDeleteAsync(0, "PokemonXD", 0)), 0); break;
        }
        vh_record = 0;
        CHECK(vh_op_count >= 2);
        for (int ops = 0; ops <= vh_op_count; ops++) {
            u32 n = ops < vh_op_count ? vh_ops[ops].size / 512 : 0;
            int sys_block = ops < vh_op_count && vh_ops[ops].offset < 5 * 0x2000;
            for (u32 s = 0; s <= n; s += sys_block ? 1 : 5) {
                after_cut(before, size, ops, s, ~0u, act >= 1, act == 4);
                cuts++;
                if (sys_block && s > 1) after_cut(before, size, ops, s, s / 2, act >= 1, act == 4), cuts++;
            }
        }
    }
    CHECK(cuts > 300);
}

static void damaged_card(void) {
    start_system(DISC_FOLDER);
    mount();
    create_save();
    CARDUnmount(0);
    u8* img = vh_get(CARD_FILE, 0);
    /* one bad copy of each kind: mount says broken, check repairs the first */
    img[0x2000 + 70] ^= 1;
    EQ(wait(CARDMountAsync(0, W, 0, 0)), CARD_RESULT_BROKEN);
    EQ(CARDOpen(0, "PokemonXD", &I), CARD_RESULT_BROKEN);
    EQ(wait(CARDCheckAsync(0, 0)), 0);
    EQ(CARDOpen(0, "PokemonXD", &I), 0);
    CARDUnmount(0);
    EQ(wait(CARDMountAsync(0, W, 0, 0)), 0); /* the repair is on the card */
    CARDUnmount(0);
    /* both copies of the directory: only formatting helps, and only when asked */
    static u8 copy[0xA000];
    img[0x2000 + 70] ^= 1, img[0x4000 + 70] ^= 1;
    memcpy(copy, img, sizeof copy);
    EQ(wait(CARDMountAsync(0, W, 0, 0)), CARD_RESULT_BROKEN);
    EQ(CARDCheckAsync(0, 0), CARD_RESULT_BROKEN);
    CHECK(!memcmp(copy, img, sizeof copy));
    EQ(wait(CARDFormatAsync(0, 0)), 0);
    s32 bytes;
    EQ(CARDFreeBlocks(0, &bytes, 0), 0);
    EQ(bytes, 251 * 0x2000);
}

static void existing_card_kept(void) {
    /* a 59-block card from elsewhere: used as it is, never replaced */
    static u8 img[0x80000];
    memset(img, 0xFF, sizeof img);
    xd_card_fs fs = {img, 0, 0, 0};
    static const u8 flash[12] = {1, 2, 3};
    xd_card_format(&fs, 4, 12345, flash, 0);
    vh_put(CARD_FILE, img, sizeof img);
    start_system(DISC_FOLDER);
    CHECK(!memcmp(vh_get(CARD_FILE, 0), img, sizeof img));
    s32 size;
    CARDProbeEx(0, &size, 0);
    EQ(size, 4);
    EQ(wait(CARDMountAsync(0, W, 0, 0)), 0);
    s32 bytes;
    CARDFreeBlocks(0, &bytes, 0);
    EQ(bytes, 59 * 0x2000);
}
static void japanese_card(void) {
    static u8 img[0x80000];
    xd_card_fs fs = {img, 0, 0, 0};
    static const u8 flash[12] = {1, 2, 3};
    xd_card_format(&fs, 4, 12345, flash, 1);
    vh_put(CARD_FILE, img, sizeof img);
    start_system(DISC_FOLDER);
    EQ(wait(CARDMountAsync(0, W, 0, 0)), CARD_RESULT_ENCODING);
}
static void odd_size_stops(void) {
    vh_put(CARD_FILE, W, 1000);
    W[0] = 1;
    vh_put(CARD_FILE, W, 1000);
    expect_stop("a size no memory card has");
    start_system(DISC_FOLDER);
}
static void unfinished_card_remade(void) {
    static u8 img[0x30000]; /* creation cut short: nothing at the front yet */
    vh_put(CARD_FILE, img, sizeof img);
    start_system(DISC_FOLDER);
    mount();
}

const Test t_card[] = {{"card_whole_life", whole_life}, {"card_picture_places", pictures}, {"card_limits", limits}, {"card_many_changes", many_changes},
                       {"card_power_cut", power_cut}, {"card_damaged", damaged_card},
                       {"card_existing_kept", existing_card_kept}, {"card_japanese", japanese_card},
                       {"card_odd_size_stops", odd_size_stops}, {"card_unfinished_remade", unfinished_card_remade},
                       TEST_LIST_END};
