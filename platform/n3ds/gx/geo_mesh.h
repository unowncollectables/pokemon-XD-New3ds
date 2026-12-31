// Turns the primitives of the command stream into vertex and index buffers in
// a layout the PICA200 can read.
//
// Numbers keep the size they have on the disc where the PICA200 knows the type
// (s8, u8, s16, f32); the fixed-point scale goes to the shader. That keeps
// models small on the 3DS's shared memory bus. u16 has no counterpart and
// becomes f32. Quads, strips and fans become indexed triangles, and equal
// vertices are stored once.
#pragma once
#include <cstdint>
#include <vector>

#include "geo_cp.h"

namespace xdgeo {

// Same numbering as the PICA200's attribute types.
enum class PicaNum : uint8_t { S8 = 0, U8 = 1, S16 = 2, F32 = 3 };

struct Stream {
  bool on = false;
  PicaNum num = PicaNum::F32;
  uint8_t comps = 0;
  uint8_t offset = 0;     // in the interleaved vertex
  float scale = 1.0f;     // stored number * scale = value
};

enum class Topology : uint8_t { Triangles, Lines, Points };

constexpr int kMaxSlots = 10;             // matrix slots the shader can hold
constexpr uint8_t kDefaultRow = 0xFF;     // "the row the index registers name at draw time"

// A run of indices that shares one set of matrices and fits 16-bit indices.
struct SubMesh {
  Topology topo = Topology::Triangles;
  uint32_t firstVertex = 0, vertexCount = 0;
  uint32_t firstIndex = 0, indexCount = 0;   // indices count from firstVertex
  uint8_t slots = 0;
  uint8_t posRow[kMaxSlots] = {};            // matrix memory row per slot
  uint8_t texRow[8][kMaxSlots] = {};         // same for coordinates with their own index
};

struct Mesh {
  std::vector<uint8_t> verts;
  std::vector<uint16_t> indices;
  std::vector<SubMesh> subs;
  uint8_t stride = 0;
  Stream pos, nrm, clr[2], tex[8];
  Stream slot;                // one u8: slot * 3, the shader's row offset
  uint8_t texIdxMask = 0;     // coordinates whose matrix the vertices name
  bool missingArray = false;  // an indexed attribute had no array; zeros were stored
  uint32_t droppedPrims = 0;  // primitives whose vertex count does not add up

  // For the backend: its copy of this mesh, and a number that changes when the content does.
  mutable void* gpu = nullptr;
  uint32_t serial = 0;
  bool kept = false;          // lives in the cache; worth a GPU copy of its own

  void clear();
  size_t bytes() const { return verts.size() + indices.size() * 2; }
};

// One vertex read back from a mesh as plain values.
struct CpuVertex {
  float pos[3] = {}, nrm[3] = {}, tex[8][2] = {};
  uint8_t clr[2][4] = {{255, 255, 255, 255}, {255, 255, 255, 255}};
  uint8_t slot = 0;
};
void readVertex(const Mesh& m, const SubMesh& s, uint32_t i, CpuVertex& out);

struct SourceRange { const uint8_t* begin = nullptr; const uint8_t* end = nullptr; };

class MeshBuilder {
 public:
  // maxSlots: how many matrices one draw may use (3..kMaxSlots). Meshes that
  // need more are cut into several.
  explicit MeshBuilder(int maxSlots = kMaxSlots) : maxSlots_(maxSlots < 3 ? 3 : maxSlots > kMaxSlots ? kMaxSlots : maxSlots) {}

  void begin(const CpState& cp, int vat, Mesh& out);
  void add(const RawDraw& d);
  void finish();
  bool active() const { return mesh_ != nullptr; }
  int vat() const { return vat_; }

  // Array memory the last mesh was read from, per array slot.
  const SourceRange& range(int slot) const { return ranges_[slot]; }

 private:
  struct SlotKey { uint8_t pos; uint8_t tex[8]; };
  void newSub(Topology t);
  void closeSub();
  uint16_t vertex(const uint8_t* raw);
  bool fits(const uint8_t* const* v, int n) const;
  int findSlot(const uint8_t* raw) const;
  int slotFor(const uint8_t* raw);
  SlotKey slotKey(const uint8_t* raw) const;
  void encode(const uint8_t* raw, uint8_t slot);
  void prim(const uint8_t* const* v, int n);
  void growTable();

  int maxSlots_;
  int vat_ = 0;
  Mesh* mesh_ = nullptr;
  const CpState* cp_ = nullptr;
  VertexFormat fmt_;
  SubMesh cur_;
  bool open_ = false;
  std::vector<uint8_t> raw_;      // source bytes of each stored vertex of the current run
  std::vector<uint32_t> table_;   // hash table over raw_, index + 1
  uint32_t tableMask_ = 0;
  uint32_t minIdx_[kArraySlots], maxIdx_[kArraySlots];
  SourceRange ranges_[kArraySlots];
};

}  // namespace xdgeo
