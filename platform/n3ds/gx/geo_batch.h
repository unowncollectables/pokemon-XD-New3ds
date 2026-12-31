// One draw call for the PICA200: a mesh plus everything geometric that has to
// be set for it. Plain data, no 3DS headers.
#pragma once
#include <cstdint>
#include <vector>

#include "geo_mesh.h"
#include "geo_xform.h"

namespace xdgeo {

constexpr int kTexUnits = 3;

// What the texture side decides: which generated coordinate feeds a PICA200
// texture unit, and how GX coordinates become coordinates of the image as it
// was uploaded (padding to a power of two, rows counted from the bottom).
//   u = s * sScale + sOff,  v = t * tScale + tOff
struct UnitBinding {
  int8_t coord = -1;  // -1: unit unused
  float sScale = 1, tScale = 1, sOff = 0, tOff = 0;
};

struct TexUnit {
  enum Mode : uint8_t {
    Off,
    Vertex,     // input: coordinate `meshTex` of the mesh (x, y, any, 1)
    ModelPos,   // input: the position before its matrix (x, y, z, 1)
    EyeNormal,  // input: the unit normal in view space (x, y, z, 1)
    Color,      // input: the lit colour 0 (r, g, b, 1)
    Cpu,        // input: DrawBatch::cpuTex, already generated (s, t, q, 1)
  } mode = Off;
  uint8_t meshTex = 0;
  bool projective = false;   // unit 0 only: divide by q per pixel
  float row[3][4] = {{0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 1}};  // s, t, q
};

enum class NormalSource : uint8_t { None, FromPosition, Palette };

// Things that are not exactly what the GameCube does, or that somebody else
// has to handle. A batch without notes is meant to be exact.
enum Note : uint32_t {
  kNoteEmboss = 1 << 0,            // bump offset left out
  kNoteColor1 = 1 << 1,            // needs the second colour channel; the PICA200 has one
  kNoteVertexDivide = 1 << 2,      // projective coordinate off unit 0: divided per vertex
  kNoteBinormalSource = 1 << 3,    // coordinate made from binormals: not supported, unit off
  kNoteMissingArray = 1 << 4,      // the mesh was read without one of its arrays
  kNoteLitExpanded = 1 << 5,       // a lit line or point: drawn unlit
  kNoteWidened = 1 << 6,           // line or point widened to the least visible size
  kNoteNoTexSource = 1 << 7,       // coordinate made from an attribute the vertices lack
  kNoteNoNormal = 1 << 8,          // lighting is on but the vertices have no normal
  kNoteDepthMixed = 1 << 9,        // compared with depths made by another kind of projection: the order may differ
};

struct DrawBatch {
  const Mesh* mesh = nullptr;
  SubMesh sub;

  bool clipSpace = false;    // positions are final clip coordinates (4 floats); no matrices apply
  float posScale = 1.0f;     // stored position * posScale = value
  uint8_t slots = 0;
  float pos[kMaxSlots][3][4];
  NormalSource normals = NormalSource::None;
  float nrm[kMaxSlots][3][3];  // filled for Palette
  bool lit = false;            // some colour channel in use has its lights on

  float proj[4][4];          // view space to image clip space, screen turn and viewport included
  IntRect viewport, scissor;
  Cull cull = Cull::None;
  xdgx::DepthMap depth;      // the fog table of this draw is built from this too

  TexUnit tex[kTexUnits];
  std::vector<float> cpuTex[kTexUnits];  // 3 floats per vertex of `sub`

  uint32_t notes = 0;
};

struct BatchConfig {
  ScreenTarget target;
  // Lines and points thinner than this many target pixels are widened to it.
  // At 320x240 the GameCube's one-pixel line is half a pixel and would flicker
  // or vanish. 0 keeps the true size.
  float minLinePixels = 1.0f;
};

class BatchBuilder {
 public:
  BatchConfig config;
  DepthScene depth;

  // Builds the batch for one run of a mesh under the current state. Returns null when
  // nothing would be visible (culled, empty viewport or scissor). The batch
  // lives until the next call.
  const DrawBatch* build(const GpuState& st, const Mesh& mesh, const SubMesh& sub, const UnitBinding units[kTexUnits]);

 private:
  bool screen(const GpuState& st);
  void triangles(const GpuState& st, const Mesh& m, const SubMesh& s, const UnitBinding* u);
  bool expand(const GpuState& st, const Mesh& m, const SubMesh& s, const UnitBinding* u);
  void texUnit(const GpuState& st, const Mesh& m, const SubMesh& s, int unit, const UnitBinding& u);
  void cpuUnit(const GpuState& st, const Mesh& m, const SubMesh& s, int unit, const UnitBinding& u, const TexGenInfo& g, int coord);

  DrawBatch b_;
  ScreenMap map_;
  bool nrmFixed_ = false;   // the normal palette is spoken for
  Mesh expanded_;
};

// Number of colour channels in use with lights on, from the transform registers.
bool lightingOn(const XfState& xf);

}  // namespace xdgeo
