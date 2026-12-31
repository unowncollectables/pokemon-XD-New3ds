#include "geo_frontend.h"

namespace xdgeo {

namespace {
// Effects rewrite their data every frame or two; keeping those is wasted work.
// A room that is loaded over an old one changes the same memory once in a while.
constexpr uint32_t kRestless = 3;        // changes ...
constexpr uint32_t kRestlessSpan = 30;   // ... each within this many frames of the last

constexpr int kMaxPasses = 16;           // more than any material takes

void bitsOfFormat(const CpState& cp, uint16_t& arrays) {
  arrays = 0;
  auto add = [&](uint32_t fetch, int slot) { if (fetch >= 2) arrays |= uint16_t(1u << slot); };
  add(cp.vcdLo >> 9 & 3, kArrPos);
  add(cp.vcdLo >> 11 & 3, kArrNrm);
  add(cp.vcdLo >> 13 & 3, kArrClr0);
  add(cp.vcdLo >> 15 & 3, kArrClr1);
  for (int i = 0; i < 8; i++) add(cp.vcdHi >> (2 * i) & 3, kArrTex0 + i);
}
}  // namespace

GeometryFrontEnd::GeometryFrontEnd(BatchConsumer& out, int maxSlots) : reader(state, *this), out_(out), builder_(maxSlots) {}
GeometryFrontEnd::~GeometryFrontEnd() { dropCache(); }

void GeometryFrontEnd::emit(const Mesh& m) {
  for (const SubMesh& s : m.subs) {
    out_.beginRun(state, m, s);
    for (int pass = 0; pass < kMaxPasses; pass++) {
      UnitBinding units[kTexUnits];
      out_.bindUnits(state, units);
      const DrawBatch* b = batches.build(state, m, s, units);
      if (!b) { stats.skipped++; break; }
      stats.batches++;
      stats.notes |= b->notes;
      stats.verts += b->sub.vertexCount;
      stats.indices += b->sub.indexCount;
      if (!out_.draw(state, *b, pass)) break;
    }
  }
}


void GeometryFrontEnd::flush() {
  if (!builder_.active()) return;
  if (pendingEntry_) {
    // Something other than a draw turned up in the list: it can't be kept.
    builder_.finish();
    emit(pendingEntry_->mesh);
    pendingEntry_.reset();
    stats.listImpure++;
    return;
  }
  builder_.finish();
  emit(scratch_);
}

void GeometryFrontEnd::onBeforeStateChange() {
  if (builder_.active()) flush();
  else if (pendingEntry_) { pendingEntry_.reset(); stats.listImpure++; }
}

void GeometryFrontEnd::onBp(uint8_t reg, uint32_t v) {
  if (reg == kBpCopy) batches.depth.copied(state.bp);
  out_.onBp(reg, v);
}

void GeometryFrontEnd::onDraw(const RawDraw& d) {
  stats.draws++;
  stats.sourceVerts += d.count;
  if (builder_.active() && builder_.vat() != d.vat) flush();
  if (!builder_.active()) {
    Mesh& target = pendingEntry_ ? pendingEntry_->mesh : scratch_;
    if (pendingEntry_) {
      Entry& e = *pendingEntry_;
      e.vat = d.vat;
      e.vatA = state.cp.vatA[d.vat]; e.vatB = state.cp.vatB[d.vat]; e.vatC = state.cp.vatC[d.vat];
    }
    builder_.begin(state.cp, d.vat, target);
  }
  builder_.add(d);
}

bool GeometryFrontEnd::matches(const Entry& e) const {
  const CpState& cp = state.cp;
  if (e.vcdLo != cp.vcdLo || e.vcdHi != cp.vcdHi) return false;
  if (e.vatA != cp.vatA[e.vat] || e.vatB != cp.vatB[e.vat] || e.vatC != cp.vatC[e.vat]) return false;
  for (int i = 0; i < 12; i++) {
    if (!(e.arrayMask >> i & 1)) continue;
    const ArrayRef& a = cp.arrays[i];
    if (a.data != e.arrays[i].data || a.stride != e.arrays[i].stride || a.native != e.arrays[i].native) return false;
  }
  return true;
}

uint64_t GeometryFrontEnd::contentHash(const Entry& e) {
  uint64_t h = 1469598103934665603ull;
  auto eat = [&](const uint8_t* p, const uint8_t* end) { for (; p < end; p++) h = (h ^ *p) * 1099511628211ull; };
  eat(e.list, e.list + e.size);
  for (const SourceRange& r : e.ranges) if (r.begin) eat(r.begin, r.end);
  return h;
}

bool GeometryFrontEnd::onListBegin(const uint8_t* list, uint32_t size) {
  flush();
  pendingEntry_.reset();
  if (!cacheLists) return false;
  auto it = cache_.find(list);
  if (it != cache_.end()) {
    auto& v = it->second;
    for (size_t i = 0; i < v.size(); i++) {
      Entry& e = *v[i];
      if (e.size != size || !matches(e)) continue;
      if (verifyCache && !e.hash) e.hash = contentHash(e);
      if (verifyCache && contentHash(e) != e.hash) {
        stats.staleHits++;
        erase(list, i);
        break;
      }
      stats.listHits++;
      e.lastFrame = frame_;
      emit(e.mesh);
      return true;
    }
  }
  stats.listMisses++;
  auto r = restless_.find(list);
  if (r != restless_.end() && r->second.count >= kRestless && frame_ - r->second.frame <= kRestlessSpan) return false;
  pendingEntry_ = std::make_unique<Entry>();
  Entry& e = *pendingEntry_;
  e.list = list;
  e.size = size;
  e.vat = 0;
  e.vcdLo = state.cp.vcdLo;
  e.vcdHi = state.cp.vcdHi;
  e.vatA = e.vatB = e.vatC = 0;
  bitsOfFormat(state.cp, e.arrayMask);
  for (int i = 0; i < 12; i++) e.arrays[i] = state.cp.arrays[i];
  return false;
}

void GeometryFrontEnd::onListEnd() {
  if (!pendingEntry_ || !builder_.active()) {
    pendingEntry_.reset();
    flush();
    return;
  }
  builder_.finish();
  std::unique_ptr<Entry> e = std::move(pendingEntry_);
  e->lo = e->list;
  e->hi = e->list + e->size;
  for (int i = 0; i < 12; i++) {
    const SourceRange& r = e->ranges[i] = builder_.range(i);
    if (r.begin && r.begin < e->lo) e->lo = r.begin;
    if (r.begin && r.end > e->hi) e->hi = r.end;
  }
  e->mesh.verts.shrink_to_fit();
  e->mesh.indices.shrink_to_fit();
  e->mesh.kept = true;
  e->lastFrame = frame_;
  if (verifyCache) e->hash = contentHash(*e);
  cacheBytes_ += e->mesh.bytes();
  const Mesh& m = e->mesh;
  cache_[e->list].push_back(std::move(e));
  emit(m);
}

void GeometryFrontEnd::erase(const uint8_t* list, size_t index) {
  auto it = cache_.find(list);
  auto& v = it->second;
  cacheBytes_ -= v[index]->mesh.bytes();
  out_.releaseMesh(v[index]->mesh);
  v.erase(v.begin() + long(index));
  if (v.empty()) cache_.erase(it);
}

void GeometryFrontEnd::memoryChanged(const void* p, size_t n) {
  if (!n) return;
  // What has been read but not drawn yet still means the old memory.
  flush();
  const uint8_t* lo = static_cast<const uint8_t*>(p);
  const uint8_t* hi = lo + n;
  auto touches = [&](const uint8_t* b, const uint8_t* e) { return b && b < hi && e > lo; };
  for (auto it = cache_.begin(); it != cache_.end();) {
    auto& v = it->second;
    for (size_t i = 0; i < v.size();) {
      Entry& e = *v[i];
      bool hit = false;
      if (touches(e.lo, e.hi)) {
        hit = touches(e.list, e.list + e.size);
        for (const SourceRange& r : e.ranges) hit = hit || touches(r.begin, r.end);
      }
      if (!hit) { i++; continue; }
      Change& c = restless_[e.list];
      c.count = frame_ - c.frame <= kRestlessSpan ? c.count + 1 : 1;
      c.frame = frame_;
      cacheBytes_ -= e.mesh.bytes();
      out_.releaseMesh(e.mesh);
      v.erase(v.begin() + long(i));
    }
    if (v.empty()) it = cache_.erase(it); else ++it;
  }
}

void GeometryFrontEnd::dropCache() {
  for (auto& kv : cache_) for (auto& e : kv.second) out_.releaseMesh(e->mesh);
  cache_.clear();
  restless_.clear();
  cacheBytes_ = 0;
}

void GeometryFrontEnd::trim() {
  while (cacheBytes_ > cacheLimit && !cache_.empty()) {
    const uint8_t* oldest = nullptr;
    size_t index = 0;
    uint32_t age = 0;
    for (auto& kv : cache_) for (size_t i = 0; i < kv.second.size(); i++) {
      const uint32_t a = frame_ - kv.second[i]->lastFrame;
      if (!oldest || a > age) { oldest = kv.first; index = i; age = a; }
    }
    if (age == 0) return;  // all of it was used this frame
    erase(oldest, index);
  }
}

void GeometryFrontEnd::endFrame() {
  flush();
  trim();
  frame_++;
}

}  // namespace xdgeo
