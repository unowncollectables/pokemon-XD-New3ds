// The one place where everything the game draws comes together.
//
// Commands go in (gx_fifo.h), batches of triangles come out of the geometry part,
// and here each gets its material, its textures, its light and its fog and becomes
// one or more draws of the 3DS's chip. Copies of the screen, the finished picture
// and the marks in the stream are dealt with here as well.
//
//   commands -> GeometryFrontEnd -> Renderer -> GeoCitro3d, Screen -> citro3d
//                                      |
//                MatRegs, planner, TextureCache, mat_light, mat_fog
#pragma once
#include <memory>
#include <unordered_map>

#include "geo_citro3d.h"
#include "geo_frontend.h"
#include "gx_fifo.h"
#include "mat_citro3d.h"
#include "mat_regs.h"
#include "render_screen.h"
#include "tex_citro3d.h"

namespace xdr {

struct RenderConfig {
  xdgeo::Fit fit = xdgeo::Fit::Pillarbox;
  xd::tex::TextureCache::Config textures;
  // Turns a material into passes. The port's planner; another one, like the
  // stage-by-stage TEV mapping, only has to keep to the same words.
  bool (*plan)(const MatGxState&, const xdgx::MatHints&, xdgx::MatPlan*) = xdgx::mat_plan;
  // Called once per picture, between two frames.
  void (*betweenFrames)() = nullptr;
};

class Renderer final : public xdgeo::BatchConsumer, public XdGpReader {
 public:
  Renderer();
  ~Renderer();
  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;

  // `shader` is geo.v.pica through picasso. False: no memory, or not that shader.
  bool init(const void* shader, uint32_t bytes, const RenderConfig& config);
  void exit();

  // The game's memory changed in this range; see geo_frontend.h and tex_cache.h.
  void memoryChanged(const void* p, size_t n);

  xdgeo::GeometryFrontEnd front;
  xdgeo::GeoCitro3d gpu;
  Screen screen;
  std::unique_ptr<xd::tex::TextureCache> textures;

  // For a texture in linear memory that is not in the cache (movies): it is drawn
  // from in this frame, and: wait until no frame draws from it any more.
  void keepForFrame(const void* texels);
  void waitFor(const void* texels);
  // Draws a movie's picture and returns the texels it takes (xd_movie_gpu.h, xd_movie_play).
  const void* (*movie)(uint32_t note) = nullptr;
  // Something else has drawn: nothing that was set before is still there.
  void forgetState();

  struct Stats {
    uint32_t frames = 0, draws = 0, passes = 0, plans = 0;
    uint32_t lightByProcessor = 0;     // draws whose light the shader could not do
    // Draws left out, by reason. All of these mean that something is missing in the picture.
    uint32_t noPlan = 0, noState = 0, noTexture = 0, noMemory = 0;
    // Drawn, but not as the GameCube would.
    uint32_t warpFlat = 0, depthTexture = 0, copyRepeat = 0;
    uint32_t planFail[8] = {}, stateFail[8] = {}, planFlags = 0, stateFlags = 0;
    uint32_t batchNotes = 0;
    uint32_t models = 0;               // draws in perspective
  } stats;

  // ---- XdGpReader
  void play(const uint8_t* commands, uint32_t bytes) override;
  bool drawing() override;
  static bool busy();
  void abort() override;

 private:
  // ---- BatchConsumer
  void beginRun(const xdgeo::GpuState& st, const xdgeo::Mesh& m, const xdgeo::SubMesh& s) override;
  void bindUnits(const xdgeo::GpuState& st, xdgeo::UnitBinding units[xdgeo::kTexUnits]) override;
  bool draw(const xdgeo::GpuState& st, const xdgeo::DrawBatch& b, int pass) override;
  void releaseMesh(const xdgeo::Mesh& m) override { gpu.release(m); }
  void onBp(uint8_t reg, uint32_t v) override;
  void onXf(uint16_t addr, int words) override;
  void onPort(uint8_t kind, const uint32_t v[3]) override;

  struct Recipe {        // a material, ready to be drawn
    bool planned = false, listed = false;
    xdgx::MatPlan plan;
    xdgx::MatDrawList list;
  };
  struct RecipeKey {
    MatGxState gx;
    xdgx::GxPixelState px;
    xdgx::MatHints hints;
    bool operator==(const RecipeKey& o) const { return memcmp(this, &o, sizeof *this) == 0; }
  };
  struct RecipeHash { size_t operator()(const RecipeKey& k) const; };
  struct FogTable {
    xdgx::GxFog fog;
    xdgx::DepthMap map;
    C3D_FogLut lut;
    uint32_t used = 0;
  };

  void openFrame(bool newPicture);
  void report();
  void submit(const CopyOrder* picture);   // null: only to get the chip going
  void copy();
  const Recipe& recipe(const xdgeo::GpuState& st);
  uint8_t projectiveMaps(const xdgeo::GpuState& st, const xdgeo::Mesh& m, const xdgeo::SubMesh& s) const;
  bool texture(const xdgeo::GpuState& st, const xdgx::MatTexBind& t, bool alphaRead, int unit, xdgeo::UnitBinding& u);
  void loadPalette(const xdgeo::GpuState& st);
  bool light(const xdgeo::GpuState& st, const xdgeo::DrawBatch& b, const xdgx::MatPass& p);
  void setLight(const xdgx::MatLightUniforms& u);
  void setFog(const xdgeo::GpuState& st, const xdgeo::DrawBatch& b, uint8_t kind);
  void placeOnScreen(const xdgeo::DrawBatch& b);

  RenderConfig config_;
  xd::tex::LinearTextureMemory memory_;
  xdgx::MatRegs regs_;
  xdgx::GxLighting lighting_;
  bool lightingStale_ = true;
  xdgx::MatHints light_hints_;
  std::vector<uint8_t> palettes_;            // the half of texture memory that holds palettes
  uint32_t paletteEntries_[1024] = {};       // how many were loaded at each place
  std::unordered_map<RecipeKey, std::unique_ptr<Recipe>, RecipeHash> recipes_;
  const Recipe* now_ = nullptr;              // of the run being drawn
  int step_ = 0;                             // its next draw
  bool skip_ = false;
  bool onSecond_ = false;
  uint8_t mark_ = 0;
  uint8_t projective_ = 0;
  C3D_Tex tex_[xdgeo::kTexUnits];
  bool texSet_[xdgeo::kTexUnits] = {};
  int left_ = xdgeo::kTexUnits;              // the units from here on have nothing to do,
  bool leftVideo_ = false;                   // and what screen.leaveUnits gave them
  bool alphaIsRed_[xdgeo::kTexUnits] = {};
  xdgx::MatLightLocs lightAt_;
  xdgx::MatLightUniforms lastLight_;
  bool lightSet_ = false;
  FogTable fog_[16];
  uint32_t fogTime_ = 0;
  std::vector<float> colors_;                // made by the processor, 4 a vertex
  xdgeo::DrawBatch placed_;
  bool open_ = false;                        // a frame is being recorded
  uint32_t frame_ = 0;
  int waitedFrom_ = 0;
  uint32_t models_ = 0;                      // stats.models at the last picture
  std::unordered_map<const void*, uint32_t> kept_;
};

}  // namespace xdr
