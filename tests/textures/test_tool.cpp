// Tests for the offline tool's reading side, on archives built here in memory, and the way from archive to pack to
// cache. `--write DIR` leaves the made-up archives there, for trying the program itself.
#include "find_textures.h"
#include "gen_images.h"
#include "tex_cache.h"
#include "tex_miss.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <utility>

using namespace xd::tex;
using namespace xd::tex::gen;
using namespace xd::texconv;

namespace {

u32 g_checks, g_failed;
void check(bool ok, const char* what, int line)
{
    g_checks++;
    if (!ok) {
        g_failed++;
        std::printf("  FAILED line %d: %s\n", line, what);
    }
}
#define CHECK(c) check((c), #c, __LINE__)

using Bytes = std::vector<u8>;

void put32(Bytes& b, std::size_t at, u32 v)
{
    b[at] = u8(v >> 24);
    b[at + 1] = u8(v >> 16);
    b[at + 2] = u8(v >> 8);
    b[at + 3] = u8(v);
}
void put16(Bytes& b, std::size_t at, u32 v)
{
    b[at] = u8(v >> 8);
    b[at + 1] = u8(v);
}
void putFloat(Bytes& b, std::size_t at, float f)
{
    u32 v;
    std::memcpy(&v, &f, 4);
    put32(b, at, v);
}
std::size_t add(Bytes& b, const Bytes& data, std::size_t align = 32)
{
    b.resize((b.size() + align - 1) / align * align);
    const std::size_t at = b.size();
    b.insert(b.end(), data.begin(), data.end());
    return at;
}

// Literals and back references into a 4 KB window that begins at 0xFEE, as the game's unpacker expects
Bytes packLzss(const Bytes& in)
{
    Bytes body;
    std::size_t at = 0, flagAt = 0;
    u32 n = 8;
    while (at < in.size()) {
        if (n == 8) {
            flagAt = body.size();
            body.push_back(0);
            n = 0;
        }
        u32 best = 0;
        std::size_t from = 0;
        for (std::size_t s = at > 4078 ? at - 4078 : 0; s < at; s++) {
            u32 l = 0;
            while (l < 18 && at + l < in.size() && in[s + l] == in[at + l]) {
                l++;
            }
            if (l > best) {
                best = l;
                from = s;
            }
        }
        if (best >= 3) {
            const u32 w = u32(from + 0xFEE) & 0xFFF;
            body.push_back(u8(w));
            body.push_back(u8((w >> 4 & 0xF0) | (best - 3)));
            at += best;
        } else {
            body[flagAt] |= u8(1u << n);
            body.push_back(in[at++]);
        }
        n++;
    }
    Bytes out(16);
    std::memcpy(out.data(), "LZSS", 4);
    put32(out, 4, u32(in.size()));
    put32(out, 8, u32(body.size() + 16));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

struct Made {
    Bytes texels, tlut;
    GxImage img;
    GxSampler sampler;
};
Made make(GxFormat f, u32 w, u32 h, u32 levels, u32 seed)
{
    Made m;
    const Bitmap b = seed & 1 ? ground(w, h, seed) : icon(w, h);
    if (gxIsPaletted(f)) {
        const Palettized p = gxPalettize(b, f, GxTlutFormat(seed % 3));
        m.texels = p.texels;
        m.tlut = p.tlut;
        m.tlut.resize(std::size_t(f == GxFormat::C4 ? 16 : f == GxFormat::C8 ? 256 : 1024) * 2);
        m.img.tlutFormat = GxTlutFormat(seed % 3);
        m.img.tlutEntries = u32(m.tlut.size() / 2);
    } else {
        m.texels = gxEncodeChain(b, f, levels);
    }
    m.img.format = f;
    m.img.width = u16(w);
    m.img.height = u16(h);
    m.img.levels = u8(levels);
    m.img.data = m.texels.data();
    m.img.bytes = m.texels.size();
    m.img.tlut = m.tlut.empty() ? nullptr : m.tlut.data();
    m.sampler.maxLod = float(levels - 1);
    return m;
}

Bytes gstextureFile(const Made& m)
{
    static const struct {
        GxFormat f;
        u32 code, bits;
    } codes[] = {{GxFormat::C4, 0, 4},         {GxFormat::C8, 1, 8},         {GxFormat::C14X2, 0x30, 16}, {GxFormat::I4, 0x40, 4},
                 {GxFormat::IA4, 0x41, 8},     {GxFormat::I8, 0x42, 8},      {GxFormat::IA8, 0x43, 16},   {GxFormat::RGB565, 0x44, 16},
                 {GxFormat::RGBA8, 0x45, 32},  {GxFormat::RGB5A3, 0x90, 16}, {GxFormat::CMPR, 0xB0, 4}};
    Bytes b(0x80);
    put16(b, 0, m.img.width);
    put16(b, 2, m.img.height);
    for (const auto& c : codes) {
        if (c.f == m.img.format) {
            b[4] = u8(c.bits);
            put32(b, 8, c.code);
        }
    }
    b[5] = m.img.levels;
    b[6] = 1;
    put32(b, 0xC, m.tlut.empty() ? 0 : u32(m.img.tlutFormat) + 1);
    put32(b, 0x10, u32(m.sampler.wrapS));
    put32(b, 0x14, u32(m.sampler.wrapT));
    put32(b, 0x18, 2);
    put32(b, 0x1C, 2);
    const std::size_t at = add(b, m.texels);
    for (u32 l = 0; l < m.img.levels; l++) {
        put32(b, 0x28 + l * 4, u32(at + gxChainBytes(m.img.format, m.img.width, m.img.height, l)));
    }
    if (!m.tlut.empty()) {
        const std::size_t t = add(b, m.tlut);
        put32(b, 0x48, u32(t));
    }
    return b;
}

// Two materials' textures and an animation over three pictures with one palette
Bytes hsdFile(const Made& plain, const Made& colors, const std::vector<Made>& frames)
{
    Bytes d(16);  // something else first
    std::vector<u32> relocations;
    const auto link = [&](std::size_t at, std::size_t to) {
        put32(d, at, u32(to));
        relocations.push_back(u32(at));
    };
    const auto image = [&](const Made& m) {
        const std::size_t texels = add(d, m.texels), at = add(d, Bytes(0x18), 4);
        link(at, texels);
        put16(d, at + 4, m.img.width);
        put16(d, at + 6, m.img.height);
        put32(d, at + 8, u32(m.img.format));
        put32(d, at + 0xC, m.img.levels > 1);
        putFloat(d, at + 0x14, m.sampler.maxLod);
        return at;
    };
    const auto palette = [&](const Made& m) {
        const std::size_t c = add(d, m.tlut), at = add(d, Bytes(0x10), 4);
        link(at, c);
        put32(d, at + 4, u32(m.img.tlutFormat));
        put16(d, at + 0xC, m.img.tlutEntries);
        return at;
    };
    const auto material = [&](const Made& m) {
        const std::size_t i = image(m), p = m.tlut.empty() ? 0 : palette(m), at = add(d, Bytes(0x5C), 4);
        put32(d, at + 0x34, u32(m.sampler.wrapS));
        put32(d, at + 0x38, u32(m.sampler.wrapT));
        put32(d, at + 0x48, 1);
        link(at + 0x4C, i);
        if (p) {
            link(at + 0x50, p);
        }
        return at;
    };
    const std::size_t a = material(plain), b = material(colors);
    link(a + 4, b);  // the next texture of the same material
    std::vector<std::size_t> pictures;
    for (const Made& m : frames) {
        pictures.push_back(image(m));
    }
    const std::size_t p = palette(frames[0]);
    const std::size_t list = add(d, Bytes(pictures.size() * 4), 4), tluts = add(d, Bytes(4), 4), anim = add(d, Bytes(0x18), 4);
    for (std::size_t i = 0; i < pictures.size(); i++) {
        link(list + i * 4, pictures[i]);
    }
    link(tluts, p);
    link(anim + 0xC, list);
    link(anim + 0x10, tluts);
    put16(d, anim + 0x14, u32(pictures.size()));
    put16(d, anim + 0x16, 1);
    const std::size_t root = add(d, Bytes(8), 4);
    link(root, a);
    link(root + 4, anim);
    d.resize((d.size() + 3) & ~std::size_t(3));

    Bytes f(0x20);
    f.insert(f.end(), d.begin(), d.end());
    for (const u32 r : relocations) {
        f.resize(f.size() + 4);
        put32(f, f.size() - 4, r);
    }
    f.resize(f.size() + 8);
    put32(f, f.size() - 8, u32(root));
    const char name[] = "scene_data";
    f.insert(f.end(), name, name + sizeof name);
    put32(f, 0, u32(f.size()));
    put32(f, 4, u32(d.size()));
    put32(f, 8, u32(relocations.size()));
    put32(f, 0xC, 1);
    return f;
}

Bytes fsysFile(const std::vector<std::pair<Bytes, bool>>& members)
{
    Bytes f(0x60);
    std::memcpy(f.data(), "FSYS", 4);
    put32(f, 0xC, u32(members.size()));
    const std::size_t table = add(f, Bytes(members.size() * 4), 4);
    put32(f, 0x40, u32(table));
    std::vector<std::size_t> heads;
    for (std::size_t i = 0; i < members.size(); i++) {
        heads.push_back(add(f, Bytes(0x58), 4));
        put32(f, table + i * 4, u32(heads[i]));
        put32(f, heads[i], u32(0x1000 + i) << 16);
    }
    for (std::size_t i = 0; i < members.size(); i++) {
        const Bytes stored = members[i].second ? packLzss(members[i].first) : members[i].first;
        const std::size_t at = add(f, stored);
        put32(f, heads[i] + 4, u32(at));
        put32(f, heads[i] + 8, u32(members[i].first.size()));
        put32(f, heads[i] + 0xC, members[i].second ? 0x80000000u : 0);
        put32(f, heads[i] + 0x14, u32(stored.size()));
    }
    return f;
}

struct Set {
    std::vector<Made> all;  // in the order they are laid out
    Bytes archive;
};
Set makeSet()
{
    Set s;
    u32 seed = 1;
    std::vector<std::pair<Bytes, bool>> members;
    for (const GxFormat f : {GxFormat::CMPR, GxFormat::RGB5A3, GxFormat::C8, GxFormat::C4, GxFormat::I4, GxFormat::I8,
                             GxFormat::IA4, GxFormat::IA8, GxFormat::RGB565, GxFormat::RGBA8, GxFormat::C14X2}) {
        const bool odd = f == GxFormat::C8;  // a face's size
        Made m = make(f, odd ? 42 : 64, odd ? 84 : 32, f == GxFormat::CMPR ? 4 : 1, seed++);
        m.sampler.wrapS = odd ? GxWrap::Clamp : GxWrap::Repeat;
        members.push_back({gstextureFile(m), seed % 2 == 0});
        s.all.push_back(std::move(m));
    }
    Made plain = make(GxFormat::CMPR, 128, 64, 5, 21), colors = make(GxFormat::C8, 32, 32, 1, 22);
    plain.sampler.wrapS = plain.sampler.wrapT = GxWrap::Mirror;
    std::vector<Made> frames;
    for (u32 i = 0; i < 3; i++) {
        frames.push_back(make(GxFormat::C4, 16, 16, 1, 33 + 2 * i));
        frames.back().tlut = frames[0].tlut;
        frames.back().img.tlut = frames.back().tlut.data();
        frames.back().img.tlutFormat = frames[0].img.tlutFormat;
    }
    Bytes model(0x84 + 0x1C);  // the kind of header a .pkx has
    add(model, hsdFile(plain, colors, frames));
    members.push_back({model, true});
    members.push_back({randomBytes(5000, 3), true});  // and something that is no picture
    s.all.push_back(std::move(plain));
    s.all.push_back(std::move(colors));
    for (Made& m : frames) {
        s.all.push_back(std::move(m));
    }
    s.archive = fsysFile(members);
    return s;
}

struct Collected {
    std::map<TextureKey, u32> keys;
    std::vector<PackItem> pack;
};
void collect(const Bytes& file, Collected& c, FindStats& stats, bool convert)
{
    findTextures(file.data(), file.size(), "made-up", [&](const GxImage& img, const GxSampler& s, const std::string&) {
        const TextureKey k = makeKey(img, s);
        if (c.keys[k]++ == 0 && convert) {
            PackItem it;
            it.key = k;
            Policy p;
            p.effort = EtcEffort::Normal;
            CHECK(convertBest(img, s, p, it.texture) == DecodeResult::Ok);
            c.pack.push_back(std::move(it));
        }
    }, stats);
}

struct MemoryPack final : PackSource {
    Bytes b;
    bool read(u32 offset, void* out, std::size_t n) override
    {
        if (offset > b.size() || n > b.size() - offset) {
            return false;
        }
        std::memcpy(out, b.data() + offset, n);
        return true;
    }
};
struct Heap final : GpuMemory {
    void* allocate(std::size_t n) override { return std::malloc(n); }
    void release(void* p) override { std::free(p); }
    void written(void*, std::size_t) override {}
};

void testFinding()
{
    const Set s = makeSet();
    Collected c;
    FindStats stats;
    collect(s.archive, c, stats, true);
    CHECK(stats.archives == 1 && stats.members == 13 && stats.damagedMembers == 0);
    CHECK(stats.gstextures == 11 && stats.hsdArchives == 1 && stats.hsdTextures == 5 && stats.oddMipPointers == 0);
    CHECK(c.keys.size() == s.all.size());
    for (const Made& m : s.all) {
        CHECK(c.keys.count(makeKey(m.img, m.sampler)) == 1);
    }

    // Into a pack, and out of it through the cache as the game would ask
    MemoryPack source;
    source.b = buildPack(c.pack, 0);
    PackReader pack;
    CHECK(pack.open(source, 0, u32(source.b.size())) == PackReader::State::Open);
    Heap heap;
    TextureCache cache(heap, {});
    cache.setPack(&pack);
    std::vector<u8> missed;
    appendMissHeader(missed);
    cache.setMissCallback([](void* to, const GxImage& i, const GxSampler& sampler) {
        appendMiss(i, sampler, *static_cast<std::vector<u8>*>(to));
    }, &missed);
    for (const Made& m : s.all) {
        Bound b;
        CHECK(cache.bind(m.img, m.sampler, true, b));
    }
    CHECK(cache.stats().fromPack == s.all.size() && cache.stats().made == 0);

    // What it lacks goes to the miss list, and from there into the next pack
    const Made extra = make(GxFormat::C8, 40, 20, 1, 50), more = make(GxFormat::CMPR, 64, 64, 3, 51);
    Bound b;
    CHECK(cache.bind(extra.img, extra.sampler, true, b) && cache.bind(more.img, more.sampler, true, b));
    CHECK(cache.stats().made == 2);
    Collected again;
    FindStats second;
    collect(missed, again, second, false);
    CHECK(second.misses == 2 && again.keys.count(makeKey(extra.img, extra.sampler)) && again.keys.count(makeKey(more.img, more.sampler)));
    for (std::size_t cut = 0; cut < missed.size(); cut += 97) {  // a list cut off anywhere
        const Bytes part(missed.begin(), missed.begin() + std::ptrdiff_t(cut));
        Collected x;
        FindStats y;
        collect(part, x, y, false);
        CHECK(y.misses <= 2);
    }
}

void testLzss()
{
    for (const Bytes& in : {Bytes{}, Bytes(1, 7), Bytes(5000, 0), randomBytes(3000, 1), gxEncode(sky(64, 64), GxFormat::CMPR)}) {
        const Bytes packed = packLzss(in);
        Bytes out;
        CHECK(unpackLzss(packed.data(), packed.size(), out) && out == in);
        if (in.size() > 100) {
            CHECK(!unpackLzss(packed.data(), packed.size() - 1, out));
        }
    }
    // By hand: "abc", then six bytes from where the window begins (0xFEE)
    const u8 hand[] = {'L', 'Z', 'S', 'S', 0, 0, 0, 9, 0, 0, 0, 0, 0, 0, 0, 0, 0x07, 'a', 'b', 'c', 0xEE, 0xF3};
    Bytes out;
    CHECK(unpackLzss(hand, sizeof hand, out) && std::string(out.begin(), out.end()) == "abcabcabc");
}

// Damaged files: nothing may be read outside them (the address sanitizer watches)
void testDamage()
{
    const Set s = makeSet();
    Random r(9);
    u32 found = 0;
    for (u32 i = 0; i < 150; i++) {
        Bytes bad = s.archive;
        for (u32 k = 0; k < 1 + i % 8; k++) {
            bad[r.below(i & 1 ? 2000 : u32(bad.size()))] = u8(r.next());
        }
        if (i % 5 == 0) {
            bad.resize(r.below(u32(bad.size())));
        }
        Collected c;
        FindStats stats;
        collect(bad, c, stats, false);
        found += u32(c.keys.size());
    }
    CHECK(found > 0);
    const Made plain = make(GxFormat::CMPR, 64, 64, 3, 1), colors = make(GxFormat::C8, 32, 32, 1, 2);
    std::vector<Made> frames;
    frames.push_back(make(GxFormat::C4, 16, 16, 1, 3));
    const Bytes hsd = hsdFile(plain, colors, frames);
    for (u32 i = 0; i < 3000; i++) {
        Bytes bad = hsd;
        const u32 tail = u32(bad.size()) - 600;
        for (u32 k = 0; k < 3; k++) {
            bad[i % 3 == 0 ? r.below(0x20) : tail + r.below(600)] = u8(r.next() >> (i % 5));
        }
        Collected c;
        FindStats stats;
        collect(bad, c, stats, false);
    }
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc == 3 && std::string(argv[1]) == "--write") {
        const Set s = makeSet();
        std::ofstream f(std::string(argv[2]) + "/madeup.fsys", std::ios::binary);
        f.write(reinterpret_cast<const char*>(s.archive.data()), std::streamsize(s.archive.size()));
        return f ? 0 : 1;
    }
    testLzss();
    std::printf("%s LZSS\n", g_failed ? "FAILED" : "ok    ");
    u32 before = g_failed;
    testFinding();
    std::printf("%s archives to pack to cache\n", g_failed != before ? "FAILED" : "ok    ");
    before = g_failed;
    testDamage();
    std::printf("%s damaged files\n", g_failed != before ? "FAILED" : "ok    ");
    std::printf("%u checks, %u failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
