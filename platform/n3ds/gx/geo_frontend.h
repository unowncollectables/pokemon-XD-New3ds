// Ties the pieces together: command stream in, draw batches out, with display
// lists kept as ready-made meshes.
//
// A model's display list never changes, only its matrices do, so its mesh is
// built once and drawn from the cache afterwards. That is safe as long as this
// class hears about memory that changes. The game already tells the GameCube's
// caches: DCFlushRange, DCStoreRange, DCStoreRangeNoSync and DCInvalidateRange
// must call memoryChanged(). `verifyCache` finds the places that forget to.
#pragma once
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "geo_batch.h"
#include "geo_cp.h"
#include "geo_mesh.h"

namespace xdgeo {

class BatchConsumer {
 public:
  virtual ~BatchConsumer() = default;
  // A run of a mesh is about to be drawn, in as many passes as draw() asks for.
  virtual void beginRun(const GpuState&, const Mesh&, const SubMesh&) {}
  // Which generated coordinate feeds each texture unit for the coming draw. The
  // texture and TEV side knows; see UnitBinding.
  virtual void bindUnits(const GpuState& st, UnitBinding units[kTexUnits]) = 0;
  // Pixel state (TEV, blending, depth test, textures) is the consumer's to set.
  // A draw that needs more than three coordinates can be answered with several
  // passes: return true to be asked again, with `pass` one higher.
  virtual bool draw(const GpuState& st, const DrawBatch& batch, int pass) = 0;
  // A kept mesh is about to go away or change; drop the GPU copy behind mesh.gpu.
  virtual void releaseMesh(const Mesh&) {}
  virtual void onBp(uint8_t, uint32_t) {}
  virtual void onXf(uint16_t, int) {}
  // The port's own command, in its place between the draws.
  virtual void onPort(uint8_t, const uint32_t[3]) {}
};

class GeometryFrontEnd final : public CommandSink {
 public:
  GeometryFrontEnd(BatchConsumer& out, int maxSlots = kMaxSlots);
  ~GeometryFrontEnd() override;

  GpuState state;
  CommandReader reader;
  BatchBuilder batches;

  // Draws whatever is still being collected. Call before reading results, at EFB
  // copies (done here when the copy register is written) and at the end of a frame.
  void flush();
  void endFrame();
  void memoryChanged(const void* p, size_t n);
  void dropCache();

  bool cacheLists = true;
  // Compares kept meshes with the memory they came from on every use. Slow.
  bool verifyCache = false;
  size_t cacheLimit = 16u << 20;

  struct Stats {
    uint32_t draws = 0, batches = 0, skipped = 0;
    uint32_t listHits = 0, listMisses = 0, listImpure = 0;
    uint32_t staleHits = 0;   // verifyCache found changed memory nobody reported
    uint32_t verts = 0, indices = 0, sourceVerts = 0;
    uint32_t notes = 0;       // all notes seen, or-ed
  } stats;

 private:
  struct Entry {
    const uint8_t* list; uint32_t size;
    uint8_t vat;
    uint32_t vcdLo, vcdHi, vatA, vatB, vatC;
    ArrayRef arrays[12];
    uint16_t arrayMask;         // arrays the vertices index
    SourceRange ranges[12];
    const uint8_t* lo = nullptr;  // everything above lies in lo..hi
    const uint8_t* hi = nullptr;
    uint64_t hash = 0;
    uint32_t lastFrame = 0;
    Mesh mesh;
  };

  void onDraw(const RawDraw& d) override;
  bool onListBegin(const uint8_t* list, uint32_t size) override;
  void onListEnd() override;
  void onBeforeStateChange() override;
  void onBp(uint8_t reg, uint32_t v) override;
  void onXf(uint16_t addr, int words) override { out_.onXf(addr, words); }
  void onPort(uint8_t kind, const uint32_t v[3]) override { onBeforeStateChange(); out_.onPort(kind, v); }

  void emit(const Mesh& m);
  bool matches(const Entry& e) const;
  static uint64_t contentHash(const Entry& e);
  void erase(const uint8_t* list, size_t index);
  void trim();

  BatchConsumer& out_;
  MeshBuilder builder_;
  Mesh scratch_;

  std::unordered_map<const uint8_t*, std::vector<std::unique_ptr<Entry>>> cache_;
  struct Change { uint32_t frame; uint32_t count; };
  std::unordered_map<const uint8_t*, Change> restless_;  // lists whose data keeps changing
  size_t cacheBytes_ = 0;
  uint32_t frame_ = 0;

  // The list being read, until it proves to be more than plain draws.
  std::unique_ptr<Entry> pendingEntry_;
};

}  // namespace xdgeo
