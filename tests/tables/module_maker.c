#include "module_maker.h"
#include "../../platform/n3ds/os/xd_internal.h"
#include "test.h"
#include <string.h>

enum { TEXT = 1, DATA = 4, BSS = 5, SECTIONS = 6, BSS_SIZE = 0x100, DATA_MAX = 0x100000, LINKS = 60000, STORES = 200 };
typedef struct Link { u32 at, sec, to; int main; } Link;
static u8 s_data[DATA_MAX];
static Link s_link[LINKS];
static struct { u32 address, offset, sec; } s_store[STORES];
static u32 s_id, s_size, s_links, s_stores, s_file_size, s_data_at;

void mod_begin(u32 id) {
    memset(s_data, 0, s_size);
    s_id = id, s_size = s_links = s_stores = 0;
}
u32 mod_room(u32 size, u32 align) {
    u32 at = (s_size + align - 1) & ~(align - 1);
    s_size = at + size;
    CHECK(s_size <= DATA_MAX);
    return at;
}
u8* mod_at(u32 offset) { return s_data + offset; }
static void link(u32 at, u32 sec, u32 to, int main) {
    CHECK(s_links < LINKS);
    s_link[s_links++] = (Link){at, sec, to, main};
}
void mod_link(u32 at, u32 to) { link(at, DATA, to, 0); }
void mod_link_bss(u32 at, u32 to) { link(at, BSS, to, 0); }
void mod_link_main(u32 at, u32 to) { link(at, 0, to, 1); }
void mod_unlink(u32 at) {
    for (u32 i = s_links; i--;)
        if (s_link[i].at == at) { s_link[i] = s_link[--s_links]; return; }
    CHECK(!"no such link");
}
int mod_has_link(u32 at) {
    for (u32 i = 0; i < s_links; i++)
        if (s_link[i].at == at) return 1;
    return 0;
}
void mod_store(u32 address, u32 offset) {
    CHECK(s_stores < STORES);
    s_store[s_stores].address = address, s_store[s_stores].offset = offset, s_store[s_stores++].sec = DATA;
}
void mod_store_code(u32 address) { mod_store(address, 0), s_store[s_stores - 1].sec = TEXT; }

static u8* s_out;
static u32 s_pos, s_sec, s_last;
static void word(u32 v) { xd_put32(s_out + s_pos, v), s_pos += 4; }
static void entry(u32 type, u32 sec, u32 at, u32 to) {
    for (; at - s_last > 0xFFFF; s_last += 0xFFFF) xd_put16(s_out + s_pos, 0xFFFF), s_out[s_pos + 2] = 201, s_pos += 8;
    xd_put16(s_out + s_pos, (u16)(at - s_last)), s_last = at;
    s_out[s_pos + 2] = (u8)type, s_out[s_pos + 3] = (u8)sec;
    xd_put32(s_out + s_pos + 4, to), s_pos += 8;
}
static void section(u32 sec) {
    s_last = 0;
    if (s_sec != sec) entry(202, sec, 0, 0);
    s_sec = sec, s_last = 0;
}

/* Address entries must go up within a section. */
static void sort_links(void) {
    for (u32 gap = s_links / 2; gap; gap /= 2)
        for (u32 i = gap; i < s_links; i++)
            for (u32 j = i; j >= gap && s_link[j - gap].at > s_link[j].at; j -= gap) {
                Link t = s_link[j];
                s_link[j] = s_link[j - gap], s_link[j - gap] = t;
            }
}

u8* mod_finish(u8* reuse, u8** bss) {
    u32 code = 0x100, code_size = 12 + s_stores * 16 + 20, imports, names;
    s_data_at = (code + code_size + 31) & ~31u;
    names = (s_data_at + s_size + 7) & ~7u;
    imports = names, names += 16;
    u32 most = names + (s_links + s_stores * 4 + 64) * 8;
    s_out = reuse ? reuse : xd_host_alloc(most, 32, XD_MEM_LINEAR);
    memset(s_out, 0, most);
    u32 zeroed = bss ? BSS_SIZE : 0;
    if (bss) *bss = xd_host_alloc(BSS_SIZE, 32, XD_MEM_LINEAR);
    s_pos = 0;
    word(s_id), word(0), word(0), word(SECTIONS), word(0x4C), word(0), word(0), word(3), word(zeroed);
    word(0), word(imports), word(16);
    s_out[0x30] = s_out[0x31] = TEXT, s_out[0x33] = BSS;
    xd_put32(s_out + 0x4C + TEXT * 8, code | 1), xd_put32(s_out + 0x50 + TEXT * 8, code_size);
    xd_put32(s_out + 0x4C + DATA * 8, s_data_at), xd_put32(s_out + 0x50 + DATA * 8, s_size);
    xd_put32(s_out + 0x50 + BSS * 8, zeroed);
    memcpy(s_out + s_data_at, s_data, s_size);
    /* Start code, as a compiler makes it that was not told to optimise: a stack
     * frame that r31 points at, then four instructions for each store. */
    s_pos = code;
    word(0x9421FFE0), word(0x93E1001C), word(0x7C3F0B78);
    u32 body = s_pos - code;
    for (u32 i = 0; i < s_stores; i++) word(0x3D200000), word(0x3D400000), word(0x394A0000), word(0x91490000);
    word(0x60000000), word(0x397F0020), word(0x83EBFFFC), word(0x7D615B78), word(0x4E800020);
    CHECK(s_pos <= code + code_size);
    /* The two lists: this module and the main program. */
    sort_links();
    s_pos = names;
    for (int main = 0; main < 2; main++) {
        xd_put32(s_out + imports + main * 8, main ? 0 : s_id), xd_put32(s_out + imports + main * 8 + 4, s_pos);
        s_sec = 0, s_last = 0;
        section(TEXT);
        for (u32 i = 0; i < s_stores; i++) {
            u32 at = body + i * 16, sec = main ? 0 : s_store[i].sec, to = main ? s_store[i].address : s_store[i].offset;
            entry(6, sec, at + (main ? 2 : 6), to), entry(4, sec, at + (main ? 14 : 10), to);
        }
        section(DATA);
        for (u32 i = 0; i < s_links; i++)
            if (s_link[i].main == main) entry(1, s_link[i].sec, s_link[i].at, s_link[i].to);
        xd_put16(s_out + s_pos, 0), s_out[s_pos + 2] = 203, s_pos += 8;
        CHECK(s_pos <= most);
    }
    s_file_size = most;
    return s_out;
}
u8* mod_data(u8* file) { return file + s_data_at; }
u32 mod_file_size(void) { return s_file_size; }
