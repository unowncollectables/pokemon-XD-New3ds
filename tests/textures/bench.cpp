// Quality, size and speed on made-up pictures. Prints Markdown tables; docs/texture-path.md quotes them.
#include "gen_images.h"
#include "tex_key.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>

using namespace xd::tex;
using namespace xd::tex::gen;

namespace {

struct Source {
    const char* name;
    GxFormat format;
    GxTlutFormat tlut;
    std::function<Bitmap(u32)> picture;  // by seed, 128 x 128
};

struct Raw {
    std::vector<u8> texels, tlut;
    GxImage img;
};
Raw raw(const Source& s, u32 seed)
{
    Raw r;
    const Bitmap b = s.picture(seed);
    r.img.width = u16(b.w);
    r.img.height = u16(b.h);
    r.img.format = s.format;
    if (gxIsPaletted(s.format)) {
        Palettized p = gxPalettize(b, s.format, s.tlut);
        r.texels = std::move(p.texels);
        r.tlut = std::move(p.tlut);
        r.img.tlutEntries = p.entries;
        r.img.tlutFormat = s.tlut;
    } else {
        r.texels = gxEncode(b, s.format);
    }
    r.img.data = r.texels.data();
    r.img.bytes = r.texels.size();
    r.img.tlut = r.tlut.data();
    return r;
}

double now()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

const u32 kSide = 128, kSeeds = 3;

void quality()
{
    const Source sources[] = {
        {"ground", GxFormat::CMPR, {}, [](u32 s) { return ground(kSide, kSide, s); }},
        {"creature skin", GxFormat::CMPR, {}, [](u32 s) { return skin(kSide, kSide, s); }},
        {"eye", GxFormat::CMPR, {}, [](u32) { return eye(kSide, kSide); }},
        {"leaves, cut out", GxFormat::CMPR, {}, [](u32 s) { return leaves(kSide, kSide, s); }},
        {"ground", GxFormat::RGB565, {}, [](u32 s) { return ground(kSide, kSide, s); }},
        {"sky", GxFormat::RGB565, {}, [](u32) { return sky(kSide, kSide); }},
        {"creature skin", GxFormat::C8, GxTlutFormat::RGB565, [](u32 s) { return skin(kSide, kSide, s); }},
        {"creature skin", GxFormat::C8, GxTlutFormat::RGB5A3, [](u32 s) { return skin(kSide, kSide, s); }},
        {"eye", GxFormat::C4, GxTlutFormat::RGB5A3, [](u32) { return eye(kSide, kSide); }},
        {"icon, soft edge", GxFormat::RGB5A3, {}, [](u32) { return icon(kSide, kSide); }},
        {"icon, soft edge", GxFormat::C8, GxTlutFormat::RGB5A3, [](u32) { return icon(kSide, kSide); }},
        {"leaves, cut out", GxFormat::RGB5A3, {}, [](u32 s) { return leaves(kSide, kSide, s); }},
        {"icon, soft edge", GxFormat::RGBA8, {}, [](u32) { return icon(kSide, kSide); }},
        {"ground", GxFormat::RGBA8, {}, [](u32 s) { return ground(kSide, kSide, s); }},
        {"text", GxFormat::I4, {}, [](u32 s) { return text(kSide, kSide, s); }},
        {"metal", GxFormat::I8, {}, [](u32 s) { return metal(kSide, kSide, s); }},
        {"glow", GxFormat::IA4, {}, [](u32) { return glow(kSide, kSide); }},
        {"glow", GxFormat::IA8, {}, [](u32) { return glow(kSide, kSide); }},
    };
    const PicaFormat formats[] = {PicaFormat::ETC1, PicaFormat::ETC1A4, PicaFormat::RGB565, PicaFormat::RGBA5551,
                                  PicaFormat::RGBA4, PicaFormat::LA4, PicaFormat::LA8};
    std::printf("PSNR in dB of R, G, B against the decoded GX texels, mean of %u pictures of %u x %u; `=` is no "
                "difference at all, `a` alpha lost, `~` alpha changed by more than 9 of 255.\n\n",
                kSeeds, kSide, kSide);
    std::printf("| Source | GX bits |");
    for (const PicaFormat f : formats) {
        std::printf(" %s (%u) |", picaFormatName(f), picaBits(f));
    }
    std::printf(" Tool picks | with alpha from red |\n|---|---|");
    for (std::size_t i = 0; i < sizeof formats / sizeof formats[0] + 2; i++) {
        std::printf("---|");
    }
    std::printf("\n");
    for (const Source& s : sources) {
        double psnr[7] = {};
        u32 exact[7] = {}, alpha[7] = {};
        std::string pick[2];
        for (u32 seed = 1; seed <= kSeeds; seed++) {
            const Raw r = raw(s, seed);
            Bitmap want, got;
            gxDecode(r.img, 0, want);
            for (u32 i = 0; i < 7; i++) {
                std::vector<u8> out(picaLevelBytes(formats[i], kSide, kSide));
                picaEncodeLevel(want, formats[i], EtcEffort::Best, false, out.data());
                picaDecodeLevel(out.data(), formats[i], kSide, kSide, AlphaFrom::Texture, got);
                const ErrorStats e = compareBitmaps(want, got, true);
                psnr[i] += e.psnr / kSeeds;
                exact[i] += e.exact;
                alpha[i] = std::max(alpha[i], e.maxAlpha);
            }
            for (u32 red = 0; red < 2; red++) {
                Policy p;
                p.alphaFromRed = red;
                PicaTexture t;
                ConvertReport rep;
                convertBest(r.img, {}, p, t, &rep);
                char line[48];
                std::snprintf(line, sizeof line, "%s%s", picaFormatName(t.format), rep.error.exact ? " =" : "");
                if (pick[red].find(line) == std::string::npos) {
                    pick[red] += (pick[red].empty() ? "" : ", ") + std::string(line);
                }
            }
        }
        const u32 bits = u32(gxBlock(s.format).bytes) * 8 / (u32(gxBlock(s.format).w) * gxBlock(s.format).h);
        std::printf("| %s, %s%s | %u |", s.name, gxFormatName(s.format),
                    !gxIsPaletted(s.format) ? "" : s.tlut == GxTlutFormat::RGB565 ? "/RGB565" : "/RGB5A3", bits);
        for (u32 i = 0; i < 7; i++) {
            const bool grey = formats[i] == PicaFormat::LA4 || formats[i] == PicaFormat::LA8;
            if (exact[i] == kSeeds) {
                std::printf(" = |");
            } else if (grey && psnr[i] < 25) {
                std::printf(" - |");
            } else {
                std::printf(" %.1f%s |", psnr[i], alpha[i] > 128 ? " a" : alpha[i] > 9 ? " ~" : "");
            }
        }
        std::printf(" %s | %s |\n", pick[0].c_str(), pick[1].c_str());
    }
}

void efforts()
{
    std::printf("\nETC1 search on 128 x 128 pictures out of CMPR, one thread of this machine:\n\n");
    std::printf("| Search | ground | creature skin | eye | Mtexel/s |\n|---|---|---|---|---|\n");
    const char* const names[] = {"fast", "normal", "best"};
    for (u32 e = 0; e < 3; e++) {
        double psnr[3] = {}, seconds = 0, texels = 0;
        for (u32 k = 0; k < 3; k++) {
            for (u32 seed = 1; seed <= kSeeds; seed++) {
                const Bitmap b = k == 0 ? ground(kSide, kSide, seed) : k == 1 ? skin(kSide, kSide, seed) : eye(kSide, kSide);
                const std::vector<u8> gx = gxEncode(b, GxFormat::CMPR);
                GxImage img;
                img.data = gx.data();
                img.bytes = gx.size();
                img.width = img.height = kSide;
                img.format = GxFormat::CMPR;
                Bitmap want, got;
                gxDecode(img, 0, want);
                std::vector<u8> out(picaLevelBytes(PicaFormat::ETC1, kSide, kSide));
                const double from = now();
                picaEncodeLevel(want, PicaFormat::ETC1, EtcEffort(e), false, out.data());
                seconds += now() - from;
                texels += kSide * kSide;
                picaDecodeLevel(out.data(), PicaFormat::ETC1, kSide, kSide, AlphaFrom::Texture, got);
                psnr[k] += compareBitmaps(want, got, false).psnr / kSeeds;
            }
        }
        std::printf("| %s | %.1f | %.1f | %.1f | %.2f |\n", names[e], psnr[0], psnr[1], psnr[2], texels / seconds / 1e6);
    }
}

void speed()
{
    std::printf("\nQuick conversion of 256 x 256 textures, one thread of this machine (the 3DS is many times slower; "
                "the order between rows is the point):\n\n| From | To | Mtexel/s |\n|---|---|---|\n");
    const struct {
        GxFormat f;
        GxTlutFormat t;
        bool etc, red;
    } rows[] = {
        {GxFormat::I4, {}, true, true},     {GxFormat::I4, {}, true, false},     {GxFormat::I8, {}, true, true},
        {GxFormat::IA8, {}, true, false},   {GxFormat::RGB565, {}, true, false}, {GxFormat::RGB5A3, {}, true, false},
        {GxFormat::RGBA8, {}, true, false}, {GxFormat::C4, GxTlutFormat::RGB5A3, true, false},
        {GxFormat::C8, GxTlutFormat::RGB5A3, true, false},
        {GxFormat::CMPR, {}, false, false}, {GxFormat::CMPR, {}, true, false},
    };
    for (const auto& row : rows) {
        const Source s{"", row.f, row.t, [](u32 seed) { return ground(256, 256, seed); }};
        const Raw r = raw(s, 1);
        Policy p;
        p.effort = EtcEffort::Fast;
        p.etc1 = row.etc;
        p.alphaFromRed = row.red;
        PicaTexture t;
        convertDirect(r.img, {}, p, t);
        u32 n = 0;
        const double from = now();
        double spent;
        do {
            convertDirect(r.img, {}, p, t);
            n++;
        } while ((spent = now() - from) < 0.2);
        std::printf("| %s | %s | %.1f |\n", gxFormatName(row.f), picaFormatName(t.format), n * 65536.0 / spent / 1e6);
    }
    const std::vector<u8> v = randomBytes(1 << 17, 1);
    u32 n = 0;
    u64 sum = 0;
    const double from = now();
    double spent;
    do {
        sum += hashBytes(v.data(), v.size(), n++);
    } while ((spent = now() - from) < 0.2);
    std::printf("\nHash: %.0f MB/s (%u)\n", n * double(v.size()) / spent / 1e6, u32(sum & 1));
}

}  // namespace

int main()
{
    quality();
    efforts();
    speed();
}
