// Textures while the game runs: which GX image is which PICA texture, and noticing when the game changes one.
//
// XD writes into textures it already has (text, movie planes, menu faces, a Pokemon's spots) and puts new files where old
// ones were. On the GameCube it must push such writes out of the CPU cache before the GPU can see them, so those calls
// are the signal: route DCStoreRange, DCFlushRange, DCInvalidateRange (and their NoSync forms) to noteWrite(). An image
// nobody wrote to is not read again. Because a missed signal would show as a stale texture, a small part of the images
// in use is hashed again each frame anyway (Config::auditBytes), and what that catches is counted and repaired.
//
// Textures are converted at bind(), except those marked with setWriting(): the text writer draws from its texture while
// it still fills it. Their storage and format are fixed at bind() and the texels follow at commit(), which must run
// after the game's last write and before the command list is handed to the GPU.
#pragma once

#include "tex_pack.h"

#include <map>
#include <memory>
#include <unordered_map>

namespace xd::tex {

// GPU-visible memory that the CPU can write (linearAlloc on the 3DS)
class GpuMemory {
public:
    virtual void* allocate(std::size_t bytes) = 0;  // 128-byte aligned; nullptr when full
    virtual void release(void* p) = 0;              // called once the GPU is done with it
    virtual void written(void* p, std::size_t bytes) = 0;  // flush the CPU's data cache

protected:
    ~GpuMemory() = default;
};

struct GpuTexture {
    PicaFormat format = PicaFormat::RGBA8;
    AlphaFrom alphaFrom = AlphaFrom::Texture;
    u16 width = 0, height = 0;
    u8 levels = 1;
    float scaleS = 1.0f, scaleT = 1.0f;
    const void* texels = nullptr;
    std::size_t bytes = 0;
};

struct Bound {
    const GpuTexture* texture = nullptr;  // valid until the beginFrame() after next
    PicaSampler sampler;
};

// GXLoadTlut copies the palette into texture memory: what the game does to its own copy later has no effect.
class TlutSlots {
public:
    static constexpr u32 kSlots = 20;  // GX_TLUT0..15, GX_BIGTLUT0..3
    bool load(u32 slot, const void* data, GxTlutFormat format, u32 entries);
    void apply(u32 slot, GxImage& img) const;

private:
    struct Slot {
        std::vector<u8> data;
        GxTlutFormat format = GxTlutFormat::IA8;
        u32 entries = 0;
    };
    Slot m_slots[kSlots];
};

class TextureCache {
public:
    struct Config {
        bool alphaFromRed = false;
        bool etc1 = true, plainEtc1 = true;      // CMPR made here: ETC1 at EtcEffort::Fast; off: 16 bits a texel
        std::size_t budget = 24u << 20;          // bytes of GPU memory to stay within where possible
        std::size_t auditBytes = 32u << 10;      // a frame; 0: off
    };
    struct Stats {  // since the cache was made
        u64 binds = 0, hashedBytes = 0, convertedBytes = 0;
        u32 made = 0, fromPack = 0, shared = 0, strips = 0, evicted = 0, failed = 0, missedWrites = 0;
        const void* lastMissed = nullptr;
    };
    // Told of every texture made here instead of read from the pack, to build the next pack from
    using MissFn = void (*)(void* user, const GxImage& img, const GxSampler& s);

    TextureCache(GpuMemory& memory, const Config& config);
    ~TextureCache();
    TextureCache(const TextureCache&) = delete;
    TextureCache& operator=(const TextureCache&) = delete;

    void setPack(PackReader* pack) { m_pack = pack; }
    void setMissCallback(MissFn fn, void* user);

    // `gpuDone`: the last frame (as frame() numbered it) the GPU has finished.
    void beginFrame(u32 gpuDone);
    u32 frame() const { return m_frame; }

    // alphaUsed: whether the material reads this texture's alpha. False when nothing can be drawn with it.
    bool bind(const GxImage& img, const GxSampler& s, bool alphaUsed, Bound& out);
    void commit();

    void noteWrite(const void* data, std::size_t bytes);
    // GStextureLockImage / GStextureUnlockImage on an image the game also draws from
    void setWriting(const void* image, bool writing);
    // The game copied the frame buffer to a w x h image at this address (GXCopyTex): draws from it get `texture`, which
    // the renderer owns, until the CPU really writes other bytes there. A cache flush alone is not such a write: XD
    // flushes a captured image when it ends the capture. nullptr takes the copy back.
    void setCopy(const void* image, std::size_t bytes, u32 w, u32 h, const GpuTexture* texture);

    // The files a room used are gone: forget images in this range (content stays while there is room)
    void forgetRange(const void* data, std::size_t bytes);

    std::size_t bytesInUse() const { return m_bytes; }
    const Stats& stats() const { return m_stats; }

private:
    struct ContentKey {
        TextureKey key;
        bool alphaUsed;
        bool operator<(const ContentKey& o) const
        {
            return key < o.key || (!(o.key < key) && alphaUsed < o.alphaUsed);
        }
    };
    struct Content {
        GpuTexture gpu;
        void* memory = nullptr;
        u32 lastFrame = 0;
        u32 users = 0;       // sources pointing here
        bool pooled = false;  // found by key; otherwise one source's own
        ContentKey key{};
    };
    struct SourceKey {
        u64 tlut;
        const void* data;
        u32 shape;  // size and channel order
        u32 kind;   // format, palette format, levels, fits, alphaUsed
        bool operator==(const SourceKey& o) const
        {
            return data == o.data && tlut == o.tlut && shape == o.shape && kind == o.kind;
        }
    };
    struct SourceHash {
        std::size_t operator()(const SourceKey& k) const
        {
            const u64 at = reinterpret_cast<std::uintptr_t>(k.data);
            const u32 w[6] = {u32(at), u32(at >> 32), u32(k.tlut), u32(k.tlut >> 32), k.shape, k.kind};
            return std::size_t(hashBytes(w, sizeof w));
        }
    };
    struct Source {
        SourceKey key{};
        GxImage img;
        std::vector<u8> tlut;  // img.tlut points here: the game's or the slot's may be gone by commit()
        GxSampler sampler;
        bool alphaUsed = true;
        Content* content = nullptr;
        bool suspect = true;   // may have been written to
        bool pending = false;  // to be made in commit()
        u32 lastFrame = 0, lastChange = 0, changes = 0;
        DirectPlan plan;             // of its own content
        std::vector<u64> strips;     // hashes, of its own content
    };
    struct Range {
        std::uintptr_t begin, end;
        Source* source;
    };
    struct Copy {
        std::size_t bytes;
        u32 w, h;
        const GpuTexture* texture;
        u64 sample;  // of the memory under it, which the GPU does not touch on the 3DS
    };

    bool refresh(Source& s);
    bool own(Source& s, bool contentFree);
    void updateOwn(Source& s);
    bool unchanged(const Source& s);
    bool lively(const Source& s) const;
    void attach(Source& s, Content* c);
    void detach(Source& s);
    Content* makeContent(std::size_t bytes);
    void destroy(Content* c);
    bool evictOldest();
    void audit();
    bool isWriting(const Source& s) const;
    Policy policy(bool alphaUsed) const;
    template <class Fn>
    void eachIn(const void* data, std::size_t bytes, Fn fn);

    GpuMemory& m_memory;
    Config m_config;
    Stats m_stats;
    PackReader* m_pack = nullptr;
    MissFn m_miss = nullptr;
    void* m_missUser = nullptr;
    u32 m_frame = 1, m_gpuDone = 0;
    std::size_t m_bytes = 0;
    std::unordered_map<SourceKey, std::unique_ptr<Source>, SourceHash> m_sources;
    std::vector<std::unique_ptr<Content>> m_contents;
    std::map<ContentKey, Content*> m_pool;
    std::vector<Range> m_ranges;  // sorted by begin
    std::size_t m_longest = 0;
    bool m_rangesStale = false;
    std::map<const void*, Copy> m_copies;
    std::vector<const void*> m_writing;
    std::vector<Source*> m_pending;
    std::size_t m_auditAt = 0;
};

}  // namespace xd::tex
