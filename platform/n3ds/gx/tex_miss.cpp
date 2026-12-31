#include "tex_miss.h"

#include <cstring>

namespace xd::tex {

namespace {

void append(std::vector<u8>& out, const void* p, std::size_t n)
{
    const u8* b = static_cast<const u8*>(p);
    out.insert(out.end(), b, b + n);
    out.resize((out.size() + 3) & ~std::size_t(3));
}

}  // namespace

void appendMissHeader(std::vector<u8>& out)
{
    const u32 head[2] = {kMissMagic, kMissVersion};
    append(out, head, sizeof head);
}

bool appendMiss(const GxImage& img, const GxSampler& s, std::vector<u8>& out)
{
    if (checkImage(img) != DecodeResult::Ok) {
        return false;
    }
    MissRecord r{};
    r.imageBytes = u32(gxChainBytes(img.format, img.width, img.height, img.levels));
    if (gxIsPaletted(img.format)) {
        const u32 most = gxPaletteLimit(img.format);
        r.tlutBytes = (img.tlutEntries < most ? img.tlutEntries : most) * 2;
        r.tlutFormat = u8(img.tlutFormat);
    }
    r.width = img.width;
    r.height = img.height;
    r.format = u8(img.format);
    r.levels = img.levels;
    r.order = img.order;
    r.wraps = u8(u32(s.wrapS) | u32(s.wrapT) << 4);
    append(out, &r, sizeof r);
    append(out, img.data, r.imageBytes);
    if (r.tlutBytes) {
        append(out, img.tlut, r.tlutBytes);
    }
    return true;
}

s32 readMisses(const u8* data, std::size_t bytes, void (*fn)(void*, const GxImage&, const GxSampler&), void* user)
{
    u32 head[2];
    if (bytes < sizeof head) {
        return -1;
    }
    std::memcpy(head, data, sizeof head);
    if (head[0] != kMissMagic || head[1] != kMissVersion) {
        return -1;
    }
    std::size_t at = sizeof head;
    s32 n = 0;
    while (bytes - at >= sizeof(MissRecord)) {
        MissRecord r;
        std::memcpy(&r, data + at, sizeof r);
        at += sizeof r;
        const u64 image = (u64(r.imageBytes) + 3) & ~u64(3), tlut = (u64(r.tlutBytes) + 3) & ~u64(3);
        if (image + tlut > bytes - at || (r.wraps & 15) > 2 || r.wraps >> 4 > 2 || r.tlutFormat > 2 || r.levels > 11) {
            break;
        }
        GxImage img;
        img.data = data + at;
        img.bytes = r.imageBytes;
        img.width = r.width;
        img.height = r.height;
        img.format = GxFormat(r.format);
        img.levels = r.levels;
        img.order = r.order;
        if (r.tlutBytes) {
            img.tlut = data + at + image;
            img.tlutEntries = r.tlutBytes / 2;
            img.tlutFormat = GxTlutFormat(r.tlutFormat);
        }
        if (checkImage(img) != DecodeResult::Ok) {
            break;
        }
        GxSampler s;
        s.wrapS = GxWrap(r.wraps & 15);
        s.wrapT = GxWrap(r.wraps >> 4);
        s.maxLod = float(r.levels - 1);
        fn(user, img, s);
        at += std::size_t(image + tlut);
        n++;
    }
    return n;
}

}  // namespace xd::tex
