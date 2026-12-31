#include "fake_disc.h"
#include "../../platform/n3ds/os/xd_internal.h"
#include "host_virtual.h"
#include "test.h"
#include <string.h>

static const struct { const char* name; int dir_end; u32 size; } k_tree[] = {
    {"", 8, 0}, {"gsfsys.toc", 0, 100}, {"dir", 6, 0}, {"one.fsys", 0, 70000},
    {"sub", 6, 0}, {"Two.bin", 0, 32}, {"empty.dat", 0, 0}, {"last.bin", 0, 5000}};
static const char* const k_path[] = {0, "gsfsys.toc", 0, "dir/one.fsys", 0, "dir/sub/Two.bin", "empty.dat", "last.bin"};
#define ENTRIES 8
#define DOL_AT 0x2000u
#define FST_AT 0x4000u
#define FILES_AT 0x20004u /* not a multiple of 32, as on real discs */
#define DISC_SIZE 0x60000u

u8 fake_byte(int file, u32 i) { return (u8)(file * 37 + i * 7 + (i >> 8)); }

static u8 s_disc[DISC_SIZE];
static u32 s_fst_size, s_dol_size;

static void build(void) {
    u8* boot = s_disc;
    memcpy(boot, "GXXE01", 6);
    xd_put32(boot + 0x1C, 0xC2339F3D);
    xd_put32(boot + 0x420, DOL_AT);
    xd_put32(boot + 0x424, FST_AT);
    u8* f = s_disc + FST_AT;
    u32 names = ENTRIES * 12, n = 0, at = FILES_AT;
    static const int parent[] = {0, 0, 0, 2, 2, 4, 0, 0};
    for (int i = 0; i < ENTRIES; i++) {
        u8* e = f + i * 12;
        xd_put32(e, n | (k_tree[i].dir_end ? 0x01000000u : 0));
        xd_put32(e + 4, k_tree[i].dir_end ? (u32)parent[i] : at);
        xd_put32(e + 8, k_tree[i].dir_end ? (u32)k_tree[i].dir_end : k_tree[i].size);
        strcpy((char*)f + names + n, k_tree[i].name);
        n += (u32)strlen(k_tree[i].name) + 1;
        if (!k_tree[i].dir_end) {
            for (u32 b = 0; b < k_tree[i].size; b++) s_disc[at + b] = fake_byte(i, b);
            memset(s_disc + at + k_tree[i].size, 0xEE, 40); /* filler that must not be seen */
            at += (k_tree[i].size + 47) & ~3u;
        }
    }
    s_fst_size = names + n;
    xd_put32(boot + 0x428, s_fst_size);
    /* main.dol: one text section, one data section, bss */
    u8* d = s_disc + DOL_AT;
    xd_put32(d, 0x100), xd_put32(d + 0x48, FAKE_TEXT), xd_put32(d + 0x90, 0x40);
    xd_put32(d + 7 * 4, 0x140), xd_put32(d + 0x48 + 7 * 4, FAKE_DATA), xd_put32(d + 0x90 + 7 * 4, 0x100);
    xd_put32(d + 0xD8, FAKE_BSS), xd_put32(d + 0xDC, 0x200);
    for (u32 i = 0; i < 0x100; i++) d[0x140 + i] = (u8)i;
    s_dol_size = 0x240;
}

void fake_disc(int kind) {
    build();
    if (kind == DISC_FOLDER) {
        vh_put("game/sys/boot.bin", s_disc, 0x440);
        vh_put("game/sys/fst.bin", s_disc + FST_AT, s_fst_size);
        vh_put("game/sys/main.dol", s_disc + DOL_AT, s_dol_size);
        for (int i = 0; i < ENTRIES; i++) {
            char path[80] = "game/files/";
            if (!k_path[i]) continue;
            strcat(path, k_path[i]);
            vh_put(path, s_disc + xd_be32(s_disc + FST_AT + i * 12 + 4), k_tree[i].size);
        }
    } else if (kind == DISC_ISO) {
        vh_put("game.iso", s_disc, DISC_SIZE);
    } else {
        /* 32 KB blocks; those with only zeros are left out */
        u8* out = t_alloc(0x8000 + DISC_SIZE, 8, 0);
        u32 stored = 0;
        memcpy(out, "CISO", 4);
        out[5] = 0x80;
        for (u32 b = 0; b < DISC_SIZE / 0x8000; b++) {
            int used = 0;
            for (u32 i = 0; i < 0x8000; i++) used |= s_disc[b * 0x8000 + i];
            if (!used) continue;
            out[8 + b] = 1;
            memcpy(out + 0x8000 + stored++ * 0x8000, s_disc + b * 0x8000, 0x8000);
        }
        CHECK(stored < DISC_SIZE / 0x8000);
        vh_put("game.ciso", out, 0x8000 + stored * 0x8000);
    }
}

void start_system(int kind) {
    fake_disc(kind);
    xd_dol_allow_any();
    xd_config c = {0};
    if (kind == DISC_FOLDER) c.game_dir = "game";
    else c.game_image = kind == DISC_ISO ? "game.iso" : "game.ciso";
    c.save_dir = "save";
    c.arena_bytes = 0x800000;
    xd_system_init(&c);
}
