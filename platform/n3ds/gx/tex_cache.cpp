#include "tex_cache.h"

#include <algorithm>

namespace xd::tex {

namespace {

const u32 kChangeSpan = 8;     // changes this close together belong to one run
const u32 kLivelyChanges = 3;  // from this many in a run on, a texture keeps storage of its own, renewed strip by strip
const u32 kLivelyQuiet = 60;   // frames without a change after which it counts as still again
const u32 kForgetAfter = 600;  // frames unused until an image is forgotten

// A thin sample of a large image: enough to tell a new file from the old bytes
u64 sampleOf(const void* data, std::size_t bytes)
{
    const u8* p = static_cast<const u8*>(data);
    if (bytes <= 4096) {
        return hashBytes(p, bytes);
    }
    u64 h = 0;
    const std::size_t step = (bytes - 16) / 255;
    for (u32 i = 0; i < 256; i++) {
        h = h * 31 + hashBytes(p + i * step, 16, i);
    }
    return h;
}

}  // namespace

bool TlutSlots::load(u32 slot, const void* data, GxTlutFormat format, u32 entries)
{
    if (slot >= kSlots || !data || !entries || entries > 16384) {
        return false;
    }
    Slot& s = m_slots[slot];
    const u8* p = static_cast<const u8*>(data);
    s.data.assign(p, p + std::size_t(entries) * 2);
    s.format = format;
    s.entries = entries;
    return true;
}

void TlutSlots::apply(u32 slot, GxImage& img) const
{
    if (slot < kSlots && m_slots[slot].entries) {
        img.tlut = m_slots[slot].data.data();
        img.tlutEntries = m_slots[slot].entries;
        img.tlutFormat = m_slots[slot].format;
    }
}

TextureCache::TextureCache(GpuMemory& memory, const Config& config) : m_memory(memory), m_config(config) {}

TextureCache::~TextureCache()
{
    for (auto& c : m_contents) {
        m_memory.release(c->memory);
    }
}

void TextureCache::setMissCallback(MissFn fn, void* user)
{
    m_miss = fn;
    m_missUser = user;
}

Policy TextureCache::policy(bool alphaUsed) const
{
    Policy p;
    p.alphaFromRed = m_config.alphaFromRed;
    p.alphaUsed = alphaUsed;
    p.etc1 = m_config.etc1;
    p.plainEtc1 = m_config.plainEtc1;
    p.effort = EtcEffort::Fast;
    return p;
}

void TextureCache::beginFrame(u32 gpuDone)
{
    m_frame++;
    m_gpuDone = gpuDone;
    for (std::size_t i = m_contents.size(); i-- > 0;) {
        Content* c = m_contents[i].get();
        if (!c->pooled && !c->users && c->lastFrame <= m_gpuDone) {
            destroy(c);
        }
    }
    if (m_frame % 64 == 0) {
        for (auto it = m_sources.begin(); it != m_sources.end();) {
            Source& s = *it->second;
            if (s.lastFrame + kForgetAfter < m_frame) {
                detach(s);
                it = m_sources.erase(it);
                m_rangesStale = true;
            } else {
                ++it;
            }
        }
    }
}

// ---- memory ----

TextureCache::Content* TextureCache::makeContent(std::size_t bytes)
{
    while (m_bytes + bytes > m_config.budget && evictOldest()) {
    }
    void* p = nullptr;  // over the budget rather than nothing to draw
    while (!(p = m_memory.allocate(bytes))) {
        if (!evictOldest()) {
            m_stats.failed++;
            return nullptr;
        }
    }
    m_contents.push_back(std::make_unique<Content>());
    Content* c = m_contents.back().get();
    c->memory = p;
    c->lastFrame = m_frame;
    c->gpu.texels = p;
    c->gpu.bytes = bytes;
    m_bytes += bytes;
    return c;
}

// The texture unused for longest, if the GPU is past it
bool TextureCache::evictOldest()
{
    Content* oldest = nullptr;
    for (auto& c : m_contents) {
        if (c->lastFrame <= m_gpuDone && (!oldest || c->lastFrame < oldest->lastFrame)) {
            oldest = c.get();
        }
    }
    if (!oldest) {
        return false;
    }
    destroy(oldest);
    m_stats.evicted++;
    return true;
}

void TextureCache::destroy(Content* c)
{
    if (c->users) {
        for (auto& e : m_sources) {
            Source& s = *e.second;
            if (s.content == c) {
                s.content = nullptr;
                s.suspect = true;
                s.strips.clear();
            }
        }
    }
    if (c->pooled) {
        m_pool.erase(c->key);
    }
    m_bytes -= c->gpu.bytes;
    m_memory.release(c->memory);
    const auto it = std::find_if(m_contents.begin(), m_contents.end(), [c](const auto& p) { return p.get() == c; });
    m_contents.erase(it);
}

void TextureCache::attach(Source& s, Content* c)
{
    detach(s);
    s.content = c;
    c->users++;
    s.strips.clear();
}

void TextureCache::detach(Source& s)
{
    if (s.content) {
        s.content->users--;  // one of its own goes at the next beginFrame() the GPU is past it
        s.content = nullptr;
    }
    s.strips.clear();
}

// ---- conversion ----

bool TextureCache::lively(const Source& s) const
{
    return s.changes >= kLivelyChanges && m_frame - s.lastChange <= kLivelyQuiet;
}

// Storage only this source uses, in the format its plan now asks for. False: no memory, or an image that is no image.
bool TextureCache::own(Source& s, bool contentFree)
{
    DirectPlan plan;
    if (planDirect(s.img, s.sampler, policy(s.alphaUsed), contentFree, plan) != DecodeResult::Ok) {
        m_stats.failed++;
        return false;
    }
    Content* c = s.content;
    const bool fits = c && !c->pooled && c->gpu.format == plan.format && c->gpu.width == plan.s.size &&
                      c->gpu.height == plan.t.size && c->gpu.levels == plan.levels;
    const bool idle = c && c->lastFrame <= m_gpuDone;
    s.plan = std::move(plan);
    if (fits && idle) {
        return true;
    }
    Content* fresh = makeContent(directBytes(s.plan));
    if (!fresh) {
        return false;
    }
    attach(s, fresh);
    GpuTexture& g = fresh->gpu;
    g.format = s.plan.format;
    g.alphaFrom = s.plan.alphaFrom;
    g.width = s.plan.s.size;
    g.height = s.plan.t.size;
    g.levels = s.plan.levels;
    g.scaleS = s.plan.s.scale;
    g.scaleT = s.plan.t.scale;
    return true;
}

// The texels of a source with storage of its own: only the strips that changed
void TextureCache::updateOwn(Source& s)
{
    u8* out = static_cast<u8*>(s.content->memory);
    const std::size_t all = gxChainBytes(s.img.format, s.img.width, s.img.height, s.img.levels);
    const std::size_t bytes = s.content->gpu.bytes;
    if (!s.plan.stripwise || s.plan.levels > 1) {
        const u64 h = hashBytes(s.img.data, all);
        m_stats.hashedBytes += all;
        if (s.strips.size() == 1 && s.strips[0] == h) {
            return;
        }
        s.strips.assign(1, h);
        runDirect(s.img, s.plan, EtcEffort::Fast, out);
        m_memory.written(out, bytes);
        m_stats.convertedBytes += bytes;
        s.lastChange = m_frame;
        return;
    }
    const u32 n = gxStrips(s.img);
    const bool known = s.strips.size() == n;
    s.strips.resize(n);
    const std::size_t outStrip = bytes / (s.plan.t.size >> 3);
    bool changed = false;
    for (u32 i = 0; i < n; i++) {
        std::size_t at, len;
        gxStripRange(s.img, i, at, len);
        const u64 h = hashBytes(s.img.data + at, len);
        m_stats.hashedBytes += len;
        if (known && s.strips[i] == h) {
            continue;
        }
        s.strips[i] = h;
        runDirectStrips(s.img, s.plan, EtcEffort::Fast, i, i + 1, out);
        const u32 high = s.plan.t.size >> 3, rows = i + 1 == n ? high - i : 1;
        m_memory.written(out + (high - i - rows) * outStrip, rows * outStrip);
        m_stats.convertedBytes += rows * outStrip;
        m_stats.strips++;
        changed = true;
    }
    if (changed) {
        s.lastChange = m_frame;
    }
}

// Brings a source that may have been written to up to date
bool TextureCache::refresh(Source& s)
{
    if (lively(s)) {
        if (own(s, false)) {
            updateOwn(s);
            s.suspect = false;
            return true;
        }
        return s.content != nullptr;
    }

    const TextureKey key = makeKey(s.img, s.sampler);
    m_stats.hashedBytes += gxChainBytes(s.img.format, s.img.width, s.img.height, s.img.levels);
    const ContentKey ck{key, s.alphaUsed};
    if (s.content && s.content->pooled && s.content->key.key == key) {
        s.suspect = false;
        return true;
    }
    if (s.content) {
        s.changes = m_frame - s.lastChange <= kChangeSpan ? s.changes + 1 : 1;
        s.lastChange = m_frame;
    }

    const auto known = m_pool.find(ck);
    if (known != m_pool.end()) {
        attach(s, known->second);
        s.suspect = false;
        m_stats.shared++;
        return true;
    }

    Content* c = nullptr;
    if (const PackEntry* e = m_pack ? m_pack->find(key) : nullptr) {
        c = makeContent(e->bytes);
        if (c && m_pack->load(*e, static_cast<u8*>(c->memory))) {
            GpuTexture& g = c->gpu;
            g.format = PicaFormat(e->format);
            g.alphaFrom = AlphaFrom(e->alphaFrom);
            g.width = e->width;
            g.height = e->height;
            g.levels = e->levels;
            g.scaleS = e->scaleS;
            g.scaleT = e->scaleT;
            m_stats.fromPack++;
        } else if (c) {
            destroy(c);
            c = nullptr;
        }
    }
    if (!c) {
        DirectPlan plan;
        if (planDirect(s.img, s.sampler, policy(s.alphaUsed), false, plan) != DecodeResult::Ok) {
            m_stats.failed++;
            return false;
        }
        c = makeContent(directBytes(plan));
        if (!c) {
            return false;
        }
        runDirect(s.img, plan, EtcEffort::Fast, static_cast<u8*>(c->memory));
        GpuTexture& g = c->gpu;
        g.format = plan.format;
        g.alphaFrom = plan.alphaFrom;
        g.width = plan.s.size;
        g.height = plan.t.size;
        g.levels = plan.levels;
        g.scaleS = plan.s.scale;
        g.scaleT = plan.t.scale;
        m_stats.made++;
        m_stats.convertedBytes += g.bytes;
        if (m_miss) {
            m_miss(m_missUser, s.img, s.sampler);
        }
    }
    m_memory.written(c->memory, c->gpu.bytes);
    c->pooled = true;
    c->key = ck;
    m_pool.emplace(ck, c);
    attach(s, c);
    s.suspect = false;
    return true;
}

bool TextureCache::isWriting(const Source& s) const
{
    return std::find(m_writing.begin(), m_writing.end(), s.key.data) != m_writing.end();
}

bool TextureCache::bind(const GxImage& img, const GxSampler& sampler, bool alphaUsed, Bound& out)
{
    m_stats.binds++;
    out = Bound{};
    if (checkImage(img) != DecodeResult::Ok) {
        m_stats.failed++;
        return false;
    }
    const AxisPlan ps = planAxis(img.width, sampler.wrapS), pt = planAxis(img.height, sampler.wrapT);
    const auto finish = [&](const GpuTexture* t) {
        u32 dropped = 0;
        while ((u32(ps.size) >> dropped) > t->width && dropped < 10) {
            dropped++;
        }
        out.texture = t;
        out.sampler = convertSampler(sampler, ps, pt, t->levels, dropped);
        return true;
    };

    const auto copy = m_copies.find(img.data);
    if (copy != m_copies.end() && copy->second.w == img.width && copy->second.h == img.height) {
        return finish(copy->second.texture);
    }

    SourceKey key{};
    key.data = img.data;
    key.tlut = hashTlut(img);
    key.shape = (img.width - 1u) | (img.height - 1u) << 10 | u32(img.order) << 20;
    key.kind = u32(img.format) | (gxIsPaletted(img.format) ? u32(img.tlutFormat) << 4 : 0) | u32(img.levels) << 8 |
               u32(ps.fit) << 16 | u32(pt.fit) << 20 | u32(alphaUsed) << 24;
    std::unique_ptr<Source>& slot = m_sources[key];
    if (!slot) {
        slot = std::make_unique<Source>();
        slot->key = key;
        slot->alphaUsed = alphaUsed;
        if (key.tlut) {
            const u32 most = gxPaletteLimit(img.format);
            slot->tlut.assign(img.tlut, img.tlut + std::size_t(img.tlutEntries < most ? img.tlutEntries : most) * 2);
        }
        m_rangesStale = true;
    }
    Source& s = *slot;
    s.img = img;
    if (key.tlut) {
        s.img.tlut = s.tlut.data();
        s.img.tlutEntries = u32(s.tlut.size() / 2);
    }
    s.sampler = sampler;
    s.lastFrame = m_frame;

    if (isWriting(s)) {
        if (!s.pending) {
            if (!own(s, true)) {
                return false;
            }
            s.pending = true;
            m_pending.push_back(&s);
        }
        s.suspect = true;
    } else if ((s.suspect || !s.content) && !s.pending) {
        if (!refresh(s) || !s.content) {
            return false;
        }
    }
    s.content->lastFrame = m_frame;
    return finish(&s.content->gpu);
}

void TextureCache::commit()
{
    for (Source* s : m_pending) {
        if (s->content) {
            updateOwn(*s);
        }
        s->pending = false;
        s->suspect = true;  // its key was never taken; the next bind outside the writing settles that
    }
    m_pending.clear();
    audit();
}

// ---- changes ----

template <class Fn>
void TextureCache::eachIn(const void* data, std::size_t bytes, Fn fn)
{
    if (m_rangesStale) {
        m_ranges.clear();
        m_longest = 0;
        for (auto& e : m_sources) {
            Source& s = *e.second;
            const std::uintptr_t b = reinterpret_cast<std::uintptr_t>(s.key.data);
            const std::size_t n = gxChainBytes(s.img.format, s.img.width, s.img.height, s.img.levels);
            m_ranges.push_back({b, b + n, &s});
            m_longest = n > m_longest ? n : m_longest;
        }
        std::sort(m_ranges.begin(), m_ranges.end(), [](const Range& a, const Range& b) { return a.begin < b.begin; });
        m_rangesStale = false;
    }
    const std::uintptr_t b = reinterpret_cast<std::uintptr_t>(data), e = b + bytes;
    const std::uintptr_t from = b > m_longest ? b - m_longest : 0;
    auto it = std::lower_bound(m_ranges.begin(), m_ranges.end(), from,
                               [](const Range& r, std::uintptr_t v) { return r.begin < v; });
    for (; it != m_ranges.end() && it->begin < e; ++it) {
        if (it->end > b) {
            fn(*it->source);
        }
    }
}

void TextureCache::noteWrite(const void* data, std::size_t bytes)
{
    if (!bytes) {
        return;
    }
    eachIn(data, bytes, [](Source& s) { s.suspect = true; });
    const std::uintptr_t b = reinterpret_cast<std::uintptr_t>(data), e = b + bytes;
    for (auto it = m_copies.begin(); it != m_copies.end();) {
        const std::uintptr_t c = reinterpret_cast<std::uintptr_t>(it->first);
        const bool over = c < e && c + it->second.bytes > b && sampleOf(it->first, it->second.bytes) != it->second.sample;
        it = over ? m_copies.erase(it) : std::next(it);
    }
}

void TextureCache::setWriting(const void* image, bool writing)
{
    const auto it = std::find(m_writing.begin(), m_writing.end(), image);
    if (writing && it == m_writing.end()) {
        m_writing.push_back(image);
    } else if (!writing && it != m_writing.end()) {
        m_writing.erase(it);
    }
}

void TextureCache::setCopy(const void* image, std::size_t bytes, u32 w, u32 h, const GpuTexture* texture)
{
    if (texture) {
        m_copies[image] = {bytes, w, h, texture, sampleOf(image, bytes)};
    } else {
        m_copies.erase(image);
    }
}

void TextureCache::forgetRange(const void* data, std::size_t bytes)
{
    std::vector<SourceKey> gone;
    eachIn(data, bytes, [&](Source& s) {
        if (!s.pending) {
            gone.push_back(s.key);
        }
    });
    for (const SourceKey& k : gone) {
        const auto it = m_sources.find(k);
        detach(*it->second);
        m_sources.erase(it);
        m_rangesStale = true;
    }
}

bool TextureCache::unchanged(const Source& s)
{
    const std::size_t all = gxChainBytes(s.img.format, s.img.width, s.img.height, s.img.levels);
    m_stats.hashedBytes += all;
    if (s.content->pooled) {
        return hashBytes(s.img.data, all) == s.content->key.key.image;
    }
    if (!s.plan.stripwise || s.plan.levels > 1) {
        return s.strips.size() == 1 && s.strips[0] == hashBytes(s.img.data, all);
    }
    for (u32 i = 0; i < s.strips.size(); i++) {
        std::size_t at, len;
        gxStripRange(s.img, i, at, len);
        if (hashBytes(s.img.data + at, len) != s.strips[i]) {
            return false;
        }
    }
    return true;
}

void TextureCache::audit()
{
    if (!m_config.auditBytes || m_sources.empty()) {
        return;
    }
    if (m_rangesStale) {
        eachIn(nullptr, 1, [](Source&) {});
    }
    std::size_t spent = 0;
    for (std::size_t n = 0; n < m_ranges.size() && spent < m_config.auditBytes; n++) {
        m_auditAt = m_auditAt + 1 < m_ranges.size() ? m_auditAt + 1 : 0;
        Source& s = *m_ranges[m_auditAt].source;
        if (s.lastFrame != m_frame || s.suspect || !s.content) {
            continue;
        }
        spent += m_ranges[m_auditAt].end - m_ranges[m_auditAt].begin;
        if (!unchanged(s)) {
            s.suspect = true;
            m_stats.missedWrites++;
            m_stats.lastMissed = s.key.data;
        }
    }
}

}  // namespace xd::tex
