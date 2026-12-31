// Numbers of the GameCube graphics hardware that the geometry half needs, in our
// own names: vertex attributes, formats, register addresses and bit positions.
#pragma once
#include <cstdint>

namespace xdgeo {

// Vertex attributes, in the order the vertex stream carries them.
enum Attr : uint8_t {
  kAttrPosMtxIdx = 0,
  kAttrTexMtxIdx0 = 1,  // ..8
  kAttrPos = 9,
  kAttrNrm = 10,
  kAttrClr0 = 11,
  kAttrClr1 = 12,
  kAttrTex0 = 13,  // ..20
  kAttrNbt = 25,
};

enum class Fetch : uint8_t { None = 0, Direct = 1, Index8 = 2, Index16 = 3 };
enum class Num : uint8_t { U8 = 0, S8 = 1, U16 = 2, S16 = 3, F32 = 4 };
enum class Clr : uint8_t { RGB565 = 0, RGB8 = 1, RGBX8 = 2, RGBA4 = 3, RGBA6 = 4, RGBA8 = 5 };

// Primitive opcodes (the low three bits of the opcode pick the vertex format).
enum Prim : uint8_t {
  kQuads = 0x80,
  kTriangles = 0x90,
  kTriStrip = 0x98,
  kTriFan = 0xA0,
  kLines = 0xA8,
  kLineStrip = 0xB0,
  kPoints = 0xB8,
};

// Command stream opcodes.
enum Op : uint8_t {
  kOpNop = 0x00,
  kOpCp = 0x08,
  kOpXf = 0x10,
  kOpXfIdxA = 0x20,
  kOpXfIdxB = 0x28,
  kOpXfIdxC = 0x30,
  kOpXfIdxD = 0x38,
  kOpCallList = 0x40,
  kOpInvalidateVtx = 0x48,
  kOpBp = 0x61,
};

// Array slots of the command processor: position, normal, colours, texture
// coordinates, then the four arrays that indexed matrix loads read.
enum ArraySlot : uint8_t {
  kArrPos = 0, kArrNrm = 1, kArrClr0 = 2, kArrClr1 = 3, kArrTex0 = 4,
  kArrXfA = 12, kArraySlots = 16,
};

// Transform unit memory and registers.
constexpr uint16_t kXfPosMem = 0x000;   // 64 rows of 4: position and texture matrices
constexpr uint16_t kXfNrmMem = 0x400;   // 32 rows of 3: normal matrices
constexpr uint16_t kXfPostMem = 0x500;  // 64 rows of 4: second-stage texture matrices
constexpr uint16_t kXfLightMem = 0x600;
constexpr uint16_t kXfRegBase = 0x1000;
constexpr uint16_t kXfRegCount = 0x58;
enum XfReg : uint8_t {
  kXfClipDisable = 0x05, kXfVtxSpecs = 0x08, kXfNumChans = 0x09, kXfAmb0 = 0x0A, kXfMat0 = 0x0C,
  kXfColorCtrl0 = 0x0E, kXfAlphaCtrl0 = 0x10, kXfDualTex = 0x12, kXfMatIdxA = 0x18, kXfMatIdxB = 0x19,
  kXfViewport = 0x1A, kXfProjection = 0x20, kXfNumTexGens = 0x3F, kXfTexGen0 = 0x40, kXfPostTex0 = 0x50,
};

// Pixel-side registers that decide geometry: culling, scissor, line and point
// size, and which depths meet in the buffer.
enum BpReg : uint8_t {
  kBpGenMode = 0x00, kBpScissorTL = 0x20, kBpScissorBR = 0x21, kBpLinePoint = 0x22,
  kBpCoordSize0 = 0x30, kBpZMode = 0x40, kBpCopySource = 0x49, kBpCopySize = 0x4A, kBpCopy = 0x52,
  kBpScissorOffset = 0x59, kBpMask = 0xFE,
};

// The rasteriser adds this to screen coordinates.
constexpr float kScreenBias = 342.0f;

constexpr int kMaxTexGens = 8;

}  // namespace xdgeo
