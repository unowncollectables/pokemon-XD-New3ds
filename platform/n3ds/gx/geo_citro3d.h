// The part that touches the 3DS: puts a DrawBatch into citro3d state.
// It sets vertex data, matrices, viewport, scissor, culling and the depth range.
// Texture units, TEV, blending, depth and alpha tests belong to others and must
// be set before draw().
#pragma once
#include <3ds.h>
#include <citro3d.h>

#include <vector>

#include "cmd_room.h"
#include "geo_batch.h"

namespace xdgeo {

class GeoCitro3d {
 public:
  // `shbin` is geo.v.pica put through picasso.
  bool init(const void* shbin, u32 size);
  void exit();

  // Call right after C3D_FrameBegin: memory used for one-off data two frames ago is free again,
  // and everything is sent to the chip anew with the next draw.
  void beginFrame();
  // Returns false (and draws nothing) when linear memory ran out.
  // `colors`, if given, are finished ones, 4 numbers of 0..1 a vertex of the batch;
  // the lighting block has to be set to pass them on.
  bool draw(const DrawBatch& b, const float* colors = nullptr);
  shaderInstance_s* vertexShader() { return program_.vertexShader; }
  // For BatchConsumer::releaseMesh. The memory goes back once the GPU is done with it.
  void release(const Mesh& m);

  // Colour out = vertex colour (0..255) * mul + add, while there is no lighting in the shader.
  void setColor(const float mul[4], const float add[4]);
  // Texture unit 0 has to be in projection mode for the batch just given to draw().
  static bool wantsProjection(const DrawBatch& b) { return b.tex[0].mode != TexUnit::Off && b.tex[0].projective; }

  CommandRoom commands;
  u32 failedDraws = 0;
  size_t linearInMeshes = 0;

 private:
  struct GpuMesh { u8* mem; u32 bytes; u32 indexAt; u32 serial; };
  struct Chunk { u8* mem; u32 size, used; };
  u8* scratch(u32 bytes);
  u8* piece(u32 bytes);
  void allFree();
  const GpuMesh* upload(const Mesh& m);
  void setAttributes(const DrawBatch& b, const u8* base, float* const cpu[kTexUnits], const float* colors);
  void setUniforms(const DrawBatch& b);

  DVLB_s* dvlb_ = nullptr;
  shaderProgram_s program_;
  int uPos_, uNrm_, uProj_, uTex_, uMisc_, uMul_, uAdd_;
  int bClipped_, bNormal_, bPal_, bUnit_[kTexUnits][2];
  std::vector<Chunk> chunks_[2];
  std::vector<u8*> dead_[2];
  int gen_ = 0;
};

}  // namespace xdgeo
