"""Decodes the same GX data and PICA data as the C++ code, written separately from the format descriptions and in
another way (whole-array numpy indexing instead of block loops), and compares every texel.

usage: test_textures --dump DIR && python3 check_decoder.py DIR
"""
import sys
import numpy as np

I4, I8, IA4, IA8, RGB565, RGB5A3, RGBA8, _, C4, C8, C14X2, _, _, _, CMPR = range(15)


def widen(v, bits):
    """Repeat the bits downwards until 8 are filled."""
    v = v.astype(np.uint32)
    out = np.zeros_like(v)
    shift = 8 - bits
    while shift > -bits:
        out |= (v << shift) if shift >= 0 else (v >> -shift)
        shift -= bits
    return out & 255


def rgba(r, g, b, a):
    return np.stack([np.broadcast_to(x, r.shape) for x in (r, g, b, a)], -1).astype(np.uint8)


def color16(v, kind):
    v = v.astype(np.uint32)
    if kind == 0:
        i = v & 255
        return rgba(i, i, i, v >> 8)
    if kind == 1:
        return rgba(widen(v >> 11, 5), widen(v >> 5 & 63, 6), widen(v & 31, 5), np.uint32(255))
    solid = rgba(widen(v >> 10 & 31, 5), widen(v >> 5 & 31, 5), widen(v & 31, 5), np.uint32(255))
    soft = rgba(widen(v >> 8 & 15, 4), widen(v >> 4 & 15, 4), widen(v & 15, 4), widen(v >> 12 & 7, 3))
    return np.where((v >> 15 == 1)[..., None], solid, soft)


def gx(data, tlut, fmt, tfmt, w, h):
    y, x = np.mgrid[0:h, 0:w]
    bw, bh, size = {I4: (8, 8, 32), C4: (8, 8, 32), CMPR: (8, 8, 32), I8: (8, 4, 32), IA4: (8, 4, 32),
                    C8: (8, 4, 32), RGBA8: (4, 4, 64)}.get(fmt, (4, 4, 32))
    base = ((y // bh) * -(-w // bw) + x // bw) * size
    n = (y % bh) * bw + x % bw
    word = lambda at: data[at].astype(np.uint32) << 8 | data[at + 1]
    palette = color16(tlut[0::2].astype(np.uint32) << 8 | tlut[1::2], tfmt) if len(tlut) else None
    if fmt in (I4, C4):
        v = np.where(n % 2 == 0, data[base + n // 2] >> 4, data[base + n // 2] & 15)
        if fmt == C4:
            return palette[v]
        v = widen(v, 4)
        return rgba(v, v, v, v)
    if fmt == I8:
        v = data[base + n]
        return rgba(v, v, v, v)
    if fmt == IA4:
        v = data[base + n]
        i = widen(v & 15, 4)
        return rgba(i, i, i, widen(v >> 4, 4))
    if fmt == C8:
        return palette[data[base + n]]
    if fmt == C14X2:
        return palette[word(base + 2 * n) & 0x3FFF]
    if fmt == RGBA8:
        return rgba(data[base + 2 * n + 1], data[base + 32 + 2 * n], data[base + 33 + 2 * n], data[base + 2 * n])
    if fmt == CMPR:
        at = base + ((y % 8) // 4 * 2 + (x % 8) // 4) * 8
        c0, c1 = word(at), word(at + 2)
        index = data[at + 4 + y % 4] >> (6 - 2 * (x % 4)) & 3
        p, q = color16(c0, 1).astype(np.uint32), color16(c1, 1).astype(np.uint32)
        four = np.stack([p, q, (5 * p + 3 * q) // 8, (3 * p + 5 * q) // 8], 0)
        three = np.stack([p, q, (p + q) // 2, (p + q) // 2], 0)
        three[3, ..., 3] = 0
        four[..., 3] = 255
        pick = np.where((c0 > c1)[None, ..., None], four, three)
        return np.take_along_axis(pick, index[None, ..., None].astype(np.int64), 0)[0].astype(np.uint8)
    return color16(word(base + 2 * n), {IA8: 0, RGB565: 1, RGB5A3: 2}[fmt])


ETC_TABLE = np.array([[2, 8], [5, 17], [9, 29], [13, 42], [18, 60], [24, 80], [33, 106], [47, 183]])


def pica(data, fmt, w, h, red):
    y, x = np.mgrid[0:h, 0:w]
    m = h - 1 - y  # memory rows run from the bottom of the picture
    tile = (m // 8) * (w // 8) + x // 8
    if fmt in (12, 13):
        block = tile * 4 + (m % 8) // 4 * 2 + (x % 8) // 4
        size = 8 if fmt == 12 else 16
        words = data.reshape(-1, size)
        v = words[:, size - 8:].copy().view("<u8")[:, 0][block]
        bx, by = x % 4, m % 4
        t = (bx * 4 + by).astype(np.uint64)
        bit = lambda k: (v >> np.uint64(k) & np.uint64(1)).astype(np.int64)
        second = np.where(bit(32) == 1, by >= 2, bx >= 2)
        out = []
        code = np.where(second, (v >> np.uint64(34) & np.uint64(7)).astype(np.int64),
                        (v >> np.uint64(37) & np.uint64(7)).astype(np.int64))
        low = (v >> t & np.uint64(1)).astype(np.int64)
        high = (v >> (t + np.uint64(16)) & np.uint64(1)).astype(np.int64)
        add = ETC_TABLE[code, low] * (1 - 2 * high)
        for k in range(3):
            b = (v >> np.uint64(56 - 8 * k) & np.uint64(255)).astype(np.int64)
            five = b >> 3
            delta = (b & 7) - 8 * ((b & 7) >= 4)
            f = np.where(second, five + delta, five) & 31
            four = np.where(second, b & 15, b >> 4)
            base = np.where(bit(33) == 1, f << 3 | f >> 2, four * 17)
            out.append(np.clip(base + add, 0, 255))
        a = np.full(w * h, 255).reshape(h, w)
        if fmt == 13:
            a64 = words[:, :8].copy().view("<u8")[:, 0][block]
            a = (a64 >> (t * np.uint64(4)) & np.uint64(15)).astype(np.int64) * 17
        return rgba(*out, a)
    z = sum(((x >> i & 1) << (2 * i)) | ((m >> i & 1) << (2 * i + 1)) for i in range(3))
    n = tile * 64 + z
    zero, full = np.zeros_like(n), np.full_like(n, 255)
    if fmt == 0:
        p = data.reshape(-1, 4)[n]
        return rgba(p[..., 3], p[..., 2], p[..., 1], p[..., 0])
    if fmt in (2, 3, 4, 5):
        v = data.view("<u2")[n].astype(np.uint32)
        if fmt == 5:
            return rgba(v >> 8, v >> 8, v >> 8, v & 255)
        if fmt == 3:
            return color16(v, 1)
        if fmt == 2:
            return rgba(widen(v >> 11, 5), widen(v >> 6 & 31, 5), widen(v >> 1 & 31, 5), (v & 1) * 255)
        return rgba(*[(v >> s & 15) * 17 for s in (12, 8, 4, 0)])
    if fmt in (7, 9):
        v = data[n].astype(np.uint32)
        if fmt == 9:
            return rgba((v >> 4) * 17, (v >> 4) * 17, (v >> 4) * 17, (v & 15) * 17)
        return rgba(v, v, v, v if red else full)
    if fmt == 10:
        v = np.where(n % 2, data[n // 2] >> 4, data[n // 2] & 15).astype(np.uint32) * 17
        return rgba(v, v, v, v if red else full)
    raise ValueError(fmt)


def main(folder):
    texels = wrong = 0
    seen = set()
    for line in open(f"{folder}/list.txt"):
        n, fmt, tfmt, w, h, pf, pw, ph, red = map(int, line.split())
        load = lambda kind: np.fromfile(f"{folder}/{n}.{kind}", np.uint8)
        a = gx(load("gx"), load("tlut"), fmt, tfmt, w, h) != load("rgba").reshape(h, w, 4)
        b = pica(load("pica"), pf, pw, ph, red) != load("back").reshape(ph, pw, 4)
        texels += a.size // 4 + b.size // 4
        wrong += int(a.any(-1).sum() + b.any(-1).sum())
        seen.add(pf)
        if a.any() or b.any():
            print(f"case {n}: GX format {fmt} {'differs' if a.any() else 'ok'}, PICA format {pf} "
                  f"{'differs' if b.any() else 'ok'}")
    print(f"{texels} texels compared, {wrong} differ; PICA formats seen: {sorted(seen)}")
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
