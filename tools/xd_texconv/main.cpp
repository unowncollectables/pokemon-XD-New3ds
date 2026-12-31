// xd_texconv: makes textures.xdt from the player's own game files. Runs on the player's PC; reads the files given and
// writes only the files named on the command line.
#include "find_textures.h"
#include "tex_pack.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <utility>

namespace fs = std::filesystem;
using namespace xd::texconv;

namespace {

const char kUsage[] =
    "xd_texconv pack [options] OUT.xdt PATH...   convert the textures found in files and folders\n"
    "xd_texconv list PATH...                     say what would be converted\n"
    "xd_texconv info FILE.xdt                    what a pack holds\n"
    "\n"
    "PATH: .fsys archives, unpacked members, .dat / .pkx, or the port's own list of missed textures\n"
    "\n"
    "  --exact             no lossy format at all\n"
    "  --alpha-from-red    for a renderer that takes the alpha of I4 / I8 textures from red (half the size for those)\n"
    "  --no-plain-etc1     ETC1A4 where ETC1 would do\n"
    "  --effort fast|normal|best   ETC1 search (best)\n"
    "  --min-psnr DB       lowest quality to accept (34)\n"
    "  --max-dim N         no side longer than N, a power of two (1024)\n"
    "  --report FILE.csv   one line a texture: source, formats, sizes, error\n"
    "  --compare DIR N     the N worst ones as .tga, original left and result right\n"
    "  --jobs N            threads (all)\n";

struct Item {
    TextureKey key;
    std::vector<u8> texels, tlut;
    GxImage img;
    GxSampler sampler;
    std::string where;
    PicaTexture out;
    ConvertReport report;
    DecodeResult result = DecodeResult::Ok;
};

struct Gathered {
    std::map<TextureKey, std::unique_ptr<Item>> items;
    FindStats stats;
    u32 files = 0, unreadable = 0, seen = 0;
};

bool readFile(const fs::path& p, std::vector<u8>& out)
{
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) {
        return false;
    }
    const std::streamoff n = f.tellg();
    if (n < 0 || n > (std::streamoff(1) << 31)) {
        return false;
    }
    out.resize(std::size_t(n));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(out.data()), n);
    return bool(f) || n == 0;
}

bool writeFile(const fs::path& p, const std::vector<u8>& data)
{
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
    f.flush();
    return bool(f);
}

void gather(const std::vector<std::string>& paths, Gathered& g)
{
    const Sink sink = [&](const GxImage& img, const GxSampler& s, const std::string& where) {
        g.seen++;
        const auto add = [&](const GxSampler& use) {
            const TextureKey key = makeKey(img, use);
            std::unique_ptr<Item>& slot = g.items[key];
            if (slot) {
                return;
            }
            slot = std::make_unique<Item>();
            Item& it = *slot;
            const std::size_t n = gxChainBytes(img.format, img.width, img.height, img.levels);
            it.key = key;
            it.texels.assign(img.data, img.data + n);
            it.img = img;
            it.img.data = it.texels.data();
            it.img.bytes = n;
            if (gxIsPaletted(img.format)) {
                it.img.tlutEntries = std::min(img.tlutEntries, gxPaletteLimit(img.format));
                it.tlut.assign(img.tlut, img.tlut + std::size_t(it.img.tlutEntries) * 2);
                it.img.tlut = it.tlut.data();
            } else {
                it.img.tlut = nullptr;
                it.img.tlutEntries = 0;
            }
            it.sampler = use;
            it.where = where;
        };
        if (checkImage(img) != DecodeResult::Ok) {
            return;
        }
        add(s);
        GxSampler clamp = s;  // the game sets wrap modes itself after loading; for most sizes both are one key
        clamp.wrapS = clamp.wrapT = GxWrap::Clamp;
        add(clamp);
    };
    const auto one = [&](const fs::path& p) {
        std::vector<u8> data;
        g.files++;
        if (!readFile(p, data)) {
            std::fprintf(stderr, "cannot read %s\n", p.string().c_str());
            g.unreadable++;
            return;
        }
        findTextures(data.data(), data.size(), p.filename().string(), sink, g.stats);
    };
    for (const std::string& s : paths) {
        std::error_code e;
        if (fs::is_directory(s, e)) {
            std::vector<fs::path> inside;
            for (const auto& f : fs::recursive_directory_iterator(s, fs::directory_options::skip_permission_denied, e)) {
                if (f.is_regular_file(e)) {
                    inside.push_back(f.path());
                }
            }
            std::sort(inside.begin(), inside.end());  // the same pack from the same files
            for (const fs::path& p : inside) {
                one(p);
            }
        } else {
            one(s);
        }
    }
}

void printStats(const Gathered& g)
{
    std::printf("%u files (%u unreadable), %u archives with %u members (%u damaged)\n", g.files, g.unreadable,
                g.stats.archives, g.stats.members, g.stats.damagedMembers);
    std::printf("%u game texture headers, %u textures in %u HSD archives, %u from miss lists; %zu different ones\n",
                g.stats.gstextures, g.stats.hsdTextures, g.stats.hsdArchives, g.stats.misses, g.items.size());
    if (g.stats.oddMipPointers) {
        std::printf("%u headers point to mipmaps elsewhere than the GPU reads them (it wins)\n", g.stats.oddMipPointers);
    }
}

bool writeTga(const fs::path& p, const Bitmap& a, const Bitmap& b)
{
    const u32 w = a.w + b.w, h = std::max(a.h, b.h);
    std::vector<u8> out(18 + std::size_t(w) * h * 4, 0);
    out[2] = 2;
    out[12] = u8(w);
    out[13] = u8(w >> 8);
    out[14] = u8(h);
    out[15] = u8(h >> 8);
    out[16] = 32;
    out[17] = 0x28;  // top row first, 8 bits of alpha
    const auto put = [&](const Bitmap& m, u32 at) {
        for (u32 y = 0; y < m.h; y++) {
            for (u32 x = 0; x < m.w; x++) {
                u8* o = &out[18 + (std::size_t(y) * w + at + x) * 4];
                const Rgba& c = m.at(x, y);
                o[0] = c.b;
                o[1] = c.g;
                o[2] = c.r;
                o[3] = c.a;
            }
        }
    };
    put(a, 0);
    put(b, a.w);
    return writeFile(p, out);
}

int info(const std::string& path)
{
    struct File final : PackSource {
        std::ifstream f;
        bool read(u32 offset, void* out, std::size_t n) override
        {
            f.clear();
            f.seekg(offset);
            f.read(static_cast<char*>(out), std::streamsize(n));
            return bool(f);
        }
    } source;
    source.f.open(path, std::ios::binary | std::ios::ate);
    if (!source.f) {
        std::fprintf(stderr, "cannot open %s\n", path.c_str());
        return 1;
    }
    const u32 bytes = u32(source.f.tellg());
    PackReader r;
    PackReader::State s = r.open(source, 0, bytes);
    const bool red = s == PackReader::State::OtherFlags;
    if (red) {
        s = r.open(source, kPackAlphaFromRed, bytes);
    }
    if (s != PackReader::State::Open) {
        static const char* const why[] = {"closed", "", "not a texture pack", "made by another version of this tool",
                                          "unknown flags", "damaged", "unreadable"};
        std::fprintf(stderr, "%s: %s\n", path.c_str(), why[u32(s)]);
        return 1;
    }
    std::map<u32, std::pair<u32, u64>> by;
    for (std::size_t i = 0; i < r.count(); i++) {
        by[r.entry(i).format].first++;
        by[r.entry(i).format].second += r.entry(i).bytes;
    }
    std::printf("%zu textures, alpha from red: %s\n", r.count(), red ? "yes" : "no");
    for (const auto& e : by) {
        std::printf("  %-9s %6u  %8.1f KB\n", picaFormatName(PicaFormat(e.first)), e.second.first, double(e.second.second) / 1024);
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv)
{
    std::vector<std::string> args(argv + 1, argv + argc);
    if (args.size() < 2) {
        std::fputs(kUsage, args.empty() ? stdout : stderr);
        return args.empty() ? 0 : 2;
    }
    const std::string command = args[0];
    if (command == "info") {
        return info(args[1]);
    }

    Policy policy;
    std::string reportPath, compareDir;
    std::size_t compareCount = 0;
    u32 jobs = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::string> paths;
    bool bad = command != "pack" && command != "list";
    for (std::size_t i = 1; i < args.size() && !bad; i++) {
        const std::string& a = args[i];
        const auto value = [&]() -> std::string {
            bad |= i + 1 >= args.size();
            return bad ? "" : args[++i];
        };
        if (a == "--exact") {
            policy.goal = Policy::Goal::Exact;
        } else if (a == "--alpha-from-red") {
            policy.alphaFromRed = true;
        } else if (a == "--no-plain-etc1") {
            policy.plainEtc1 = false;
        } else if (a == "--effort") {
            const std::string v = value();
            bad |= v != "fast" && v != "normal" && v != "best";
            policy.effort = v == "fast" ? EtcEffort::Fast : v == "normal" ? EtcEffort::Normal : EtcEffort::Best;
        } else if (a == "--min-psnr") {
            policy.minPsnr = std::atof(value().c_str());
        } else if (a == "--max-dim") {
            const int v = std::atoi(value().c_str());
            bad |= v < 8 || v > 1024 || (v & (v - 1));
            policy.maxDim = u16(v);
        } else if (a == "--report") {
            reportPath = value();
        } else if (a == "--compare") {
            compareDir = value();
            compareCount = std::size_t(std::max(0, std::atoi(value().c_str())));
        } else if (a == "--jobs") {
            jobs = u32(std::max(1, std::atoi(value().c_str())));
        } else if (a.size() > 1 && a[0] == '-') {
            bad = true;
        } else {
            paths.push_back(a);
        }
    }
    const std::size_t least = command == "pack" ? 2 : 1;
    if (bad || paths.size() < least) {
        std::fputs(kUsage, stderr);
        return 2;
    }
    std::string outPath;
    if (command == "pack") {
        outPath = paths[0];
        paths.erase(paths.begin());
    }

    Gathered g;
    gather(paths, g);
    printStats(g);
    std::vector<Item*> items;
    for (auto& e : g.items) {
        items.push_back(e.second.get());
    }
    if (command == "list") {
        for (const Item* i : items) {
            std::printf("%s  %s %ux%u, %u levels\n", i->where.c_str(), gxFormatName(i->img.format), i->img.width, i->img.height, i->img.levels);
        }
        return 0;
    }
    if (items.empty()) {
        std::fprintf(stderr, "no textures found, nothing written\n");
        return 1;
    }

    std::atomic<std::size_t> next{0};
    std::vector<std::thread> threads;
    for (u32 t = 0; t < jobs; t++) {
        threads.emplace_back([&] {
            for (std::size_t i; (i = next++) < items.size();) {
                Item& it = *items[i];
                it.result = convertBest(it.img, it.sampler, policy, it.out, &it.report);
            }
        });
    }
    for (std::thread& t : threads) {
        t.join();
    }

    std::vector<PackItem> pack;
    u64 gxBytes = 0, picaBytes = 0;
    u32 failed = 0, inexact = 0;
    for (const Item* i : items) {
        if (i->result != DecodeResult::Ok) {
            std::fprintf(stderr, "%s: %s\n", i->where.c_str(), decodeResultName(i->result));
            failed++;
            continue;
        }
        gxBytes += i->report.gxBytes;
        picaBytes += i->report.picaBytes;
        inexact += !i->report.error.exact;
        pack.push_back({i->key, i->out});
    }
    if (!reportPath.empty()) {
        std::ofstream csv(reportPath);
        csv << "where,gx,width,height,levels,pica,pica_width,pica_height,pica_levels,alpha_from_red,gx_bytes,pica_bytes,"
               "psnr,worst_block,max_alpha,exact,stretched_or_halved,bad_palette_indices\n";
        for (const Item* i : items) {
            const ConvertReport& r = i->report;
            csv << i->where << ',' << gxFormatName(i->img.format) << ',' << i->img.width << ',' << i->img.height << ','
                << u32(i->img.levels) << ',' << picaFormatName(i->out.format) << ',' << i->out.width << ',' << i->out.height
                << ',' << u32(i->out.levels) << ',' << (i->out.alphaFrom == AlphaFrom::Red) << ',' << r.gxBytes << ','
                << r.picaBytes << ',' << r.error.psnr << ',' << r.error.worstBlockRmse << ',' << r.error.maxAlpha << ','
                << r.error.exact << ',' << r.approximateSize << ',' << r.badPaletteIndices << '\n';
        }
        if (!csv) {
            std::fprintf(stderr, "cannot write %s\n", reportPath.c_str());
            return 1;
        }
    }
    if (compareCount) {
        std::error_code e;
        fs::create_directories(compareDir, e);
        std::vector<Item*> worst = items;
        std::sort(worst.begin(), worst.end(), [](const Item* a, const Item* b) { return a->report.error.psnr < b->report.error.psnr; });
        for (std::size_t i = 0; i < worst.size() && i < compareCount; i++) {
            Bitmap a, b;
            const Item& it = *worst[i];
            if (it.result != DecodeResult::Ok || gxDecode(it.img, 0, a) != DecodeResult::Ok) {
                continue;
            }
            picaDecodeLevel(it.out.data.data(), it.out.format, it.out.width, it.out.height, it.out.alphaFrom, b);
            char name[80];
            std::snprintf(name, sizeof name, "%03zu_%s_%s_%.1fdB.tga", i, gxFormatName(it.img.format), picaFormatName(it.out.format), it.report.error.psnr);
            if (!writeTga(fs::path(compareDir) / name, a, b)) {
                std::fprintf(stderr, "cannot write to %s\n", compareDir.c_str());
                return 1;
            }
        }
    }
    const std::vector<u8> file = buildPack(pack, policy.alphaFromRed ? kPackAlphaFromRed : 0);
    if (!writeFile(outPath, file)) {
        std::fprintf(stderr, "cannot write %s\n", outPath.c_str());
        return 1;
    }
    std::printf("%zu textures written, %u of them not exact, %u failed\n", pack.size(), inexact, failed);
    std::printf("texels: %.1f KB on the GameCube, %.1f KB on the 3DS; file %.1f KB\n", double(gxBytes) / 1024,
                double(picaBytes) / 1024, double(file.size()) / 1024);
    return failed ? 1 : 0;
}
