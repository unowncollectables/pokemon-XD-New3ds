#include "geo_cp.h"

namespace xdgeo {

void CommandReader::setArray(int slot, const void* data, uint8_t stride, bool native) {
  sink_.onBeforeStateChange();
  st_.cp.arrays[slot] = {static_cast<const uint8_t*>(data), stride, native};
}

void CommandReader::feed(const uint8_t* data, size_t size) {
  if (pending_.empty()) {
    const size_t used = parse(data, size, false);
    if (used < size) pending_.assign(data + used, data + size);
    return;
  }
  // The buffer is swapped out so that a sink may feed more from inside a call.
  std::vector<uint8_t> work;
  work.swap(pending_);
  const size_t had = work.size();
  work.resize(had + size);
  std::memcpy(work.data() + had, data, size);
  const size_t used = parse(work.data(), work.size(), false);
  if (used < work.size()) pending_.insert(pending_.begin(), work.begin() + long(used), work.end());
}

void CommandReader::callList(const uint8_t* list, uint32_t size) {
  if (!list || !size) return;
  if (inList_) { errors.nestedList++; return; }
  if (sink_.onListBegin(list, size)) return;
  inList_ = true;
  if (parse(list, size, true) < size) errors.cutList++;
  inList_ = false;
  sink_.onListEnd();
}

uint16_t CommandReader::vertSize(int vat) {
  if (!(sizeValid_ >> vat & 1)) {
    sizeCache_[vat] = VertexFormat::from(st_.cp, vat).size;
    sizeValid_ |= uint8_t(1 << vat);
  }
  return sizeCache_[vat];
}

size_t CommandReader::parse(const uint8_t* p, size_t n, bool inList) {
  size_t at = 0;
  while (at < n) {
    const uint8_t op = p[at];
    const size_t left = n - at;
    if (op == kOpNop) { at++; continue; }

    if (op == XD_PORT_COMMAND && !inList) {
      if (left < 14) return at;
      const uint8_t kind = p[at + 1];
      const uint32_t v[3] = {be32(p + at + 2), be32(p + at + 6), be32(p + at + 10)};
      at += 14;
      if (kind == XD_PORT_ARRAY) {
        const uint32_t slot = v[0] >> 8;
        if (slot < uint32_t(kArraySlots)) setArray(int(slot), resolve_ ? resolve_(resolveUser_, v[1]) : reinterpret_cast<const uint8_t*>(uintptr_t(v[1])), uint8_t(v[0]), true);
      } else {
        sink_.onPort(kind, v);
      }
      continue;
    }
    if (op & 0x80) {
      if (op >= 0xC0) goto bad;
      if (left < 3) return at;
      const uint8_t vat = op & 7;
      RawDraw d;
      d.prim = op & 0xF8;
      if (d.prim == 0x88) d.prim = kQuads;  // the undocumented twin of quads
      d.vat = vat;
      d.count = be16(p + at + 1);
      d.vertSize = vertSize(vat);
      const size_t bytes = size_t(d.count) * d.vertSize;
      if (left - 3 < bytes) return at;
      d.verts = p + at + 3;
      if (d.count && d.vertSize) sink_.onDraw(d);
      at += 3 + bytes;
      continue;
    }

    switch (op) {
      case kOpCp:
        if (left < 6) return at;
        writeCp(p[at + 1], be32(p + at + 2));
        at += 6;
        break;
      case kOpXf: {
        if (left < 5) return at;
        const int words = (be16(p + at + 1) & 0xF) + 1;
        if (left < 5 + size_t(words) * 4) return at;
        writeXf(be16(p + at + 3), p + at + 5, words, false);
        at += 5 + size_t(words) * 4;
        break;
      }
      case kOpXfIdxA: case kOpXfIdxB: case kOpXfIdxC: case kOpXfIdxD: {
        if (left < 5) return at;
        const uint32_t v = be32(p + at + 1);
        const ArrayRef& a = st_.cp.arrays[kArrXfA + ((op - kOpXfIdxA) >> 3)];
        if (a.data) writeXf(uint16_t(v & 0xFFF), a.data + size_t(v >> 16) * a.stride, int(v >> 12 & 15) + 1, a.native);
        at += 5;
        break;
      }
      case kOpCallList: {
        if (left < 9) return at;
        const uint32_t addr = be32(p + at + 1), size = be32(p + at + 5);
        const uint8_t* list = resolve_ ? resolve_(resolveUser_, addr) : reinterpret_cast<const uint8_t*>(uintptr_t(addr));
        callList(list, size);
        at += 9;
        break;
      }
      case kOpInvalidateVtx:
        sink_.onInvalidateVtx();
        at++;
        break;
      case kOpBp:
        if (left < 5) return at;
        writeBp(be32(p + at + 1));
        at += 5;
        break;
      default:
        goto bad;
    }
    continue;
  bad:
    errors.badOpcode++;
    errors.lastBadOpcode = op;
    return n;
  }
  return at;
}

void CommandReader::writeCp(uint8_t reg, uint32_t v) {
  CpState& cp = st_.cp;
  const uint8_t group = reg & 0xF0, i = reg & 0x0F;
  uint32_t* slot = nullptr;
  switch (group) {
    case 0x50: slot = &cp.vcdLo; break;
    case 0x60: slot = &cp.vcdHi; break;
    case 0x70: slot = &cp.vatA[i & 7]; break;
    case 0x80: slot = &cp.vatB[i & 7]; break;
    case 0x90: slot = &cp.vatC[i & 7]; break;
    case 0xA0: {
      const uint8_t* data = resolve_ ? resolve_(resolveUser_, v) : reinterpret_cast<const uint8_t*>(uintptr_t(v));
      if (cp.arrays[i].data == data && !cp.arrays[i].native) return;
      sink_.onBeforeStateChange();
      cp.arrays[i].data = data;
      cp.arrays[i].native = false;
      return;
    }
    case 0xB0:
      if (cp.arrays[i].stride == uint8_t(v)) return;
      sink_.onBeforeStateChange();
      cp.arrays[i].stride = uint8_t(v);
      return;
    // 0x30/0x40 repeat the matrix index registers for the command processor;
    // the transform unit gets its own copy, which is the one we read.
    default: return;
  }
  if (*slot == v) return;
  sink_.onBeforeStateChange();
  *slot = v;
  if (group == 0x50 || group == 0x60) sizeValid_ = 0;
  else sizeValid_ &= uint8_t(~(1u << (i & 7)));
}

void CommandReader::writeXf(uint16_t addr, const uint8_t* data, int words, bool native) {
  sink_.onBeforeStateChange();
  XfState& xf = st_.xf;
  for (int k = 0; k < words; k++) {
    const uint32_t a = uint32_t(addr) + uint32_t(k);
    const uint32_t v = rd32(data + 4 * k, native);
    float f;
    std::memcpy(&f, &v, 4);
    if (a < 0x100) xf.pos[a >> 2][a & 3] = f;
    else if (a >= kXfNrmMem && a < kXfNrmMem + 96u) xf.nrm[(a - kXfNrmMem) / 3][(a - kXfNrmMem) % 3] = f;
    else if (a >= kXfPostMem && a < kXfPostMem + 256u) xf.post[(a - kXfPostMem) >> 2][a & 3] = f;
    else if (a >= kXfLightMem && a < kXfLightMem + 0x80u) xf.light[a - kXfLightMem] = v;
    else if (a >= kXfRegBase && a < uint32_t(kXfRegBase) + kXfRegCount) xf.reg[a - kXfRegBase] = v;
    else errors.badXfAddress++;
  }
  sink_.onXf(addr, words);
}

void CommandReader::writeBp(uint32_t v) {
  const uint8_t reg = uint8_t(v >> 24);
  uint32_t* r = st_.bp.reg;
  uint32_t val = v & 0xFFFFFF;
  if (reg != kBpMask) {
    // The mask register limits the next write only, then goes back to all bits.
    const uint32_t mask = r[kBpMask] ? r[kBpMask] : 0xFFFFFF;
    val = (r[reg] & ~mask) | (val & mask);
    r[kBpMask] = 0;
  }
  if (reg != kBpMask) sink_.onBeforeStateChange();
  r[reg] = val;
  if (reg != kBpMask) sink_.onBp(reg, val);
}

}  // namespace xdgeo
