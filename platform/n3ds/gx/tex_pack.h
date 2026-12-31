// textures.xdt: textures converted ahead of time on the player's PC from the player's own files, looked up by content.
// Little-endian. Header, index sorted by key, then the texel data, each at a multiple of 128 bytes.
#pragma once

#include "tex_key.h"

namespace xd::tex {

constexpr u32 kPackMagic = 0x54444458;  // "XDDT"
// Raise this with any change to the hash, the layout below or what the converter puts out. PackReader::open() turns
// away every other number, so the player then has to make the pack again.
constexpr u32 kPackVersion = 1;
constexpr u32 kPackAlign = 128;

constexpr u32 kPackAlphaFromRed = 1;  // made for combiner code that honors AlphaFrom::Red

struct PackHeader {
    u32 magic, version, count, flags;
    u64 indexHash;  // hashBytes of the index
    u32 dataStart, reserved;
};
struct PackEntry {
    TextureKey key;
    u32 offset, bytes;
    u16 width, height;
    float scaleS, scaleT;
    u8 format, alphaFrom, levels, reserved;
};
static_assert(sizeof(TextureKey) == 24, "pack layout");
static_assert(sizeof(PackHeader) == 32, "pack layout");
static_assert(sizeof(PackEntry) == 48, "pack layout");

// Reads from a file, or anywhere. False on failure.
class PackSource {
public:
    virtual bool read(u32 offset, void* out, std::size_t bytes) = 0;

protected:
    ~PackSource() = default;
};

class PackReader {
public:
    enum class State : u8 { Closed, Open, NotAPack, OtherVersion, OtherFlags, Damaged, ReadFailed };
    // `flags` must be what the renderer supports. fileBytes bounds every offset in the index.
    State open(PackSource& source, u32 flags, u32 fileBytes);
    void close();
    State state() const { return m_state; }
    std::size_t count() const { return m_index.size(); }
    const PackEntry* find(const TextureKey& key) const;
    const PackEntry& entry(std::size_t i) const { return m_index[i]; }
    bool load(const PackEntry& e, u8* out);  // e.bytes at out

private:
    PackSource* m_source = nullptr;
    std::vector<PackEntry> m_index;
    State m_state = State::Closed;
};

struct PackItem {
    TextureKey key;
    PicaTexture texture;
};
// The whole file. Items of the same key: the first counts.
std::vector<u8> buildPack(std::vector<PackItem>& items, u32 flags);

}  // namespace xd::tex
