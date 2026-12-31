#include "tex_pack.h"

#include <algorithm>
#include <cstring>

namespace xd::tex {

PackReader::State PackReader::open(PackSource& source, u32 flags, u32 fileBytes)
{
    close();
    PackHeader h{};
    if (fileBytes < sizeof h) {
        return m_state = State::NotAPack;
    }
    if (!source.read(0, &h, sizeof h)) {
        return m_state = State::ReadFailed;
    }
    if (h.magic != kPackMagic) {
        return m_state = State::NotAPack;
    }
    if (h.version != kPackVersion) {
        return m_state = State::OtherVersion;
    }
    if (h.flags != flags) {
        return m_state = State::OtherFlags;
    }
    if (h.count > (fileBytes - sizeof h) / sizeof(PackEntry)) {
        return m_state = State::Damaged;
    }
    m_index.resize(h.count);
    const std::size_t bytes = m_index.size() * sizeof(PackEntry);
    if (bytes && !source.read(sizeof h, m_index.data(), bytes)) {
        close();
        return m_state = State::ReadFailed;
    }
    bool good = hashBytes(m_index.data(), bytes) == h.indexHash;
    for (std::size_t i = 0; i < m_index.size() && good; i++) {
        const PackEntry& e = m_index[i];
        good = u32(e.format) < kPicaFormats && e.levels && e.levels <= 8 && e.width >= kPicaMinDim &&
               e.width <= kPicaMaxDim && e.height >= kPicaMinDim && e.height <= kPicaMaxDim &&
               !(e.width & (e.width - 1)) && !(e.height & (e.height - 1)) &&
               e.levels <= picaMaxLevels(e.width, e.height) &&
               e.bytes == picaChainBytes(PicaFormat(e.format), e.width, e.height, e.levels) && e.bytes <= fileBytes &&
               e.offset <= fileBytes - e.bytes && (i == 0 || m_index[i - 1].key < e.key);
    }
    if (!good) {
        close();
        return m_state = State::Damaged;
    }
    m_source = &source;
    return m_state = State::Open;
}

void PackReader::close()
{
    m_index.clear();
    m_index.shrink_to_fit();
    m_source = nullptr;
    m_state = State::Closed;
}

const PackEntry* PackReader::find(const TextureKey& key) const
{
    const auto it = std::lower_bound(m_index.begin(), m_index.end(), key,
                                     [](const PackEntry& e, const TextureKey& k) { return e.key < k; });
    return it != m_index.end() && it->key == key ? &*it : nullptr;
}

bool PackReader::load(const PackEntry& e, u8* out)
{
    return m_source && m_source->read(e.offset, out, e.bytes);
}

std::vector<u8> buildPack(std::vector<PackItem>& items, u32 flags)
{
    std::stable_sort(items.begin(), items.end(), [](const PackItem& a, const PackItem& b) { return a.key < b.key; });
    items.erase(std::unique(items.begin(), items.end(),
                            [](const PackItem& a, const PackItem& b) { return a.key == b.key; }),
                items.end());

    const auto align = [](std::size_t v) { return (v + kPackAlign - 1) & ~std::size_t(kPackAlign - 1); };
    std::vector<PackEntry> index;
    std::size_t at = align(sizeof(PackHeader) + items.size() * sizeof(PackEntry));
    const u32 dataStart = u32(at);
    for (const PackItem& item : items) {
        const PicaTexture& t = item.texture;
        PackEntry e;
        std::memset(static_cast<void*>(&e), 0, sizeof e);
        e.key = item.key;
        e.offset = u32(at);
        e.bytes = u32(t.data.size());
        e.width = t.width;
        e.height = t.height;
        e.scaleS = t.scaleS;
        e.scaleT = t.scaleT;
        e.format = u8(t.format);
        e.alphaFrom = u8(t.alphaFrom);
        e.levels = t.levels;
        index.push_back(e);
        at = align(at + t.data.size());
    }
    std::vector<u8> file(at, 0);
    const std::size_t indexBytes = index.size() * sizeof(PackEntry);
    const PackHeader h{kPackMagic, kPackVersion, u32(index.size()), flags, hashBytes(index.data(), indexBytes),
                       dataStart, 0};
    std::memcpy(file.data(), &h, sizeof h);
    if (indexBytes) {
        std::memcpy(file.data() + sizeof h, index.data(), indexBytes);
    }
    for (std::size_t i = 0; i < items.size(); i++) {
        std::memcpy(file.data() + index[i].offset, items[i].texture.data.data(), index[i].bytes);
    }
    return file;
}

}  // namespace xd::tex
