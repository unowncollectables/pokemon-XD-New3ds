// The game's own movie player, archive reader and file code, running on the system layer and
// this decoder. The tests bring what the player needs from the graphics and sound parts: a
// refresh, a rectangle to draw, and a sound library that plays what it is given. Everything
// that is shown and heard is compared with the film, decoded here once more.
#include "xd_movie.h"
#include "xd_movie_screen.h"
#include "xd_thp.h"
#include "host_virtual.h"
#include "test.h"
#include <dolphin/types.h>
#include <dolphin/vi.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <xd_system.h>

extern "C" {
void xd_dol_allow_any(void);
void* OSGetArenaLo(void);
void* OSGetArenaHi(void);
void OSSetArenaLo(void*);
void* GSmemInit(void* start, void* end, s32 heaps);
s32 GSmemCreateHeap(void* start, void* end);
s32 GSmemSetCurrentHeap(s32 heap);
void* GSmemAlloc(u32 size);
void GSmemFree(void* p);
u32 GSmemGetLargestFree(void);
s32 GSmemCheckHeap(s32 heap);
void GSscratchInit(s32);
u32 GSthreadInit(u32 max);
void GSgappInit(u32 jobs, u32 background);
void GSgappUpdate(void);
void GSfsysCreateLocalHeap(void);
u8 GSfsysCreateCacheHeap(void);
u32 ARInit(u32* stack, u32 n);
void ARQInit(void);
void ARQSetChunkSize(u32);
void GSresInit(u32);
u8 GSfsysInit(u32 maxWork);
void pokecoloInitRomVersion(void);
void GSmovieInit(void);
void GSmoviePlay(u32 id, s8 onMemory, s8 loop, void* tex);
s32 GSmoviePlayCheck(u32 id);
s32 GSmovieGetStatus(u32 id);
void GSmovieStop(u32 id);
void GSmovieAllPause(void);
void GSmovieAllContinue(void);
void GSlogWrite(const char*, ...) {}
int sprintf(char* out, const char* text, ...) { // the archive reader makes its file names with it
    va_list ap;
    va_start(ap, text);
    const int n = vsnprintf(out, 0x80, text, ap);
    va_end(ap);
    return n;
}
// Memory for the finished pictures, with a mark behind each to show writing past the end.
static u8* s_block[64];
static u32 s_block_size[64], s_block_n, s_blocks_out;
void* aligned_alloc(size_t, size_t n) noexcept {
    CHECK(s_block_n < 64);
    u8* p = (u8*)(((uintptr_t)t_alloc(n + 256, 8, 0) + 127) & ~(uintptr_t)127);
    s_block[s_block_n] = p, s_block_size[s_block_n++] = n, s_blocks_out++;
    memset(p + n, 0xA5, 64);
    return p;
}
void free(void* p) noexcept {
    if (!p) return;
    for (u32 i = 0; i < s_block_n; i++) {
        if (s_block[i] != p) continue;
        for (u32 k = 0; k < 64; k++) EQ(s_block[i][s_block_size[i] + k], 0xA5);
        s_block[i] = nullptr, s_blocks_out--;
        return;
    }
    CHECK(!"freed something that was not allocated");
}
void C_MTXIdentity(f32 m[3][4]) { for (int i = 0; i < 12; i++) m[i / 4][i % 4] = i % 5 == 0; }
}

void* operator new(size_t n) { return GSmemAlloc(n); }
void* operator new[](size_t n) { return GSmemAlloc(n); }
void operator delete(void* p) noexcept { GSmemFree(p); }
void operator delete[](void* p) noexcept { GSmemFree(p); }
void operator delete(void* p, size_t) noexcept { GSmemFree(p); }
void operator delete[](void* p, size_t) noexcept { GSmemFree(p); }

enum { MOVIE = 2009 };

// ---- the discs, made by make_disc and linked in ----
#define DISC(n) extern "C" const u8 n##_boot[], n##_boot_end[], n##_fst[], n##_fst_end[], n##_dol[], n##_dol_end[], \
    n##_toc[], n##_toc_end[], n##_fsys[], n##_fsys_end[];
DISC(stereo) DISC(silent) DISC(mono) DISC(large)
#undef DISC
static const u8* s_thp; // the film inside the archive
static u32 s_thp_size;
enum { THP_AT = 0x160 };

static void put(const char* name, const u8* a, const u8* b) { vh_put(name, a, (u32)(b - a)); }
#define USE(n) (put("game/sys/boot.bin", n##_boot, n##_boot_end), put("game/sys/fst.bin", n##_fst, n##_fst_end), \
    put("game/sys/main.dol", n##_dol, n##_dol_end), put("game/files/gsfsys.toc", n##_toc, n##_toc_end), \
    put("game/files/movie.fsys", n##_fsys, n##_fsys_end), s_thp = n##_fsys + THP_AT, s_thp_size = (u32)(n##_fsys_end - s_thp))

// ---- graphics ----
struct Module { void (*init)(void*); void (*before)(f32); void (*render)(void*, int); void* rest[4]; };
static Module s_module;
static void (*s_vsync)(void);
void render_register(u8, Module* m, void*) __asm__("_Z25GSgfxRenderModuleRegisterhP17GSgfxRenderModulePv");
void render_register(u8, Module* m, void*) { s_module = *m; }
void draw_complete(void) __asm__("_Z30GSgfxRenderWaitForDrawCompletev");
void draw_complete(void) {}
int layer_add(char*, u32, u32, u32, int, bool, bool, bool, int, int)
    __asm__("_ZN16GSgfxLayerConfig3AddEPcjjj14GSgfxLayerTypebbb12GSgfxLayerID16GSgfxLayerOffset");
int layer_add(char*, u32, u32, u32, int, bool, bool, bool, int, int) { return 2; }
static int s_removed, s_copies;
void layer_remove(int) __asm__("_ZN16GSgfxLayerConfig6RemoveE12GSgfxLayerID");
void layer_remove(int) { s_removed++; }
void texture_copy(void*, int, void*, bool, u8*, bool, bool, bool)
    __asm__("_ZN10GSgfxLayer11textureCopyE14GSgfxLayerPassP9GStexturebPhbbb");
void texture_copy(void*, int, void*, bool, u8*, bool, bool, bool) { s_copies++; }
static u16 s_mark;
u16 layer_mark(void*) __asm__("_ZN10GSgfxLayer9tokenMarkEv");
u16 layer_mark(void*) { return ++s_mark; }
extern "C" {
void (*GSgfxVideoSetVSyncCallback(void (*f)(void)))(void) {
    void (*old)(void) = s_vsync;
    s_vsync = f;
    return old;
}
void GSgfxTokenWaitForClearAndReset(u16* t) { *t = 0; }
void GSgfxVideoGetEFBSize(u16* w, u16* h) { *w = 640, *h = 480; }
}

// What the film should look like: a sum over each finished picture.
static XdThpHeader s_head;
static u32 s_want[128];
static int s_order[4096], s_shown;
static u32 sum(const XdMovieTexture* t) {
    u32 a = 1, b = 0;
    for (u32 y = 0; y < t->height; y += 8)
        for (const u8 *p = t->texels + y * t->tex_width * 3, *e = p + t->width * 24; p < e; p++) a += *p, b += a;
    return a ^ b << 7 ^ b >> 25;
}
static void quad(const XdMovieTexture* t, int x, int y, int w, int h) {
    EQ(t->width, s_head.width), EQ(t->height, s_head.height), EQ(w, s_head.width), EQ(h, s_head.height);
    if (!s_copies && x) EQ(x, (640 - w) / 2), EQ(y, (480 - h) / 2);
    const u32 have = sum(t);
    // the same frame as last time, the next, or a skipped one
    const int from = s_shown ? s_order[s_shown - 1] : 0;
    for (u32 i = 0; i < s_head.frames; i++) {
        const int f = (from + i) % s_head.frames;
        if (s_want[f] != have) continue;
        if (!s_shown || s_order[s_shown - 1] != f) { if (s_shown < 4096) s_order[s_shown++] = f; }
        return;
    }
    t_failed(__FILE__, __LINE__, "a picture that is not in the film", s_shown, from);
}
static const u8* frame(u32 n, XdThpFrame* f) {
    const u8* p = s_thp + s_head.data_at;
    u32 size = s_head.first_bytes;
    for (u32 i = 0;; i++) {
        EQ(xd_thp_frame_read(&s_head, p, size, i + 1 == s_head.frames, f), 0);
        if (i == n) return p;
        p += size, size = f->next_bytes;
    }
}
static void expect_film(void) {
    static XdThpDecoder d;
    xd_thp_decoder_init(&d);
    EQ(xd_thp_header_read(&s_head, s_thp, s_thp_size), 0);
    const u32 n = s_head.width * s_head.height;
    u8* y = (u8*)t_alloc(n * 3 / 2, 8, 0);
    u8* plane[3] = {y, y + n, y + n * 5 / 4};
    XdMovieTexture t = {nullptr, 1024, 512, s_head.width, s_head.height};
    u8* texels = (u8*)t_alloc(1024 * 512 * 3, 8, 0);
    t.texels = texels;
    CHECK(s_head.frames <= 128);
    for (u32 i = 0; i < s_head.frames; i++) {
        XdThpFrame f;
        frame(i, &f);
        EQ(xd_thp_picture(&d, f.picture, f.picture_bytes, s_head.width, s_head.height, plane, XD_THP_LINES), 0);
        const XdMovieJob j = {plane[0], plane[1], plane[2], s_head.width, s_head.height, texels, 1024};
        xd_movie_convert(&j);
        s_want[i] = sum(&t);
        for (u32 k = 0; k < i; k++) CHECK(s_want[k] != s_want[i]);
    }
}

// ---- sound ---- the game's streams: a ring that is refilled when half of it has been played
typedef u32 (*Refill)(void*, u32, void*, u32, u32);
struct Stream { s16* buffer; s16 chip[8192]; u32 size, user, at, filled; Refill refill; int used, on; s16* heard; u32 heard_n; };
static Stream s_stream[2];
static u32 s_freq, s_beat;
enum { HEARD = 200000 };
extern "C" {
u32 sndStreamAllocEx(u8, void* buffer, u32 samples, u32 frq, u8, u32, u8, u8, u8, u8, u32, Refill f, u32 user, void* adpcm) {
    CHECK(adpcm == nullptr);
    for (u32 i = 0; i < 2; i++) {
        Stream& s = s_stream[i];
        if (s.used) continue;
        s16* heard = s.heard ? s.heard : (s16*)t_alloc(HEARD * 2, 8, 0);
        memset(&s, 0, sizeof s);
        CHECK(samples <= 8192);
        s.buffer = (s16*)buffer, s.size = samples, s.refill = f, s.user = user, s.used = 1, s.heard = heard, s_freq = frq;
        return i;
    }
    return ~0u;
}
void sndStreamARAMUpdate(u32 id, u32 a, u32 n, u32 b, u32 m) {
    Stream& s = s_stream[id];
    CHECK(id < 2 && s.used && a + n <= s.size && b + m <= s.size);
    memcpy(s.chip + a, s.buffer + a, n * 2), memcpy(s.chip + b, s.buffer + b, m * 2);
}
u8 sndStreamActivate(u32 id) { return CHECK(id < 2 && s_stream[id].used), s_stream[id].on = 1; }
void sndStreamDeactivate(u32 id) { if (id < 2) s_stream[id].on = 0; }
void sndStreamFree(u32 id) { if (id < 2) s_stream[id].used = s_stream[id].on = 0; }
}
static void play_sound(void) { // one refresh long
    s_beat += s_freq * 100;
    const u32 n = s_beat / 5994;
    s_beat %= 5994;
    for (Stream& s : s_stream) {
        if (!s.on) continue;
        for (u32 i = 0; i < n; i++) {
            if (s.heard_n < HEARD) s.heard[s.heard_n++] = (s16)__builtin_bswap16((u16)s.chip[s.at]);
            s.at = (s.at + 1) % s.size;
        }
    }
    for (Stream& s : s_stream) {
        if (!s.on) continue;
        const u32 room = (s.at + s.size - s.filled) % s.size;
        if (!room || !s.user) continue; // the second channel is filled along with the first
        const u32 first = room < s.size - s.filled ? room : s.size - s.filled;
        const u32 took = s.refill(s.buffer + s.filled, first, room > first ? s.buffer : nullptr, room - first, s.user);
        s.filled = (s.filled + took) % s.size;
    }
}
// Every sample heard has to be the film's, from its first, with nothing left out. One gap is
// the game's own: it starts as soon as one picture is ready, fills its 60 ms ring with the one
// sound block it has by then, and leaves the rest of that first ring silent.
static void check_sound(int track, u32 at_least) {
    static s16 pairs[2 * 8192];
    u32 at = 0;
    const Stream &l = s_stream[0], &r = s_stream[1];
    for (u32 i = 0; i < s_head.frames; i++) {
        XdThpFrame f;
        uint32_t n;
        frame(i, &f);
        EQ(xd_thp_sound(pairs, 8192, f.sound + track * f.sound_bytes, f.sound_bytes, &n), 0);
        if (i == 1) for (; at < l.size; at++) EQ(l.heard[at], 0);
        for (u32 k = 0; k < n && at < l.heard_n; k++, at++) {
            if (l.heard[at] != pairs[2 * k + 1]) t_failed(__FILE__, __LINE__, "left sample", at, l.heard[at] - pairs[2 * k + 1]);
            if (s_head.channels == 2 && r.heard[at] != pairs[2 * k]) t_failed(__FILE__, __LINE__, "right sample", at, 0);
        }
    }
    CHECK(at >= at_least);
    t_checks += at;
}

// ---- the game's loop ----
static s32 s_heap;
static u32 s_free;
static const XdMovieWorker* s_worker_used; // none: everything on the game's thread
static void field(void) {
    static u32 layer[0x2000];
    if (!layer[0]) for (u32& w : layer) w = 2; // only its number is looked at
    GSgappUpdate();
    s_module.before(1 / 60.0f);
    s_module.render(layer, 0);
    VIWaitForRetrace();
    if (s_vsync) s_vsync();
    play_sound();
}
static void boot(void) {
    static u32 blocks[2];
    xd_dol_allow_any();
    xd_config c = {};
    c.game_dir = "game", c.save_dir = "save", c.arena_bytes = 24 << 20;
    xd_system_init(&c);
    pokecoloInitRomVersion();
    OSSetArenaLo(GSmemInit(OSGetArenaLo(), OSGetArenaHi(), 4));
    GSfsysCreateLocalHeap();
    GSfsysCreateCacheHeap();
    s_heap = GSmemCreateHeap(OSGetArenaLo(), OSGetArenaHi());
    GSmemSetCurrentHeap(s_heap);
    ARInit(blocks, 2);
    ARQInit();
    ARQSetChunkSize(0x8000);
    GSscratchInit(0);
    GSthreadInit(20);
    VIInit();
    GSgappInit(20, 4);
    GSfsysInit(8);
    GSmovieInit();
    CHECK(s_module.render != nullptr);
    xd_movie_quad = quad;
    xd_movie_set_worker(s_worker_used);
    for (int i = 0; i < 3; i++) field();
    s_free = GSmemGetLargestFree();
}
// The second core, at its slowest: nothing is decoded before somebody waits for it. What the
// game's thread must not touch in the meantime is spoiled by the game's next reads.
static void (*s_waiting)();
static void later(void (*run)()) { CHECK(!s_waiting), s_waiting = run; }
static void now() { CHECK(s_waiting != nullptr), s_waiting(), s_waiting = nullptr; }
static const XdMovieWorker s_later = {later, now};
static int run(int most) { // fields until the player says the movie is over
    int i = 0;
    for (; i < most && GSmoviePlayCheck(MOVIE); i++) field();
    CHECK(i < most);
    for (int k = 0; k < 5; k++) field();
    return i;
}
static void all_given_back(void) {
    EQ(GSmemGetLargestFree(), s_free);
    CHECK(GSmemCheckHeap(s_heap) >= 0);
    xd_movie_set_worker(s_worker_used); // clears the finished pictures
    CHECK(s_blocks_out <= 2);           // the decoder keeps its planes and its copy of the data
}
static void whole_film(void) {
    EQ(s_shown, s_head.frames);
    for (int i = 0; i < s_shown; i++) EQ(s_order[i], i);
}

static void film_with_sound(void) {
    USE(stereo), expect_film(), boot();
    GSmoviePlay(MOVIE, 0, 0, nullptr);
    const int fields = run(600);
    whole_film();
    // 24 frames at 29.97 are 48 refreshes, plus reading ahead
    CHECK(fields > 48 && fields < 90);
    int track = 0;
    if (s_stream[0].heard[200] != 0) { // the game picks one of the two languages by the clock
        static s16 pairs[2 * 8192];
        XdThpFrame f; uint32_t n;
        frame(0, &f), xd_thp_sound(pairs, 8192, f.sound, f.sound_bytes, &n);
        track = s_stream[0].heard[200] != pairs[401];
    }
    check_sound(track, s_head.samples * 9 / 10);
    unsigned pictures, loose, damage;
    xd_movie_counts(&pictures, &loose, &damage);
    EQ(pictures, 24), EQ(loose, 0), EQ(damage, 0);
    all_given_back();
}
static void film_from_memory(void) {
    USE(stereo), expect_film(), boot();
    GSmoviePlay(MOVIE, 1, 0, nullptr);
    run(600);
    whole_film(), all_given_back();
}
static void film_without_sound(void) {
    USE(silent), expect_film(), boot();
    GSmoviePlay(MOVIE, 0, 0, nullptr);
    run(600);
    whole_film(), all_given_back();
}
static void film_in_mono(void) {
    USE(mono), expect_film(), boot();
    GSmoviePlay(MOVIE, 0, 0, nullptr);
    run(600);
    whole_film(), check_sound(0, s_head.samples * 9 / 10), all_given_back();
}
static void large_film(void) {
    USE(large), expect_film(), boot();
    GSmoviePlay(MOVIE, 0, 0, nullptr);
    run(600);
    whole_film(), all_given_back();
}
static void film_that_repeats(void) {
    USE(stereo), expect_film(), boot();
    GSmoviePlay(MOVIE, 0, 1, nullptr);
    for (int i = 0; i < 400; i++) field();
    EQ(GSmovieGetStatus(MOVIE), 1);
    CHECK(s_shown > 24 * 5);
    for (int i = 0; i < s_shown; i++) EQ(s_order[i], i % 24);
    GSmovieStop(MOVIE);
    for (int i = 0; i < 5; i++) field();
    EQ(GSmoviePlayCheck(MOVIE), 0);
    all_given_back();
}
static void film_on_a_screen_in_a_room(void) {
    static u8 texture[0x100];
    USE(silent), expect_film(), boot();
    s_copies = 1;
    GSmoviePlay(MOVIE, 0, 0, texture);
    run(600);
    whole_film(), CHECK(s_copies > 40), EQ(s_removed, 1), all_given_back();
}
static void pause_stop_and_play_again(void) {
    USE(stereo), expect_film(), boot();
    GSmoviePlay(MOVIE, 0, 0, nullptr);
    for (int i = 0; i < 40; i++) field();
    CHECK(s_shown > 5 && s_shown < 24);
    GSmovieAllPause();
    EQ(GSmovieGetStatus(MOVIE), 2);
    field(); // draws what the last refresh had already chosen
    const int shown = s_shown;
    for (int i = 0; i < 20; i++) field();
    EQ(s_shown, shown);
    GSmovieAllContinue();
    for (int i = 0; i < 6; i++) field();
    CHECK(s_shown > shown);
    GSmovieStop(MOVIE);
    for (int i = 0; i < 5; i++) field();
    all_given_back();
    for (int k = 0; k < 3; k++) {
        s_shown = 0;
        GSmoviePlay(MOVIE, 0, 0, nullptr);
        run(600);
        whole_film(), all_given_back();
    }
}

// ---- damage ----
static u8* s_disc_thp; // the copy that the game reads
static void damaged(void (*damage)(void), int most_frames) {
    USE(stereo), expect_film(), boot();
    s_disc_thp = vh_get("game/files/movie.fsys", nullptr) + THP_AT;
    damage();
    GSmoviePlay(MOVIE, 0, 0, nullptr);
    run(600); // it has to come to an end, and give everything back
    CHECK(s_shown <= most_frames);
    for (int i = 0; i < s_shown; i++) EQ(s_order[i], i); // nothing made up was shown on the way
    all_given_back();
}
static u8* disc_frame(u32 n) { XdThpFrame f; return s_disc_thp + (frame(n, &f) - s_thp); }
static u32 picture_at(u32 n) { XdThpFrame f; const u8* p = frame(n, &f); return (u32)(f.picture - p); }
static u32 sound_at(u32 n) { XdThpFrame f; const u8* p = frame(n, &f); return (u32)(f.sound - p); }

static void bad_first_picture(void) { disc_frame(0)[picture_at(0)] = 0; }
static void bad_later_picture(void) { disc_frame(9)[picture_at(9) + 3] ^= 0x5A; }
static void bad_sound(void) { memset(disc_frame(9) + sound_at(9), 0xFF, 2 * 1024); }
static void bad_first_sound(void) { memset(disc_frame(0) + sound_at(0), 0xFF, 2 * 1024); }
static void no_samples(void) { // in both languages, since the game may play either
    XdThpFrame f;
    frame(6, &f);
    for (int t = 0; t < 2; t++) memset(disc_frame(6) + sound_at(6) + t * f.sound_bytes + 4, 0, 4);
}
static void huge_next_frame(void) { memset(disc_frame(7), 0x7F, 4); }
static void huge_first_next_frame(void) { memset(disc_frame(0), 0xFF, 4); }
static void no_next_frame(void) { memset(disc_frame(7), 0, 4); }
static void huge_picture_size(void) { memset(disc_frame(7) + 8, 0xFF, 4); }
static void huge_sound_size(void) { memset(disc_frame(7) + 12, 0x40, 4); }
static void nothing_but_zeros(void) { memset(disc_frame(12), 0, 4000); }
static void bad_last_picture(void) { u8* p = disc_frame(23) + picture_at(23); memset(p + 900, 0, 900); }
static void found(void) { // the player came to an end because the damage was found
    unsigned pictures, loose, damage;
    xd_movie_counts(&pictures, &loose, &damage);
    CHECK(damage > 0);
}
#define CASE(f, most) static void t_##f(void) { damaged(f, most), found(); }
CASE(bad_first_picture, 0) CASE(bad_later_picture, 9) CASE(bad_sound, 9) CASE(bad_first_sound, 0) CASE(no_samples, 6)
CASE(huge_next_frame, 7) CASE(huge_first_next_frame, 0) CASE(no_next_frame, 7) CASE(huge_picture_size, 7)
CASE(huge_sound_size, 7) CASE(nothing_but_zeros, 12) CASE(bad_last_picture, 23)

static u32 s_at, s_value;
static void header_word(void) { u8* p = s_disc_thp + s_at; p[0] = s_value >> 24, p[1] = s_value >> 16, p[2] = s_value >> 8, p[3] = s_value; }
#define HEAD(name, at, value) static void t_head_##name(void) { s_at = at, s_value = value; damaged(header_word, 0); }
HEAD(version, 4, 0x10000) HEAD(frame_room, 8, 0xFFFFFFFF) HEAD(small_room, 8, 64) HEAD(sound_room, 0xC, 0xFFFFFFFF)
HEAD(rate, 0x10, 0x7FC00000) HEAD(frames, 0x14, 0) HEAD(first_frame, 0x18, 0x7FFFFFFF) HEAD(parts, 0x30, 0x10000000)
HEAD(part_kind, 0x34, 0x00070000) HEAD(width, 0x44, 0xFFF0) HEAD(odd_width, 0x44, 161) HEAD(height, 0x48, 0)
HEAD(channels, 0x50, 9) HEAD(frequency, 0x54, 0) HEAD(tracks, 0x5C, 0)

// The rest at random, each in a process of its own: bytes changed anywhere in the frames.
// Compressed data has no checksum, so a wrong picture can come out, as it would on a
// GameCube. What has to hold: no crash, nothing outside its buffers (the heap is checked),
// and an end.
static u32 s_seed;
static void at_random(void) {
    const u32 from = s_head.data_at, n = s_thp_size - from;
    for (u32 i = 0; i < 1 + s_seed % 40; i++) {
        s_seed = s_seed * 1103515245 + 12345;
        const u32 at = (s_seed >> 8) % n;
        s_seed = s_seed * 1103515245 + 12345;
        s_disc_thp[from + at] = s_seed >> 16;
    }
}
static void any_quad(const XdMovieTexture* t, int, int, int, int) { EQ(t->width, s_head.width); }
static void random_damage(u32 seed) {
    USE(stereo), expect_film(), boot();
    s_disc_thp = vh_get("game/files/movie.fsys", nullptr) + THP_AT;
    s_seed = seed * 7919 + 13;
    at_random();
    xd_movie_quad = any_quad;
    GSmoviePlay(MOVIE, seed & 1, 0, nullptr);
    run(1200);
    all_given_back();
}
#define R1(n) static void t_random_##n(void) { random_damage(n); }
#define R10(n) R1(n##0) R1(n##1) R1(n##2) R1(n##3) R1(n##4) R1(n##5) R1(n##6) R1(n##7) R1(n##8) R1(n##9)
R10(1) R10(2) R10(3) R10(4) R10(5) R10(6)

// Every case once with all the work on the game's thread and once with the second core.
#define BOTH(n) static void two_##n(void) { s_worker_used = &s_later; n(); }
#define R2(n) BOTH(t_random_##n)
#define R20(n) R2(n##0) R2(n##1) R2(n##2) R2(n##3) R2(n##4) R2(n##5) R2(n##6) R2(n##7) R2(n##8) R2(n##9)
R20(1) R20(2) R20(3) R20(4) R20(5) R20(6)
BOTH(film_with_sound) BOTH(film_from_memory) BOTH(film_without_sound) BOTH(film_in_mono)
BOTH(large_film) BOTH(film_that_repeats) BOTH(film_on_a_screen_in_a_room) BOTH(pause_stop_and_play_again)
BOTH(t_bad_first_picture) BOTH(t_bad_later_picture) BOTH(t_bad_sound) BOTH(t_bad_first_sound)
BOTH(t_no_samples) BOTH(t_huge_next_frame) BOTH(t_huge_first_next_frame) BOTH(t_no_next_frame)
BOTH(t_huge_picture_size) BOTH(t_huge_sound_size) BOTH(t_nothing_but_zeros) BOTH(t_bad_last_picture) BOTH(t_head_version)
BOTH(t_head_frame_room) BOTH(t_head_small_room) BOTH(t_head_sound_room) BOTH(t_head_rate)
BOTH(t_head_frames) BOTH(t_head_first_frame) BOTH(t_head_parts) BOTH(t_head_part_kind)
BOTH(t_head_width) BOTH(t_head_odd_width) BOTH(t_head_height) BOTH(t_head_channels)
BOTH(t_head_frequency) BOTH(t_head_tracks)
#define T(n) {#n, n}, {"two_cores_" #n, two_##n}
#define N1(n) T(t_random_##n)
#define N10(n) N1(n##0), N1(n##1), N1(n##2), N1(n##3), N1(n##4), N1(n##5), N1(n##6), N1(n##7), N1(n##8), N1(n##9)
extern const Test t_bare[] = {
    T(film_with_sound), T(film_from_memory), T(film_without_sound), T(film_in_mono), T(large_film), T(film_that_repeats),
    T(film_on_a_screen_in_a_room), T(pause_stop_and_play_again),
    T(t_bad_first_picture), T(t_bad_later_picture), T(t_bad_sound), T(t_bad_first_sound), T(t_no_samples), T(t_huge_next_frame),
    T(t_huge_first_next_frame), T(t_no_next_frame), T(t_huge_picture_size), T(t_huge_sound_size), T(t_nothing_but_zeros), T(t_bad_last_picture),
    T(t_head_version), T(t_head_frame_room), T(t_head_small_room), T(t_head_sound_room), T(t_head_rate), T(t_head_frames),
    T(t_head_first_frame), T(t_head_parts), T(t_head_part_kind), T(t_head_width), T(t_head_odd_width), T(t_head_height),
    T(t_head_channels), T(t_head_frequency), T(t_head_tracks),
    N10(1), N10(2), N10(3), N10(4), N10(5), N10(6), TEST_LIST_END};
