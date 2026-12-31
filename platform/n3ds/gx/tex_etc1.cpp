#include "tex_etc1.h"

namespace xd::tex {

namespace {

// Intensity modifiers (small, large) by table codeword
const s32 kMod[8][2] = {{2, 8}, {5, 17}, {9, 29}, {13, 42}, {18, 60}, {24, 80}, {33, 106}, {47, 183}};
// Pixel index (MSB << 1 | LSB): 0 +small, 1 +large, 2 -small, 3 -large

inline s32 modifier(u32 table, u32 index)
{
    const s32 m = kMod[table][index & 1];
    return index & 2 ? -m : m;
}
inline s32 clamp8(s32 v)
{
    return v < 0 ? 0 : v > 255 ? 255 : v;
}
inline s32 up4(s32 v)
{
    return v * 17;
}
inline s32 up5(s32 v)
{
    return v << 3 | v >> 2;
}
inline bool inSecond(bool flip, u32 x, u32 y)
{
    return flip ? y >= 2 : x >= 2;
}

struct Half {
    s32 p[8][3];
    u8 at[8];  // x * 4 + y, the specification's texel order
    u32 n;     // texels that count
    u8 count[8];
};

struct Fit {
    u32 err;
    u8 table;
    u8 index[8];
};

const u32 kNone = 0xFFFFFFFFu;

// The best table and pixel indices for one 8-bit base color; gives up once the error reaches `limit`
Fit fitBase(const Half& h, const s32 base[3], u32 limit)
{
    Fit best{limit, 0, {}};
    for (u32 t = 0; t < 8; t++) {
        s32 c[4][3];
        for (u32 i = 0; i < 4; i++) {
            const s32 m = modifier(t, i);
            for (u32 k = 0; k < 3; k++) {
                c[i][k] = clamp8(base[k] + m);
            }
        }
        u32 err = 0;
        u8 index[8];
        for (u32 j = 0; j < 8; j++) {
            index[j] = 0;
            if (!h.count[j]) {
                continue;
            }
            u32 low = kNone;
            for (u32 i = 0; i < 4; i++) {
                const s32 dr = c[i][0] - h.p[j][0], dg = c[i][1] - h.p[j][1], db = c[i][2] - h.p[j][2];
                const u32 e = u32(dr * dr + dg * dg + db * db);
                if (e < low) {
                    low = e;
                    index[j] = u8(i);
                }
            }
            err += low;
            if (err >= best.err) {
                break;
            }
        }
        if (err < best.err) {
            best.err = err;
            best.table = u8(t);
            for (u32 j = 0; j < 8; j++) {
                best.index[j] = index[j];
            }
        }
    }
    return best;
}

struct Candidate {
    s32 q[3];  // quantized base
    Fit fit;
};

const u32 kMaxCandidates = 256;
struct List {
    Candidate c[kMaxCandidates];
    u32 n = 0;
};

inline s32 quant(s32 v, s32 top)
{
    const s32 q = (clamp8(v) * top + 127) / 255;
    return q > top ? top : q;
}

void addAround(const Half& h, const s32 center[3], s32 top, s32 radius, List& list)
{
    s32 q[3];
    for (u32 k = 0; k < 3; k++) {
        q[k] = quant(center[k], top);
    }
    for (s32 dr = -radius; dr <= radius; dr++) {
        for (s32 dg = -radius; dg <= radius; dg++) {
            for (s32 db = -radius; db <= radius; db++) {
                const s32 r = q[0] + dr, g = q[1] + dg, b = q[2] + db;
                if (r < 0 || g < 0 || b < 0 || r > top || g > top || b > top || list.n == kMaxCandidates) {
                    continue;
                }
                bool seen = false;
                for (u32 i = 0; i < list.n && !seen; i++) {
                    seen = list.c[i].q[0] == r && list.c[i].q[1] == g && list.c[i].q[2] == b;
                }
                if (seen) {
                    continue;
                }
                Candidate& c = list.c[list.n++];
                c.q[0] = r;
                c.q[1] = g;
                c.q[2] = b;
                const s32 base[3] = {top == 31 ? up5(r) : up4(r), top == 31 ? up5(g) : up4(g),
                                     top == 31 ? up5(b) : up4(b)};
                c.fit = fitBase(h, base, kNone);
            }
        }
    }
}

const Candidate& lowest(const List& list)
{
    u32 at = 0;
    for (u32 i = 1; i < list.n; i++) {
        at = list.c[i].fit.err < list.c[at].fit.err ? i : at;
    }
    return list.c[at];
}

void average(const Half& h, s32 out[3])
{
    for (u32 k = 0; k < 3; k++) {
        s32 sum = 0;
        for (u32 j = 0; j < 8; j++) {
            sum += h.count[j] ? h.p[j][k] : 0;
        }
        out[k] = h.n ? (sum + s32(h.n / 2)) / s32(h.n) : 0;
    }
}

// Where the base color would sit for the indices already chosen
void recenter(const Half& h, const Fit& f, s32 out[3])
{
    for (u32 k = 0; k < 3; k++) {
        s32 sum = 0;
        for (u32 j = 0; j < 8; j++) {
            sum += h.count[j] ? h.p[j][k] - modifier(f.table, f.index[j]) : 0;
        }
        out[k] = clamp8(h.n ? (sum + s32(h.n / 2)) / s32(h.n) : 0);
    }
}

void collect(const Half& h, s32 top, EtcEffort effort, List& list)
{
    s32 center[3];
    average(h, center);
    addAround(h, center, top, effort == EtcEffort::Fast ? 0 : 1, list);
    if (effort == EtcEffort::Best) {
        for (u32 round = 0; round < 3; round++) {
            recenter(h, lowest(list).fit, center);
            const u32 before = list.n;
            addAround(h, center, top, 1, list);
            if (list.n == before) {
                break;
            }
        }
    }
}

struct Choice {
    u64 err = ~u64(0);
    bool flip = false, diff = false;
    Candidate half[2];
};

void takeIndividual(const List l[2], bool flip, Choice& best)
{
    const Candidate &a = lowest(l[0]), &b = lowest(l[1]);
    const u64 err = u64(a.fit.err) + b.fit.err;
    if (err < best.err) {
        best = {err, flip, false, {a, b}};
    }
}

void takeDifferential(const List l[2], bool flip, Choice& best)
{
    const u32 low1 = lowest(l[1]).fit.err;
    for (u32 i = 0; i < l[0].n; i++) {
        const Candidate& a = l[0].c[i];
        if (u64(a.fit.err) + low1 >= best.err) {
            continue;
        }
        for (u32 j = 0; j < l[1].n; j++) {
            const Candidate& b = l[1].c[j];
            const u64 err = u64(a.fit.err) + b.fit.err;
            bool reach = err < best.err;
            for (u32 k = 0; k < 3 && reach; k++) {
                const s32 d = b.q[k] - a.q[k];
                reach = d >= -4 && d <= 3;
            }
            if (reach) {
                best = {err, flip, true, {a, b}};
            }
        }
    }
}

}  // namespace

struct Etc1Encoder::Lists {
    List five[2], four[2];
};
Etc1Encoder::Etc1Encoder() : lists(new Lists) {}
Etc1Encoder::~Etc1Encoder() = default;

u64 Etc1Encoder::encode(const Rgba px[16], EtcEffort effort, bool skipTransparent)
{
    Choice best;
    Half half[2][2];
    for (u32 flip = 0; flip < 2; flip++) {
        u32 n[2] = {0, 0};
        half[flip][0].n = half[flip][1].n = 0;
        for (u32 x = 0; x < 4; x++) {
            for (u32 y = 0; y < 4; y++) {
                const u32 s = inSecond(flip, x, y);
                Half& h = half[flip][s];
                const Rgba& c = px[y * 4 + x];
                const u32 j = n[s]++;
                h.p[j][0] = c.r;
                h.p[j][1] = c.g;
                h.p[j][2] = c.b;
                h.at[j] = u8(x * 4 + y);
                h.count[j] = !skipTransparent || c.a != 0;
                h.n += h.count[j];
            }
        }
        List *const five = lists->five, *const four = lists->four;
        five[0].n = five[1].n = four[0].n = four[1].n = 0;
        collect(half[flip][0], 31, effort, five[0]);
        collect(half[flip][1], 31, effort, five[1]);
        const u64 before = best.err;
        takeDifferential(five, flip, best);
        // Fast tries the coarser base colors only where the two halves are too far apart for the finer ones
        if (effort != EtcEffort::Fast || best.err == before) {
            collect(half[flip][0], 15, effort, four[0]);
            collect(half[flip][1], 15, effort, four[1]);
            takeIndividual(four, flip, best);
        }
    }

    u64 v = 0;
    for (u32 k = 0; k < 3; k++) {
        const u32 a = u32(best.half[0].q[k]), b = u32(best.half[1].q[k]);
        const u32 byte = best.diff ? a << 3 | ((b - a) & 7) : a << 4 | b;
        v |= u64(byte) << (56 - 8 * k);
    }
    v |= u64(best.half[0].fit.table) << 37 | u64(best.half[1].fit.table) << 34;
    v |= u64(best.diff) << 33 | u64(best.flip) << 32;
    for (u32 s = 0; s < 2; s++) {
        for (u32 j = 0; j < 8; j++) {
            const u32 i = best.half[s].fit.index[j], at = half[best.flip][s].at[j];
            v |= u64(i >> 1) << (16 + at) | u64(i & 1) << at;
        }
    }
    return v;
}

void etc1Decode(u64 v, Rgba out[16])
{
    const bool diff = v >> 33 & 1, flip = v >> 32 & 1;
    s32 base[2][3];
    for (u32 k = 0; k < 3; k++) {
        const s32 byte = s32(v >> (56 - 8 * k) & 255);
        if (diff) {
            const s32 a = byte >> 3, d = (byte & 7) >= 4 ? (byte & 7) - 8 : byte & 7;
            base[0][k] = up5(a);
            base[1][k] = up5((a + d) & 31);
        } else {
            base[0][k] = up4(byte >> 4);
            base[1][k] = up4(byte & 15);
        }
    }
    const u32 table[2] = {u32(v >> 37 & 7), u32(v >> 34 & 7)};
    for (u32 y = 0; y < 4; y++) {
        for (u32 x = 0; x < 4; x++) {
            const u32 at = x * 4 + y, s = inSecond(flip, x, y);
            const s32 m = modifier(table[s], u32(v >> (16 + at) & 1) << 1 | u32(v >> at & 1));
            out[y * 4 + x] = {u8(clamp8(base[s][0] + m)), u8(clamp8(base[s][1] + m)), u8(clamp8(base[s][2] + m)), 255};
        }
    }
}

}  // namespace xd::tex
