/* Runs one big-endian PowerPC program: a static 32-bit ELF file that only needs
 * the system calls exit, read and write. Written for run.py, which uses it for
 * the game's save code as a GameCube would order its bytes. It knows the
 * instructions a compiler makes for plain C, not the GameCube's own (paired
 * singles), and stops at any other.
 *
 *     ppc_run PROGRAM [START END]
 *
 * With START and END (hexadecimal addresses) it also notes how the program
 * reads and writes that memory, and prints on file 4 for each byte the widths
 * used: bit 0 for one byte, bit 1 for two, bit 2 for four, bit 3 for eight. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { MEMORY = 64 << 20 };
static uint8_t* M;
static uint32_t R[32], PC, LR, CTR, CR, CA;
static double F[32];
static uint32_t s_from, s_to;
static uint8_t* s_seen;
static uint64_t s_steps;

static void stop(const char* why, uint32_t v) {
    fprintf(stderr, "ppc_run: %s 0x%08X at 0x%08X\n", why, (unsigned)v, (unsigned)PC);
    exit(4);
}
static uint8_t* at(uint32_t a, uint32_t n) {
    if (a < 0x1000 || a > MEMORY - n) stop("no memory at", a);
    if (a >= s_from && a < s_to)
        for (uint32_t i = 0; i < n; i++) s_seen[a - s_from + i] |= (uint8_t)n;
    return M + a;
}
static uint32_t r8(uint32_t a) { return *at(a, 1); }
static uint32_t r16(uint32_t a) { uint8_t* p = at(a, 2); return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t r32(uint32_t a) { uint8_t* p = at(a, 4); return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void w8(uint32_t a, uint32_t v) { *at(a, 1) = (uint8_t)v; }
static void w16(uint32_t a, uint32_t v) { uint8_t* p = at(a, 2); p[0] = (uint8_t)(v >> 8), p[1] = (uint8_t)v; }
static void w32(uint32_t a, uint32_t v) { uint8_t* p = at(a, 4); p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v; }
static uint64_t r64(uint32_t a) { uint8_t* p = at(a, 8); uint64_t v = 0; for (int i = 0; i < 8; i++) v = v << 8 | p[i]; return v; }
static void w64(uint32_t a, uint64_t v) { uint8_t* p = at(a, 8); for (int i = 7; i >= 0; i--) p[i] = (uint8_t)v, v >>= 8; }
static double as_double(uint64_t v) { double d; memcpy(&d, &v, 8); return d; }
static uint64_t bits_of(double d) { uint64_t v; memcpy(&v, &d, 8); return v; }
static double single(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
static uint32_t single_bits(double d) { float f = (float)d; uint32_t v; memcpy(&v, &f, 4); return v; }

static void set_cr(int field, uint32_t v) { int s = 28 - 4 * field; CR = (CR & ~(15u << s)) | v << s; }
static void cmp_s(int f, int32_t a, int32_t b) { set_cr(f, a < b ? 8 : a > b ? 4 : 2); }
static void cmp_u(int f, uint32_t a, uint32_t b) { set_cr(f, a < b ? 8 : a > b ? 4 : 2); }
static uint32_t rotl(uint32_t v, uint32_t n) { n &= 31; return n ? v << n | v >> (32 - n) : v; }
static uint32_t mask(uint32_t b, uint32_t e) {
    uint32_t x = 0xFFFFFFFFu >> b, y = 0xFFFFFFFFu << (31 - e);
    return b <= e ? x & y : x | y;
}
static uint32_t add3(uint32_t a, uint32_t b, uint32_t c) {
    uint64_t s = (uint64_t)a + b + c;
    CA = (uint32_t)(s >> 32);
    return (uint32_t)s;
}
static int condition(uint32_t bo, uint32_t bi) {
    if (!(bo & 4)) CTR--;
    int ctr = (bo & 4) || ((CTR != 0) ^ (bo >> 1 & 1));
    int cond = (bo & 16) || ((CR >> (31 - bi) & 1) == (bo >> 3 & 1));
    return ctr && cond;
}
static void system_call(void) {
    static uint8_t buf[1 << 20];
    uint32_t n = R[5] > sizeof buf ? sizeof buf : R[5];
    long k;
    switch (R[0]) {
    case 1:
        if (s_seen)
            for (uint32_t i = 0; i < s_to - s_from;) {
                long w = write(4, s_seen + i, s_to - s_from - i);
                if (w <= 0) exit(5);
                i += (uint32_t)w;
            }
        exit((int)R[3]);
    case 3:
        k = read((int)R[3], buf, n);
        if (k > 0) {
            if (R[4] > MEMORY - n) stop("read into", R[4]);
            memcpy(M + R[4], buf, (size_t)k);
        }
        R[3] = (uint32_t)k;
        return;
    case 4:
        if (R[4] > MEMORY - n) stop("write from", R[4]);
        R[3] = (uint32_t)write((int)R[3], M + R[4], n);
        return;
    default: stop("unknown system call", R[0]);
    }
}

/* Opcode 31: register to register. */
static void op31(uint32_t w) {
    uint32_t d = w >> 21 & 31, a = w >> 16 & 31, b = w >> 11 & 31, rc = w & 1, x = w >> 1 & 0x3FF;
    uint32_t A = R[a], B = R[b], ea = (a ? A : 0) + B, v;
#define TO_D(e) do { v = (e), R[d] = v; goto dot; } while (0)
#define TO_A(e) do { v = (e), R[a] = v; goto dot; } while (0)
    switch (x) {
    case 0: cmp_s((int)(d >> 2), (int32_t)A, (int32_t)B); return;
    case 32: cmp_u((int)(d >> 2), A, B); return;
    case 266: TO_D(A + B);
    case 40: TO_D(B - A);
    case 10: TO_D(add3(A, B, 0));
    case 8: TO_D(add3(~A, B, 1));
    case 138: TO_D(add3(A, B, CA));
    case 136: TO_D(add3(~A, B, CA));
    case 202: TO_D(add3(A, 0, CA));
    case 200: TO_D(add3(~A, 0, CA));
    case 234: TO_D(add3(A, 0xFFFFFFFFu, CA));
    case 232: TO_D(add3(~A, 0xFFFFFFFFu, CA));
    case 104: TO_D(0u - A);
    case 235: TO_D(A * B);
    case 75: TO_D((uint32_t)((int64_t)(int32_t)A * (int32_t)B >> 32));
    case 11: TO_D((uint32_t)((uint64_t)A * B >> 32));
    case 491: TO_D(B == 0 || (A == 0x80000000u && B == 0xFFFFFFFFu) ? 0 : (uint32_t)((int32_t)A / (int32_t)B));
    case 459: TO_D(B == 0 ? 0 : A / B);
    case 28: TO_A(R[d] & B);
    case 60: TO_A(R[d] & ~B);
    case 444: TO_A(R[d] | B);
    case 412: TO_A(R[d] | ~B);
    case 316: TO_A(R[d] ^ B);
    case 124: TO_A(~(R[d] | B));
    case 476: TO_A(~(R[d] & B));
    case 284: TO_A(~(R[d] ^ B));
    case 24: TO_A(B & 32 ? 0 : R[d] << (B & 31));
    case 536: TO_A(B & 32 ? 0 : R[d] >> (B & 31));
    case 792: case 824: {
        uint32_t n = x == 824 ? b : B & 63;
        int32_t s = (int32_t)R[d];
        CA = s < 0 && (n > 31 || (n && ((uint32_t)s << (32 - n)) != 0));
        TO_A((uint32_t)(n > 31 ? s >> 31 : s >> n));
    }
    case 26: TO_A(R[d] ? (uint32_t)__builtin_clz(R[d]) : 32);
    case 954: TO_A((uint32_t)(int32_t)(int8_t)R[d]);
    case 922: TO_A((uint32_t)(int32_t)(int16_t)R[d]);
    case 23: R[d] = r32(ea); return;
    case 55: R[d] = r32(ea), R[a] = ea; return;
    case 87: R[d] = r8(ea); return;
    case 119: R[d] = r8(ea), R[a] = ea; return;
    case 279: R[d] = r16(ea); return;
    case 311: R[d] = r16(ea), R[a] = ea; return;
    case 343: R[d] = (uint32_t)(int32_t)(int16_t)r16(ea); return;
    case 375: R[d] = (uint32_t)(int32_t)(int16_t)r16(ea), R[a] = ea; return;
    case 151: w32(ea, R[d]); return;
    case 183: w32(ea, R[d]), R[a] = ea; return;
    case 215: w8(ea, R[d]); return;
    case 247: w8(ea, R[d]), R[a] = ea; return;
    case 407: w16(ea, R[d]); return;
    case 439: w16(ea, R[d]), R[a] = ea; return;
    case 534: R[d] = __builtin_bswap32(r32(ea)); return;
    case 790: R[d] = __builtin_bswap16((uint16_t)r16(ea)); return;
    case 662: w32(ea, __builtin_bswap32(R[d])); return;
    case 918: w16(ea, __builtin_bswap16((uint16_t)R[d])); return;
    case 535: F[d] = single(r32(ea)); return;
    case 567: F[d] = single(r32(ea)), R[a] = ea; return;
    case 599: F[d] = as_double(r64(ea)); return;
    case 631: F[d] = as_double(r64(ea)), R[a] = ea; return;
    case 663: w32(ea, single_bits(F[d])); return;
    case 695: w32(ea, single_bits(F[d])), R[a] = ea; return;
    case 727: w64(ea, bits_of(F[d])); return;
    case 759: w64(ea, bits_of(F[d])), R[a] = ea; return;
    case 983: w32(ea, (uint32_t)bits_of(F[d])); return;
    case 19: R[d] = CR; return;
    case 144: {
        uint32_t m = 0;
        for (int i = 0; i < 8; i++) if (w >> (12 + i) & 1) m |= 15u << 4 * i;
        CR = (CR & ~m) | (R[d] & m);
        return;
    }
    case 339: case 467: {
        uint32_t spr = b << 5 | a, *p = spr == 8 ? &LR : spr == 9 ? &CTR : NULL;
        if (spr == 1) { if (x == 339) R[d] = CA << 29; else CA = R[d] >> 29 & 1; return; }
        if (!p) stop("special register", spr);
        if (x == 339) R[d] = *p; else *p = R[d];
        return;
    }
    default: stop("unknown instruction", w);
    }
dot:
    if (rc) cmp_s(0, (int32_t)v, 0);
}

static void floats(uint32_t w, uint32_t op) {
    uint32_t d = w >> 21 & 31, a = w >> 16 & 31, b = w >> 11 & 31, c = w >> 6 & 31, x = w >> 1 & 0x3FF;
    double v;
    if (w & 1) stop("unknown instruction", w);
    switch (x & 31) {
    case 18: v = F[a] / F[b]; goto set;
    case 20: v = F[a] - F[b]; goto set;
    case 21: v = F[a] + F[b]; goto set;
    case 22: v = sqrt(F[b]); goto set;
    case 25: v = F[a] * F[c]; goto set;
    case 28: v = op == 59 ? fmaf((float)F[a], (float)F[c], (float)-F[b]) : fma(F[a], F[c], -F[b]); goto set;
    case 29: v = op == 59 ? fmaf((float)F[a], (float)F[c], (float)F[b]) : fma(F[a], F[c], F[b]); goto set;
    case 30: v = op == 59 ? -fmaf((float)F[a], (float)F[c], (float)-F[b]) : -fma(F[a], F[c], -F[b]); goto set;
    case 31: v = op == 59 ? -fmaf((float)F[a], (float)F[c], (float)F[b]) : -fma(F[a], F[c], F[b]); goto set;
    case 23: if (op == 63) { F[d] = F[a] >= 0 ? F[c] : F[b]; return; }
    }
    if (op == 59) stop("unknown instruction", w);
    switch (x) {
    case 0: case 32: set_cr((int)(d >> 2), isnan(F[a]) || isnan(F[b]) ? 1 : F[a] < F[b] ? 8 : F[a] > F[b] ? 4 : 2); return;
    case 12: F[d] = (float)F[b]; return;
    case 14: case 15: {
        double r = x == 15 ? trunc(F[b]) : nearbyint(F[b]);
        int32_t i = isnan(r) || r <= -2147483648.0 ? INT32_MIN : r >= 2147483647.0 ? INT32_MAX : (int32_t)r;
        F[d] = as_double(0xFFF8000000000000ull | (uint32_t)i);
        return;
    }
    case 40: F[d] = -F[b]; return;
    case 72: F[d] = F[b]; return;
    case 136: F[d] = -fabs(F[b]); return;
    case 264: F[d] = fabs(F[b]); return;
    case 583: F[d] = as_double(0); return;       /* status register: nothing noted, nearest */
    case 711: case 70: case 38: return;
    default: stop("unknown instruction", w);
    }
set:
    F[d] = op == 59 ? (float)v : v;
}

static void run(void) {
    for (;;) {
        if (PC & 3 || PC < 0x1000 || PC > MEMORY - 4) stop("no code at", PC);
        const uint8_t* p = M + PC;
        uint32_t w = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
        uint32_t op = w >> 26, d = w >> 21 & 31, a = w >> 16 & 31, u = w & 0xFFFF, next = PC + 4, ea, v;
        uint32_t s = (uint32_t)(int32_t)(int16_t)u;
        if (++s_steps > 4000000000ull) stop("does not end, step", 0);
        ea = (a ? R[a] : 0) + s;
        switch (op) {
        case 7: R[d] = R[a] * s; break;
        case 8: R[d] = add3(~R[a], s, 1); break;
        case 10: cmp_u((int)(d >> 2), R[a], u); break;
        case 11: cmp_s((int)(d >> 2), (int32_t)R[a], (int32_t)s); break;
        case 12: R[d] = add3(R[a], s, 0); break;
        case 13: R[d] = add3(R[a], s, 0), cmp_s(0, (int32_t)R[d], 0); break;
        case 14: R[d] = ea; break;
        case 15: R[d] = (a ? R[a] : 0) + (u << 16); break;
        case 16:
            v = (w & 0xFFFC) | (w & 0x8000 ? 0xFFFF0000u : 0);
            if (condition(d, a)) { if (!(w & 2)) v += PC; if (w & 1) LR = PC + 4; next = v; }
            else if (w & 1) LR = PC + 4;
            break;
        case 17: system_call(); break;
        case 18:
            v = (w & 0x03FFFFFC) | (w & 0x02000000 ? 0xFC000000u : 0);
            if (!(w & 2)) v += PC;
            if (w & 1) LR = PC + 4;
            next = v;
            break;
        case 19: {
            uint32_t x = w >> 1 & 0x3FF, b = w >> 11 & 31;
            uint32_t A = CR >> (31 - a) & 1, B = CR >> (31 - b) & 1;
            if (x == 16 || x == 528) {
                uint32_t to = x == 16 ? LR : CTR;
                int go = condition(d, a);
                if (w & 1) LR = PC + 4;
                if (go) next = to & ~3u;
                break;
            }
            if (x == 150) break;
            if (x == 0) { v = CR >> (28 - 4 * (a >> 2)) & 15; set_cr((int)(d >> 2), v); break; }
            switch (x) {
            case 257: v = A & B; break;
            case 449: v = A | B; break;
            case 193: v = A ^ B; break;
            case 289: v = !(A ^ B); break;
            case 33: v = !(A | B); break;
            case 225: v = !(A & B); break;
            case 129: v = A & !B; break;
            case 417: v = A | !B; break;
            default: stop("unknown instruction", w); v = 0;
            }
            CR = (CR & ~(1u << (31 - d))) | v << (31 - d);
            break;
        }
        case 20: case 21: case 23: {
            uint32_t b = w >> 11 & 31, m = mask(w >> 6 & 31, w >> 1 & 31), r = rotl(R[d], op == 23 ? R[b] : b);
            R[a] = op == 20 ? (R[a] & ~m) | (r & m) : r & m;
            if (w & 1) cmp_s(0, (int32_t)R[a], 0);
            break;
        }
        case 24: R[a] = R[d] | u; break;
        case 25: R[a] = R[d] | u << 16; break;
        case 26: R[a] = R[d] ^ u; break;
        case 27: R[a] = R[d] ^ u << 16; break;
        case 28: R[a] = R[d] & u, cmp_s(0, (int32_t)R[a], 0); break;
        case 29: R[a] = R[d] & u << 16, cmp_s(0, (int32_t)R[a], 0); break;
        case 31: op31(w); break;
        case 32: R[d] = r32(ea); break;
        case 33: R[d] = r32(ea), R[a] = ea; break;
        case 34: R[d] = r8(ea); break;
        case 35: R[d] = r8(ea), R[a] = ea; break;
        case 36: w32(ea, R[d]); break;
        case 37: w32(ea, R[d]), R[a] = ea; break;
        case 38: w8(ea, R[d]); break;
        case 39: w8(ea, R[d]), R[a] = ea; break;
        case 40: R[d] = r16(ea); break;
        case 41: R[d] = r16(ea), R[a] = ea; break;
        case 42: R[d] = (uint32_t)(int32_t)(int16_t)r16(ea); break;
        case 43: R[d] = (uint32_t)(int32_t)(int16_t)r16(ea), R[a] = ea; break;
        case 44: w16(ea, R[d]); break;
        case 45: w16(ea, R[d]), R[a] = ea; break;
        case 46: for (uint32_t i = d; i < 32; i++, ea += 4) { v = r32(ea); R[i] = v; } break;
        case 47: for (uint32_t i = d; i < 32; i++, ea += 4) w32(ea, R[i]); break;
        case 48: F[d] = single(r32(ea)); break;
        case 49: F[d] = single(r32(ea)), R[a] = ea; break;
        case 50: F[d] = as_double(r64(ea)); break;
        case 51: F[d] = as_double(r64(ea)), R[a] = ea; break;
        case 52: w32(ea, single_bits(F[d])); break;
        case 53: w32(ea, single_bits(F[d])), R[a] = ea; break;
        case 54: w64(ea, bits_of(F[d])); break;
        case 55: w64(ea, bits_of(F[d])), R[a] = ea; break;
        case 59: case 63: floats(w, op); break;
        default: stop("unknown instruction", w);
        }
        PC = next;
    }
}

int main(int argc, char** argv) {
    if (argc != 2 && argc != 4) return 2;
    FILE* f = fopen(argv[1], "rb");
    static uint8_t e[32 << 20];
    size_t n = f ? fread(e, 1, sizeof e, f) : 0;
    if (n < 52 || memcmp(e, "\177ELF\1\2\1", 7) || e[19] != 20) {
        fprintf(stderr, "ppc_run: not a big-endian PowerPC program\n");
        return 2;
    }
    fclose(f);
    M = calloc(1, MEMORY);
    if (!M) return 2;
#define E32(o) ((uint32_t)e[o] << 24 | (uint32_t)e[(o) + 1] << 16 | (uint32_t)e[(o) + 2] << 8 | e[(o) + 3])
    PC = E32(24);
    uint32_t table = E32(28), count = (uint32_t)e[44] << 8 | e[45];
    for (uint32_t i = 0; i < count; i++) {
        uint32_t o = table + 32 * i;
        if (o + 32 > n || E32(o) != 1) continue;
        uint32_t from = E32(o + 4), to = E32(o + 8), size = E32(o + 16);
        if (from + size > n || to > MEMORY - 0x200000 || size > MEMORY - 0x200000 - to) stop("the program does not fit, it wants", to);
        memcpy(M + to, e + from, size);
    }
    if (argc == 4) {
        s_from = (uint32_t)strtoul(argv[2], 0, 16), s_to = (uint32_t)strtoul(argv[3], 0, 16);
        s_seen = calloc(1, s_to - s_from);
    }
    R[1] = MEMORY - 0x1000;
    run();
}
