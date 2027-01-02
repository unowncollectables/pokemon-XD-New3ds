/* The movie decoder against films of our own making.
 *   test_movies PART [SEED]      PART: pictures sound file damage screen player
 *   test_movies dump FOLDER      writes films and our decode of them for outside_decoders.py */
#include "make_movie.h"

#include "xd_movie.h"
#include "xd_movie_screen.h"
#include "xd_thp.h"

#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int THPInit(void);

static unsigned long s_checks;
static uint32_t s_rnd = 1;
static uint32_t rnd(void) { return s_rnd = s_rnd * 1664525u + 1013904223u, s_rnd >> 8; }
#define CHECK(c) (s_checks++, (c) ? (void)0 : (printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c), exit(1)))
static void same(int line, const char *what, long long have, long long want)
{
    s_checks++;
    if (have != want) printf("FAILED %s:%d: %s is %lld, not %lld\n", __FILE__, line, what, have, want), exit(1);
}
#define EQ(a, b) same(__LINE__, #a, (long long)(a), (long long)(b))

static void *get(size_t n) { void *p = malloc(n ? n : 1); if (!p) abort(); return p; }

/* Planes with a guard on each side that has to stay as it was. */
enum { GUARD = 256 };
typedef struct { uint8_t *base[3], *plane[3]; size_t n[3]; } Planes;
static Planes planes_new(unsigned w, unsigned h)
{
    Planes p;
    for (int i = 0; i < 3; i++) {
        p.n[i] = (size_t)w * h / (i ? 4 : 1);
        p.base[i] = get(p.n[i] + 2 * GUARD);
        memset(p.base[i], 0xC3, p.n[i] + 2 * GUARD);
        p.plane[i] = p.base[i] + GUARD;
    }
    return p;
}
static void planes_free(Planes *p)
{
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < GUARD; k++) { CHECK(p->base[i][k] == 0xC3); CHECK(p->plane[i][p->n[i] + (size_t)k] == 0xC3); }
        free(p->base[i]);
    }
}

/* ---- pictures ---- */

/* The transform by its definition, in doubles. */
static double wave[8][8];
static void reference(const double *c, double out[64])
{
    if (wave[0][0] == 0)
        for (int x = 0; x < 8; x++) for (int u = 0; u < 8; u++) wave[x][u] = (u ? 0.5 : sqrt(0.125)) * cos((2 * x + 1) * u * acos(-1.0) / 16);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            double s = 0;
            for (int v = 0; v < 8; v++) for (int u = 0; u < 8; u++) s += wave[y][v] * wave[x][u] * c[v * 8 + u];
            out[y * 8 + x] = s + 128;
        }
}

static unsigned long s_pixels, s_off;
static double s_worst;

static void picture(unsigned w, unsigned h, int frame, const PictureOptions *o)
{
    static XdThpDecoder d;
    Planes in = planes_new(w, h), lines = planes_new(w, h), tiles = planes_new(w, h);
    const uint8_t *const from[3] = {in.plane[0], in.plane[1], in.plane[2]};
    Coefficients c;
    MovieBytes b = {0};
    draw_frame(in.plane[0], in.plane[1], in.plane[2], (int)w, (int)h, frame);
    make_picture(&b, from, (int)w, (int)h, o, &c);
    xd_thp_decoder_init(&d);
    d.nearest = frame & 1;
    /* in a block of exactly its size, so that reading past the end is noticed */
    uint8_t *exact = get(b.n);
    memcpy(exact, b.p, b.n);
    EQ(xd_thp_picture(&d, exact, b.n, w, h, lines.plane, XD_THP_LINES), XD_THP_OK);
    EQ(d.loose_end, o->no_end);
    EQ(xd_thp_picture(&d, exact, b.n, w, h, tiles.plane, XD_THP_TILES), XD_THP_OK);
    free(exact);
    for (int i = 0; i < c.n; i++) {
        double want[64];
        const int m = i / 6, k = i % 6, p = k < 4 ? 0 : k - 3;
        const unsigned mx = (unsigned)m % (w / 16), my = (unsigned)m / (w / 16), stride = p ? w / 2 : w;
        const unsigned bx = p ? mx * 8 : mx * 16 + (unsigned)(k & 1) * 8, by = p ? my * 8 : my * 16 + (unsigned)(k >> 1) * 8;
        reference(c.c[i], want);
        for (unsigned y = 0; y < 8; y++)
            for (unsigned x = 0; x < 8; x++) {
                const unsigned px = bx + x, py = by + y;
                const int have = lines.plane[p][py * stride + px];
                double v = want[y * 8 + x] + (d.nearest ? 0.5 : 0);
                v = v < 0 ? 0 : v > 255.999 ? 255.999 : v;
                /* how far the exact value is outside the step that was chosen */
                const double off = v < have ? have - v : v >= have + 1 ? v - have - 1 : 0;
                if (off > s_worst) s_worst = off;
                CHECK(off < 0.13);
                s_pixels++, s_off += (int)v != have;
                /* the same byte in the GameCube's tiles, 8 across and 4 down */
                EQ(tiles.plane[p][(py / 4 * (stride / 8) + px / 8) * 32 + py % 4 * 8 + px % 8], have);
            }
    }
    free(c.c);
    bytes_free(&b);
    planes_free(&in), planes_free(&lines), planes_free(&tiles);
}

static void pictures(void)
{
    static const int step[] = {1, 2, 5, 12, 30, 80};
    static const unsigned size[][2] = {{16, 16}, {32, 16}, {16, 48}, {160, 112}, {304, 160}};
    int f = 0;
    for (unsigned s = 0; s < 6; s++)
        for (unsigned z = 0; z < 5; z++)
            for (int k = 0; k < 6; k++, f++) {
                const PictureOptions o = {.step = step[s], .restart = k == 1 ? 1 : k == 2 ? 7 : 0, .one_table = k == 3,
                                          .extra_marks = k & 1, .no_end = k == 4, .deep_codes = k == 5};
                picture(size[z][0], size[z][1], f + (int)(rnd() % 100), &o);
            }
    const PictureOptions o = {.step = 8};
    picture(640, 448, 7, &o), picture(640, 480, 8, &o), picture(672, 16, 9, &o);
    printf("%lu pixels, %.3f %% not the rounding of the exact value, never more than %.3f of a level outside it\n",
           s_pixels, 100.0 * (double)s_off / (double)s_pixels, s_worst);
}

/* ---- sound ---- */

/* Straight from the format's definition, one nibble at a time, in 64 bits. */
static void plain_sound(const uint8_t *b, unsigned ch, int16_t *out, unsigned n)
{
    const uint8_t *d = b + 80 + (ch ? (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3] : 0);
    long long h1 = (int16_t)(b[72 + 4 * ch] << 8 | b[73 + 4 * ch]), h2 = (int16_t)(b[74 + 4 * ch] << 8 | b[75 + 4 * ch]);
    for (unsigned i = 0; i < n; i++) {
        const uint8_t *f = d + i / 14 * 8;
        const unsigned at = i % 14, byte = f[1 + at / 2];
        int nib = at & 1 ? byte & 15 : byte >> 4;
        const uint8_t *c = b + 8 + 32 * ch + 4 * (f[0] >> 4 & 7);
        if (nib > 7) nib -= 16;
        long long v = (long long)nib * (1LL << (f[0] & 15)) * 2048 + 1024 + (int16_t)(c[0] << 8 | c[1]) * h1 + (int16_t)(c[2] << 8 | c[3]) * h2;
        v = v >= 0 ? v / 2048 : -((-v + 2047) / 2048);
        v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
        h2 = h1, h1 = v;
        out[i] = (int16_t)v;
    }
}

static void sound(void)
{
    for (int t = 0; t < 400; t++) {
        const int channels = 1 + (int)(rnd() & 1), n = 1 + (int)(rnd() % 2000);
        int16_t *in = get((size_t)(n * channels) * 2), past[2][2] = {{(int16_t)rnd(), (int16_t)rnd()}, {(int16_t)rnd(), (int16_t)rnd()}};
        MovieBytes b = {0};
        double wrong = 0, loud = 0;
        for (int i = 0; i < n; i++) for (int c = 0; c < channels; c++) in[i * channels + c] = sound_at(t % 3, c, i + 100 * t, 32000);
        make_sound(&b, in, n, channels, past);
        if (t % 4 == 3) /* sounds nobody would make: any coefficients, any frames */
            for (size_t i = 8; i < b.n; i++) b.p[i] = (uint8_t)rnd();
        uint8_t *exact = get(b.n);
        memcpy(exact, b.p, b.n);
        int16_t *out = get(((size_t)n + 1) * 4), *want = get((size_t)n * 2);
        uint32_t got;
        out[2 * n] = 77;
        EQ(xd_thp_sound(out, (uint32_t)n, exact, b.n, &got), XD_THP_OK);
        EQ(got, n), EQ(out[2 * n], 77);
        for (unsigned c = 0; c < 2; c++) {
            const unsigned from = channels == 2 ? c : 0;
            plain_sound(exact, from, want, (unsigned)n);
            for (int i = 0; i < n; i++) {
                EQ(out[2 * i + (c ? 0 : 1)], want[i]); /* the second channel comes first */
                const double e = want[i] - in[i * channels + (int)from];
                if (i > 28) wrong += e * e, loud += (double)in[i * channels + (int)from] * in[i * channels + (int)from];
            }
        }
        if (t % 4 != 3 && n > 200) CHECK(wrong < loud / 1000); /* and it is the sound that went in */
        EQ(xd_thp_sound(out, (uint32_t)n - 1, exact, b.n, &got), XD_THP_SOUND); /* no room for it */
        const size_t need = 80 + (size_t)(channels == 2 ? (n + 13) / 14 * 8 : 0) + (size_t)(n - 1) / 14 * 8 + (size_t)((n - 1) % 14) / 2 + 2;
        for (size_t cut = 0; cut < b.n; cut += 1 + rnd() % 40) {
            uint8_t *less = get(cut);
            memcpy(less, exact, cut);
            const int e = xd_thp_sound(out, (uint32_t)n, less, cut, &got);
            CHECK(cut < need ? e != XD_THP_OK && got == 0 : e == XD_THP_OK);
            free(less);
        }
        free(in), free(exact), free(out), free(want), bytes_free(&b);
    }
}

/* ---- the file ---- */

static void file(void)
{
    MovieOptions o = {.width = 96, .height = 64, .frames = 9, .rate = 29.97f, .channels = 2, .frequency = 32000, .tracks = 3, .picture = {.step = 10}};
    static XdThpDecoder d;
    xd_thp_decoder_init(&d);
    for (int k = 0; k < 3; k++) {
        o.channels = 2 - k, o.tracks = k == 2 ? 0 : 3 - k;
        MovieBytes b = {0};
        uint32_t at[9];
        XdThpHeader h;
        const char *why;
        make_movie(&b, &o, at);
        EQ(xd_thp_header_read(&h, b.p, b.n), XD_THP_OK);
        EQ(xd_thp_header_check(&h, &why), XD_THP_OK);
        EQ(h.width, 96), EQ(h.height, 64), EQ(h.frames, 9), EQ(xd_thp_has_sound(&h), k < 2);
        CHECK(h.rate == 29.97f);
        const uint8_t *p = b.p + h.data_at;
        uint32_t size = h.first_bytes, total = 0;
        for (unsigned f = 0; f < h.frames; f++) {
            XdThpFrame x;
            Planes out = planes_new(96, 64);
            EQ(p - b.p, at[f]);
            EQ(xd_thp_frame_read(&h, p, size, f + 1 == h.frames, &x), XD_THP_OK);
            EQ(xd_thp_picture(&d, x.picture, x.picture_bytes, 96, 64, out.plane, XD_THP_LINES), XD_THP_OK);
            EQ(d.loose_end, 0);
            for (unsigned t = 0; t < h.tracks; t++) {
                int16_t s[4096];
                uint32_t n;
                EQ(xd_thp_sound(s, h.sound_samples, x.sound + t * x.sound_bytes, x.sound_bytes, &n), XD_THP_OK);
                CHECK(abs(s[2 * 500 + 1] - sound_at((int)t, 0, total + 500, 32000)) < 900);
                if (t + 1 == h.tracks) total += n;
            }
            planes_free(&out);
            p += size, size = x.next_bytes;
        }
        EQ(p - b.p, b.n), EQ(size, h.first_bytes); /* round to the first again */
        EQ(xd_thp_header_read(&h, b.p, 0x5F), XD_THP_SHORT);
        b.p[5] = 1, b.p[6] = 0, EQ(xd_thp_header_read(&h, b.p, b.n), XD_THP_VERSION);
        b.p[0] = 'R', EQ(xd_thp_header_read(&h, b.p, b.n), XD_THP_SYNTAX);
        bytes_free(&b);
    }
}

/* ---- damage: any result will do but a crash, a write outside, or a success that is not one ---- */

static void damage(void)
{
    enum { W = 64, H = 48 };
    static XdThpDecoder d;
    const PictureOptions kinds[] = {{.step = 10}, {.step = 2, .restart = 3}, {.step = 4, .deep_codes = 1, .extra_marks = 1}, {.step = 20, .one_table = 1}};
    unsigned long refused = 0, passed = 0, by_mark = 0;
    xd_thp_decoder_init(&d);
    for (unsigned k = 0; k < 4; k++) {
        Planes in = planes_new(W, H), out = planes_new(W, H);
        const uint8_t *const from[3] = {in.plane[0], in.plane[1], in.plane[2]};
        MovieBytes b = {0};
        draw_frame(in.plane[0], in.plane[1], in.plane[2], W, H, 3);
        make_picture(&b, from, W, H, &kinds[k], NULL);
        /* cut off at every length: only the end mark may be missing */
        for (size_t cut = 0; cut <= b.n; cut++) {
            uint8_t *less = get(cut);
            memcpy(less, b.p, cut);
            const int e = xd_thp_picture(&d, less, cut, W, H, out.plane, XD_THP_LINES);
            if (cut + 2 < b.n) CHECK(e != XD_THP_OK);
            else EQ(e, XD_THP_OK), EQ(d.loose_end, cut < b.n);
            free(less);
        }
        /* bytes changed, dropped and doubled */
        uint8_t *bad = get(b.n + 1);
        for (int t = 0; t < 30000; t++) {
            size_t n = b.n;
            memcpy(bad, b.p, n);
            const int kind = t % 8;
            const size_t at = kind < 3 ? rnd() % 700 % n : rnd() % n; /* the tables are at the front */
            if (kind == 7) memmove(bad + at, bad + at + 1, n - at - 1), n--;
            else if (kind == 6) memmove(bad + at + 1, bad + at, n - at), n++;
            else for (int c = 0; c <= kind; c++) bad[(at + rnd() % 50 * (unsigned)c) % n] = (uint8_t)rnd();
            uint8_t *exact = get(n);
            memcpy(exact, bad, n);
            const int e = xd_thp_picture(&d, exact, n, W, H, out.plane, t & 1 ? XD_THP_TILES : XD_THP_LINES);
            CHECK(e >= 0 && e < XD_THP_ERRORS);
            if (e) refused++; else passed++, by_mark += (unsigned long)d.loose_end;
            free(exact);
        }
        /* the right picture for another film */
        EQ(xd_thp_picture(&d, b.p, b.n, W, H + 16, out.plane, XD_THP_LINES), XD_THP_SIZE);
        EQ(xd_thp_picture(&d, b.p, b.n, W + 8, H, out.plane, XD_THP_LINES), XD_THP_SIZE);
        free(bad), bytes_free(&b), planes_free(&in), planes_free(&out);
    }
    printf("%lu damaged pictures refused, %lu decoded to something, %lu of those without an end mark in place\n", refused, passed, by_mark);

    /* headers and frame blocks with any numbers in them */
    MovieOptions o = {.width = 32, .height = 32, .frames = 3, .rate = 30, .channels = 2, .frequency = 32000, .tracks = 2, .picture = {.step = 10}};
    MovieBytes b = {0};
    make_movie(&b, &o, NULL);
    unsigned long usable = 0;
    for (int t = 0; t < 200000; t++) {
        uint8_t head[0x60];
        XdThpHeader h;
        XdThpFrame x;
        const char *why = NULL;
        memcpy(head, b.p, sizeof head);
        for (int c = 0; c <= t % 3; c++) head[8 + rnd() % 0x58] = (uint8_t)(rnd() % 4 ? rnd() % 4 : rnd());
        EQ(xd_thp_header_read(&h, head, sizeof head), XD_THP_OK);
        const int e = xd_thp_header_check(&h, &why);
        CHECK(why && *why);
        if (e) continue;
        usable++;
        CHECK(h.width <= 672 && h.height <= 576 && h.parts <= 2 && h.frames && h.first_bytes <= h.frame_bytes);
        const size_t n = rnd() % 400;
        uint8_t *block = get(n);
        for (size_t i = 0; i < n; i++) block[i] = (uint8_t)(i < 16 && i % 4 < 2 ? 0 : rnd());
        if (xd_thp_frame_read(&h, block, n, t & 1, &x) == XD_THP_OK) {
            CHECK(x.picture + x.picture_bytes <= block + n);
            if (h.parts == 2) CHECK(x.sound + (size_t)x.sound_bytes * h.tracks <= block + n);
            CHECK((t & 1) || x.next_bytes <= h.frame_bytes);
        }
        free(block);
    }
    CHECK(usable > 1000);
    bytes_free(&b);
}

/* ---- the screen ---- */

static int s_fail, s_asked, s_wrote;
static int half_convert(const XdMovieJob *j) { s_asked++; if (s_fail) return 1; xd_movie_convert(j); return 0; }
static void half_wrote(const void *p, size_t n) { (void)p, (void)n; s_wrote++; }
static void *half_alloc(size_t n) { return xd_movie_by_cpu.alloc(n); }
static void half_release(void *p) { xd_movie_by_cpu.release(p); }
static const XdMovieConverter s_half = {half_alloc, half_release, half_convert, half_wrote};

static void put(const uint8_t *y, const uint8_t *u, const uint8_t *v, unsigned w, unsigned h)
{
    XdMovieJob j = {.y = y, .u = u, .v = v};
    EQ(xd_movie_screen_reserve(y, w, h, &j), 0);
    CHECK(xd_movie_screen_get(y) == NULL); /* not before it is done */
    xd_movie_screen_fill(&j);
    xd_movie_screen_done(y);
}

static void screen(void)
{
    enum { W = 176, H = 80, TW = 256, TH = 128 };
    Planes in = planes_new(W, H);
    for (int t = 0; t < 40; t++) {
        for (int p = 0; p < 3; p++) for (size_t i = 0; i < in.n[p]; i++) in.plane[p][i] = (uint8_t)(rnd() % 8 ? rnd() : rnd() % 2 * 255);
        if (t == 20) xd_movie_set_converter(&s_half);
        s_fail = t % 3 == 1;
        put(in.plane[0], in.plane[1], in.plane[2], W, H);
        CHECK(xd_movie_screen_get(in.plane[1]) == NULL);
        const XdMovieTexture *x = xd_movie_screen_get(in.plane[0]);
        CHECK(x != NULL);
        EQ(x->tex_width, TW), EQ(x->tex_height, TH), EQ(x->width, W), EQ(x->height, H);
        for (unsigned py = 0; py < TH; py++)
            for (unsigned px = 0; px < TW; px++) {
                unsigned z = 0;
                for (unsigned i = 0; i < 3; i++) z |= (px >> i & 1) << (2 * i) | (py >> i & 1) << (2 * i + 1);
                const uint8_t *q = x->texels + ((py / 8 * (TW / 8) + px / 8) * 64 + z) * 3;
                if (px >= W || py >= H) { EQ(q[0] | q[1] | q[2], 0); continue; }
                const int l = in.plane[0][py * W + px], u = in.plane[1][py / 2 * (W / 2) + px / 2], v = in.plane[2][py / 2 * (W / 2) + px / 2];
                /* the colours of JFIF; the game's constants are close to them but not the same */
                const double r = l + 1.402 * (v - 128), g = l - 0.344136 * (u - 128) - 0.714136 * (v - 128), a = l + 1.772 * (u - 128);
                const double want[3] = {a, g, r};
                for (int c = 0; c < 3; c++) {
                    const double k = want[c] < 0 ? 0 : want[c] > 255 ? 255 : want[c];
                    CHECK(fabs(q[c] - k) <= 2.6);
                }
            }
    }
    CHECK(s_asked == 20 && s_wrote == 6 + 1 && xd_movie_converter_failures() == 6);
    /* four films with three pictures each stay apart, and a thirteenth takes the oldest place */
    s_fail = 0;
    static uint8_t many[14][16 * 16 * 3 / 2];
    for (int i = 0; i < 14; i++) {
        memset(many[i], 10 * i + 5, 256), memset(many[i] + 256, 128, 128);
        put(many[i], many[i] + 256, many[i] + 320, 16, 16);
    }
    CHECK(xd_movie_screen_get(many[0]) == NULL && xd_movie_screen_get(many[1]) == NULL);
    for (int i = 2; i < 14; i++) {
        const XdMovieTexture *x = xd_movie_screen_get(many[i]);
        CHECK(x && x->texels[0] >= 10 * i + 3 && x->texels[0] <= 10 * i + 7);
    }
    xd_movie_screen_clear();
    CHECK(xd_movie_screen_get(many[13]) == NULL);
    planes_free(&in);
}

/* ---- the calls the game makes, with a second thread ---- */

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_change = PTHREAD_COND_INITIALIZER;
static void (*s_run)(void);
static int s_state; /* 0 idle, 1 to do, 2 done, 3 stop */
static void *second_thread(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&s_lock);
    while (s_state != 3) {
        if (s_state != 1) { pthread_cond_wait(&s_change, &s_lock); continue; }
        pthread_mutex_unlock(&s_lock);
        s_run();
        pthread_mutex_lock(&s_lock);
        s_state = 2;
        pthread_cond_broadcast(&s_change);
    }
    pthread_mutex_unlock(&s_lock);
    return NULL;
}
static void set_state(int from, int to)
{
    pthread_mutex_lock(&s_lock);
    while (s_state != from) pthread_cond_wait(&s_change, &s_lock);
    s_state = to;
    pthread_cond_broadcast(&s_change);
    pthread_mutex_unlock(&s_lock);
}
static void start_run(void (*run)(void)) { s_run = run; set_state(0, 1); }
static void wait_run(void) { set_state(2, 0); }
static const XdMovieWorker s_second = {start_run, wait_run};

static char s_said[200];
int xd_time_in(int part);
int xd_time_in(int part) { return part; }
void OSReport(const char *text, ...)
{
    va_list ap;
    va_start(ap, text);
    vsnprintf(s_said, sizeof s_said, text, ap);
    va_end(ap);
}

static uint32_t sum(const uint8_t *p, size_t n) { uint32_t s = 0; while (n--) s = s * 31 + *p++; return s; }

/* Three films side by side, as the game plays them: into sets of planes that come round again,
 * each picture drawn while the next is being decoded, the read buffer overwritten at once. */
static void player(void)
{
    enum { FILMS = 3, SETS = 3, FRAMES = 12 };
    pthread_t t;
    unsigned before, pictures, loose, damaged;
    if (pthread_create(&t, NULL, second_thread, NULL)) abort();
    xd_movie_counts(&before, &loose, &damaged);
    for (int second = 0; second < 2; second++) {
        xd_movie_set_worker(second ? &s_second : NULL);
        EQ(THPInit(), 1);
        XdThpHeader h[FILMS];
        MovieBytes b[FILMS] = {{0}};
        const uint8_t *p[FILMS];
        uint32_t size[FILMS];
        static uint8_t planes[FILMS][SETS][3];
        uint8_t *buffer = get(1 << 20);
        for (int f = 0; f < FILMS; f++) {
            const MovieOptions o = {.width = 160 - 32 * f, .height = 64 + 16 * f, .frames = FRAMES, .rate = 30, .channels = 1, .frequency = 32000, .tracks = 1, .picture = {.step = 6 + f}};
            make_movie(&b[f], &o, NULL);
            EQ(xd_thp_header_read(&h[f], b[f].p, b[f].n), 0);
            EQ(xd_movie_header_ok(&h[f]), 1);
            p[f] = b[f].p + h[f].data_at, size[f] = h[f].first_bytes;
        }
        for (int n = 0; n < FRAMES; n++)
            for (int f = 0; f < FILMS; f++) {
                XdThpFrame x;
                static XdThpDecoder d;
                const unsigned w = h[f].width, k = h[f].height;
                memcpy(buffer, p[f], size[f]);
                EQ(xd_movie_frame_ok(&h[f], buffer, size[f], n + 1 == FRAMES), 1);
                EQ(xd_thp_frame_read(&h[f], buffer, size[f], n + 1 == FRAMES, &x), 0);
                /* film 1 is damaged at its 6th picture, at its very end */
                if (f == 1 && n == 5) memset(buffer + (x.picture - buffer) + x.picture_bytes / 2, 0, x.picture_bytes / 2);
                uint8_t *const y = planes[f][n % SETS];
                const int e = xd_movie_picture(&h[f], x.picture, x.picture_bytes, y, y + 1, y + 2);
                if (f == 1 && n >= 5) { /* said now, or by the film's next call; and by no other film's */
                    if (n == 5) CHECK(second ? e == 0 : e != 0);
                    if (n == 6 && second) CHECK(e != 0);
                    CHECK(n > 5 || xd_movie_finished(y) == NULL);
                    p[f] = p[f] + size[f], size[f] = x.next_bytes;
                    continue;
                }
                EQ(e, 0);
                memset(buffer, 0xEE, size[f]);
                if (n) CHECK(xd_movie_finished(planes[f][(n - 1) % SETS]) != NULL);
                if (n % 2) { p[f] += size[f], size[f] = x.next_bytes; continue; }
                const XdMovieTexture *shown = xd_movie_finished(y);
                CHECK(shown != NULL);
                Planes own = planes_new(w, k);
                uint8_t *want = calloc(1, (size_t)shown->tex_width * shown->tex_height * 3);
                if (!want) abort();
                xd_thp_decoder_init(&d);
                EQ(xd_thp_frame_read(&h[f], p[f], size[f], n + 1 == FRAMES, &x), 0);
                EQ(xd_thp_picture(&d, x.picture, x.picture_bytes, w, k, own.plane, XD_THP_LINES), 0);
                const XdMovieJob j = {own.plane[0], own.plane[1], own.plane[2], w, k, want, shown->tex_width};
                xd_movie_convert(&j);
                const size_t bytes = (size_t)shown->tex_width * shown->tex_height * 3;
                EQ(sum(shown->texels, bytes), sum(want, bytes));
                planes_free(&own), free(want);
                p[f] += size[f], size[f] = x.next_bytes;
            }
        /* nothing would be there to report damage in a movie's last picture later: it is said at once */
        {
            XdThpFrame x;
            const uint8_t *q = b[2].p + h[2].data_at;
            uint32_t z = h[2].first_bytes;
            for (int n = 0; n < FRAMES; n++) {
                memcpy(buffer, q, z);
                EQ(xd_movie_frame_ok(&h[2], buffer, z, n + 1 == FRAMES), 1);
                EQ(xd_thp_frame_read(&h[2], buffer, z, n + 1 == FRAMES, &x), 0);
                if (n + 1 == FRAMES) memset(buffer + (x.picture - buffer) + x.picture_bytes / 2, 0, x.picture_bytes / 2);
                const int e = xd_movie_picture(&h[2], x.picture, x.picture_bytes, planes[2][n % SETS], NULL, NULL);
                CHECK((n + 1 == FRAMES) == (e != 0));
                q += z, z = x.next_bytes;
            }
        }
        for (int f = 0; f < FILMS; f++) bytes_free(&b[f]);
        /* sound that is damaged comes back as silence, with an error */
        short quiet[2 * 100];
        XdThpHeader small = h[0];
        int error = 0;
        small.sound_samples = 100;
        memset(quiet, 1, sizeof quiet), memset(buffer, 0xFF, 200);
        EQ(xd_movie_sound(&small, quiet, buffer, 200, &error), 100);
        CHECK(error != 0 && quiet[0] == 0 && quiet[199] == 0 && strstr(s_said, "sound"));
        small.width = 7;
        EQ(xd_movie_header_ok(&small), 0);
        CHECK(strstr(s_said, "width") != NULL);
        free(buffer);
    }
    xd_movie_counts(&pictures, &loose, &damaged);
    CHECK(pictures > before + 2 * 24 && loose == 0 && damaged > 0);
    xd_movie_set_worker(NULL);
    set_state(0, 3);
    pthread_join(t, NULL);
}

/* ---- for the other decoders ---- */

static FILE *create(const char *folder, const char *name, const char *end)
{
    char path[600];
    snprintf(path, sizeof path, "%s/%s.%s", folder, name, end);
    FILE *f = fopen(path, "wb");
    if (!f) perror(path), exit(1);
    return f;
}
static void dump(const char *folder)
{
    static const struct { const char *name; MovieOptions o; } films[] = {
        {"plain", {320, 240, 5, 29.97f, 2, 32000, 1, {.step = 8}}},
        {"fine", {160, 112, 5, 15.0f, 2, 48000, 1, {.step = 1, .deep_codes = 1}}},
        {"coarse", {640, 480, 2, 29.97f, 2, 32000, 1, {.step = 60}}},
        {"pauses", {208, 160, 4, 25.0f, 0, 0, 0, {.step = 10, .restart = 13}}},
    };
    for (unsigned i = 0; i < 4; i++) {
        const MovieOptions *o = &films[i].o;
        MovieBytes b = {0};
        static XdThpDecoder d;
        XdThpHeader h;
        make_movie(&b, o, NULL);
        FILE *f = create(folder, films[i].name, "thp"), *v = create(folder, films[i].name, "yuv"), *s = create(folder, films[i].name, "s16");
        fwrite(b.p, 1, b.n, f), fclose(f);
        EQ(xd_thp_header_read(&h, b.p, b.n), 0);
        xd_thp_decoder_init(&d);
        d.nearest = 1;
        const uint8_t *p = b.p + h.data_at;
        uint32_t size = h.first_bytes;
        for (unsigned k = 0; k < h.frames; k++) {
            XdThpFrame x;
            Planes out = planes_new(h.width, h.height);
            EQ(xd_thp_frame_read(&h, p, size, k + 1 == h.frames, &x), 0);
            EQ(xd_thp_picture(&d, x.picture, x.picture_bytes, h.width, h.height, out.plane, XD_THP_LINES), 0);
            for (int c = 0; c < 3; c++) fwrite(out.plane[c], 1, out.n[c], v);
            if (x.sound_bytes) {
                static int16_t pairs[16384];
                uint32_t n;
                EQ(xd_thp_sound(pairs, 8192, x.sound, x.sound_bytes, &n), 0);
                fwrite(pairs, 4, n, s);
            }
            planes_free(&out);
            p += size, size = x.next_bytes;
        }
        fclose(v), fclose(s);
        /* the last picture again as an ordinary JPEG */
        Planes in = planes_new(h.width, h.height);
        const uint8_t *const from[3] = {in.plane[0], in.plane[1], in.plane[2]};
        PictureOptions as = o->picture;
        MovieBytes j = {0};
        as.as_jpeg = 1;
        draw_frame(in.plane[0], in.plane[1], in.plane[2], o->width, o->height, o->frames - 1);
        make_picture(&j, from, o->width, o->height, &as, NULL);
        f = create(folder, films[i].name, "jpg"), fwrite(j.p, 1, j.n, f), fclose(f);
        planes_free(&in), bytes_free(&j), bytes_free(&b);
    }
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*run)(void); } part[] = {
        {"pictures", pictures}, {"sound", sound}, {"file", file}, {"damage", damage}, {"screen", screen}, {"player", player}};
    if (argc == 3 && !strcmp(argv[1], "dump")) return dump(argv[2]), 0;
    for (unsigned i = 0; argc > 1 && i < sizeof part / sizeof part[0]; i++) {
        if (strcmp(argv[1], part[i].name)) continue;
        if (argc > 2) s_rnd = (uint32_t)strtoul(argv[2], NULL, 0);
        part[i].run();
        printf("%s: passed, %lu checks\n", argv[1], s_checks);
        return 0;
    }
    return fprintf(stderr, "usage: test_movies pictures|sound|file|damage|screen|player [SEED], or dump FOLDER\n"), 2;
}
