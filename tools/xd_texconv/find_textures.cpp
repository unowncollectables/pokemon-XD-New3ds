#include "find_textures.h"

#include "tex_miss.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace xd::texconv {

namespace {

u32 be32(const u8* p)
{
    return u32(p[0]) << 24 | u32(p[1]) << 16 | u32(p[2]) << 8 | p[3];
}
u32 be16(const u8* p)
{
    return u32(p[0]) << 8 | p[1];
}
float beFloat(const u8* p)
{
    const u32 v = be32(p);
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}

// ---- GStexture: the game's own texture header, 0x60 bytes of it in files ----

struct GsFormat {
    u32 code;
    GxFormat gx;
    u8 bits;
};
const GsFormat kGsFormats[] = {
    {0x00, GxFormat::C4, 4},      {0x01, GxFormat::C8, 8},       {0x30, GxFormat::C14X2, 16}, {0x40, GxFormat::I4, 4},
    {0x41, GxFormat::IA4, 8},     {0x42, GxFormat::I8, 8},       {0x43, GxFormat::IA8, 16},   {0x44, GxFormat::RGB565, 16},
    {0x45, GxFormat::RGBA8, 32},  {0x90, GxFormat::RGB5A3, 16},  {0xB0, GxFormat::CMPR, 4},   {0xA0, GxFormat::I8, 8},
    {0xA1, GxFormat::I8, 8},      {0xA2, GxFormat::I8, 8},       {0xA3, GxFormat::I8, 8},
};

bool readGstexture(const u8* p, std::size_t left, GxImage& img, GxSampler& s, bool& oddMips)
{
    if (left < 0x60) {
        return false;
    }
    const u32 w = be16(p), h = be16(p + 2), bits = p[4], levels = p[5], code = be32(p + 8), tlutKind = be32(p + 0xC);
    if (!w || !h || w > 1024 || h > 1024 || !levels || levels > 8 || tlutKind > 3) {
        return false;
    }
    const GsFormat* f = std::find_if(std::begin(kGsFormats), std::end(kGsFormats), [&](const GsFormat& g) { return g.code == code; });
    if (f == std::end(kGsFormats) || f->bits != bits || be32(p + 0x10) > 2 || be32(p + 0x14) > 2 ||
        be32(p + 0x18) > 2 || be32(p + 0x1C) > 2 || be32(p + 0x20) > 2) {
        return false;
    }
    const std::size_t at = be32(p + 0x28), chain = gxChainBytes(f->gx, w, h, levels);
    if (at < 0x60 || at > left || chain > left - at) {
        return false;
    }
    img = GxImage{};
    img.data = p + at;
    img.bytes = chain;
    img.width = u16(w);
    img.height = u16(h);
    img.format = f->gx;
    img.levels = u8(levels);
    if (gxIsPaletted(f->gx)) {
        const u32 entries = f->gx == GxFormat::C4 ? 16 : f->gx == GxFormat::C8 ? 256 : 1024;
        const std::size_t tlut = be32(p + 0x48);
        if (!tlutKind || tlut < 0x60 || tlut > left || entries * 2 > left - tlut) {
            return false;
        }
        img.tlut = p + tlut;
        img.tlutEntries = entries;
        img.tlutFormat = GxTlutFormat(tlutKind - 1);
    }
    s = GxSampler{};
    s.wrapS = GxWrap(be32(p + 0x10));
    s.wrapT = GxWrap(be32(p + 0x14));
    s.maxLod = float(levels - 1);
    // The GPU gets the first level's address only and finds the others behind it, whatever the header says
    oddMips = false;
    for (u32 l = 1; l < levels; l++) {
        oddMips |= be32(p + 0x28 + l * 4) != at + gxChainBytes(f->gx, w, h, l);
    }
    return true;
}

// ---- HSD archives ----

class Hsd {
public:
    // The archive's size if one starts here, else 0
    static std::size_t sizeAt(const u8* p, std::size_t left)
    {
        if (left < 0x40) {
            return 0;
        }
        const u64 file = be32(p), data = be32(p + 4), reloc = be32(p + 8), pub = be32(p + 0xC), ext = be32(p + 0x10);
        const bool ok = file <= left && file >= 0x40 && data && !(data & 3) && reloc && reloc <= data / 4 && pub + ext &&
                        pub + ext < 0x10000 && 0x20 + data + reloc * 4 + (pub + ext) * 8 <= file && !be32(p + 0x18) &&
                        !be32(p + 0x1C);
        return ok ? std::size_t(file) : 0;
    }

    explicit Hsd(const u8* p) : m_data(p + 0x20), m_size(be32(p + 4))
    {
        const u32 n = be32(p + 8);
        for (u32 i = 0; i < n; i++) {
            m_pointers.push_back(be32(m_data + m_size + i * 4));
        }
        std::sort(m_pointers.begin(), m_pointers.end());
    }

    template <class Fn>
    u32 each(Fn fn) const
    {
        std::vector<u32> targets;
        for (const u32 at : m_pointers) {
            if (u64(at) + 4 <= m_size) {
                targets.push_back(be32(m_data + at));
            }
        }
        std::sort(targets.begin(), targets.end());
        targets.erase(std::unique(targets.begin(), targets.end()), targets.end());
        u32 found = 0;
        for (const u32 t : targets) {
            found += material(t, fn) + animation(t, fn);
        }
        return found;
    }

private:
    bool pointer(u64 at, u32& to) const
    {
        if (at + 4 > m_size || !std::binary_search(m_pointers.begin(), m_pointers.end(), u32(at))) {
            return false;
        }
        to = be32(m_data + at);
        return to < m_size;
    }
    bool image(u32 at, GxImage& img, GxSampler& s) const
    {
        u32 texels;
        if (u64(at) + 0x18 > m_size || !pointer(at, texels)) {
            return false;
        }
        const u8* p = m_data + at;
        const u32 w = be16(p + 4), h = be16(p + 6), format = be32(p + 8), mipmap = be32(p + 0xC);
        const float low = beFloat(p + 0x10), high = beFloat(p + 0x14);
        if (!w || !h || w > 1024 || h > 1024 || !gxFormatValid(format) || mipmap > 1 || !(low >= 0 && low <= 10) ||
            !(high >= 0 && high <= 10)) {
            return false;
        }
        img = GxImage{};
        img.data = m_data + texels;
        img.width = u16(w);
        img.height = u16(h);
        img.format = GxFormat(format);
        img.levels = u8(gxLevelsFor(w, h, mipmap, high));
        img.bytes = m_size - texels;
        s.minLod = low;
        s.maxLod = high;
        return gxChainBytes(img.format, w, h, img.levels) <= img.bytes;
    }
    bool palette(u32 at, GxImage& img) const
    {
        u32 colors;
        if (u64(at) + 0xE > m_size || !pointer(at, colors)) {
            return false;
        }
        const u32 format = be32(m_data + at + 4), n = be16(m_data + at + 0xC);
        if (format > 2 || !n || n > 16384 || u64(colors) + n * 2 > m_size) {
            return false;
        }
        img.tlut = m_data + colors;
        img.tlutFormat = GxTlutFormat(format);
        img.tlutEntries = n;
        return true;
    }
    template <class Fn>
    u32 material(u32 at, Fn& fn) const  // a texture object's description
    {
        u32 to, tlut;
        if (u64(at) + 0x5C > m_size || !pointer(u64(at) + 0x4C, to)) {
            return 0;
        }
        const u8* p = m_data + at;
        GxImage img;
        GxSampler s;
        if (be32(p + 0x34) > 2 || be32(p + 0x38) > 2 || be32(p + 0x48) > 1 || !image(to, img, s)) {
            return 0;
        }
        s.wrapS = GxWrap(be32(p + 0x34));
        s.wrapT = GxWrap(be32(p + 0x38));
        if (gxIsPaletted(img.format) && (!pointer(u64(at) + 0x50, tlut) || !palette(tlut, img))) {
            return 0;
        }
        fn(img, s);
        return 1;
    }
    template <class Fn>
    u32 animation(u32 at, Fn& fn) const  // pictures and palettes a texture animation switches between
    {
        u32 images, tluts = 0;
        if (u64(at) + 0x18 > m_size || be32(m_data + at + 4) > 7 || !pointer(u64(at) + 0xC, images)) {
            return 0;
        }
        const u32 ni = be16(m_data + at + 0x14), nt = be16(m_data + at + 0x16);
        const bool colors = nt && pointer(u64(at) + 0x10, tluts);
        if (!ni || ni > 1024 || nt > 1024 || (nt && !colors)) {
            return 0;
        }
        u32 found = 0;
        for (u32 i = 0; i < ni; i++) {
            u32 to;
            GxImage img;
            GxSampler s;  // the material's wrap modes are not known here
            if (!pointer(u64(images) + i * 4, to) || !image(to, img, s)) {
                return found;
            }
            if (!gxIsPaletted(img.format)) {
                fn(img, s);
                found++;
                continue;
            }
            for (u32 j = 0; j < nt; j++) {
                u32 t;
                if (pointer(u64(tluts) + j * 4, t) && palette(t, img)) {
                    fn(img, s);
                    found++;
                }
            }
        }
        return found;
    }

    const u8* m_data;
    std::size_t m_size;
    std::vector<u32> m_pointers;
};

void scan(const u8* data, std::size_t bytes, const std::string& name, const Sink& sink, FindStats& stats)
{
    const auto place = [&](std::size_t at) {
        char hex[24];
        std::snprintf(hex, sizeof hex, "+0x%zx", at);
        return name + hex;
    };
    for (std::size_t at = 0; at + 0x40 <= bytes;) {
        if (at % 0x20 == 0) {
            if (const std::size_t n = Hsd::sizeAt(data + at, bytes - at)) {
                stats.hsdArchives++;
                const std::string where = place(at);
                stats.hsdTextures += Hsd(data + at).each([&](const GxImage& i, const GxSampler& s) { sink(i, s, where); });
                at = (at + n + 0x1F) & ~std::size_t(0x1F);
                continue;
            }
        }
        GxImage img;
        GxSampler s;
        bool odd;
        if (readGstexture(data + at, bytes - at, img, s, odd)) {
            stats.gstextures++;
            stats.oddMipPointers += odd;
            sink(img, s, place(at));
            // The pictures of several headers may lie behind all of them, so step over this header only
            at += 0x60;
            continue;
        }
        at += 4;
    }
}

}  // namespace

bool unpackLzss(const u8* data, std::size_t bytes, std::vector<u8>& out)
{
    out.clear();
    if (bytes < 16 || std::memcmp(data, "LZSS", 4) != 0) {
        return false;
    }
    const std::size_t total = be32(data + 4);
    if (total > (std::size_t(64) << 20)) {
        return false;
    }
    out.reserve(total);
    u8 window[4096] = {};
    u32 at = 0xFEE, flags = 1;
    std::size_t in = 16;
    const auto put = [&](u8 b) {
        out.push_back(b);
        window[at] = b;
        at = (at + 1) & 0xFFF;
    };
    while (out.size() < total) {
        if (flags == 1) {  // eight tokens to a flag byte, lowest bit first
            if (in >= bytes) {
                return false;
            }
            flags = data[in++] | 0x100;
        }
        const bool literal = flags & 1;
        flags >>= 1;
        if (literal) {
            if (in >= bytes) {
                return false;
            }
            put(data[in++]);
        } else {
            if (bytes - in < 2) {
                return false;
            }
            const u32 from = data[in] | (data[in + 1] & 0xF0u) << 4, n = (data[in + 1] & 15u) + 3;
            in += 2;
            for (u32 i = 0; i < n && out.size() < total; i++) {
                put(window[(from + i) & 0xFFF]);
            }
        }
    }
    return true;
}

void findTextures(const u8* data, std::size_t bytes, const std::string& name, const Sink& sink, FindStats& stats)
{
    struct To {
        const Sink& sink;
        const std::string& name;
    } to{sink, name};
    const s32 misses = readMisses(
        data, bytes,
        [](void* user, const GxImage& img, const GxSampler& s) {
            const To& t = *static_cast<To*>(user);
            t.sink(img, s, t.name);
        },
        &to);
    if (misses >= 0) {
        stats.misses += u32(misses);
        return;
    }
    if (bytes < 0x60 || std::memcmp(data, "FSYS", 4) != 0) {
        scan(data, bytes, name, sink, stats);
        return;
    }
    stats.archives++;
    const u32 count = be32(data + 0xC), table = be32(data + 0x40);
    for (u32 i = 0; i < count; i++) {
        if (u64(table) + u64(i) * 4 + 4 > bytes) {
            stats.damagedMembers++;
            break;
        }
        const u32 head = be32(data + table + i * 4);
        if (u64(head) + 0x28 > bytes) {
            stats.damagedMembers++;
            continue;
        }
        const u8* h = data + head;
        const bool packed = be32(h + 0xC) & 0x80000000u;
        const std::size_t at = be32(h + 4), size = be32(packed ? h + 0x14 : h + 8);
        if (at > bytes || size > bytes - at) {
            stats.damagedMembers++;
            continue;
        }
        char id[24];
        std::snprintf(id, sizeof id, "/%08x", be32(h));
        std::vector<u8> plain;
        if (packed && !unpackLzss(data + at, size, plain)) {
            stats.damagedMembers++;
            continue;
        }
        stats.members++;
        if (packed) {
            scan(plain.data(), plain.size(), name + id, sink, stats);
        } else {
            scan(data + at, size, name + id, sink, stats);
        }
    }
}

}  // namespace xd::texconv
