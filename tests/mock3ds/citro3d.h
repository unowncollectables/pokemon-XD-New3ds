// Test stand-in for the parts of citro3d that the port calls, so that its 3DS
// side can be compiled and run on a PC. Our own reading of the library: it
// proves nothing about the real one. Each test supplies the functions it uses:
// tests/geo/pica_sim.cpp hands draws to a simulated PICA200, and
// tests/materials/mock_state.cpp remembers the pixel state and the bound textures.
#pragma once
#include "3ds.h"

// ---- Vertex side
union C3D_FVec { struct { float w, z, y, x; }; float c[4]; };
struct C3D_AttrInfo { int count; struct { int reg; bool fixed; GPU_FORMATS fmt; int comps; } a[12]; };
struct C3D_BufInfo { int count; struct { const u8* data; int stride, attribs; u64 perm; } b[12]; };

C3D_AttrInfo* C3D_GetAttrInfo();
C3D_BufInfo* C3D_GetBufInfo();
void C3D_SetAttrInfo(C3D_AttrInfo*);
void C3D_SetBufInfo(C3D_BufInfo*);
void AttrInfo_Init(C3D_AttrInfo*);
int AttrInfo_AddLoader(C3D_AttrInfo*, int reg, GPU_FORMATS f, int comps);
int AttrInfo_AddFixed(C3D_AttrInfo*, int reg);
void C3D_FixedAttribSet(int id, float x, float y, float z, float w);
void BufInfo_Init(C3D_BufInfo*);
int BufInfo_Add(C3D_BufInfo*, const void* data, ptrdiff_t stride, int attribs, u64 perm);

C3D_FVec* C3D_FVUnifWritePtr(GPU_SHADER_TYPE, int loc, int n);
void C3D_FVUnifSet(GPU_SHADER_TYPE, int loc, float x, float y, float z, float w);
void C3D_IVUnifSet(GPU_SHADER_TYPE, int loc, int x, int y, int z, int w);
void C3D_BoolUnifSet(GPU_SHADER_TYPE, int loc, bool v);
void C3D_BindProgram(shaderProgram_s*);
void C3D_SetViewport(u32 x, u32 y, u32 w, u32 h);
void C3D_SetScissor(GPU_SCISSORMODE, u32 left, u32 top, u32 right, u32 bottom);
void C3D_CullFace(GPU_CULLMODE);
void C3D_DepthMap(bool zbuf, float scale, float offset);
enum { C3D_UNSIGNED_BYTE = 0, C3D_UNSIGNED_SHORT = 1 };
void C3D_DrawElements(GPU_Primitive_t, int count, int type, const void* indices);

// ---- Pixel side
enum C3D_TexEnvMode { C3D_RGB = 1, C3D_Alpha = 2, C3D_Both = 3 };
struct C3D_TexEnv { u32 src[2][3], op[2][3], func[2], scale[2], color; };
struct C3D_FogLut { u32 data[128]; };
struct C3D_Tex { void* data; GPU_TEXCOLOR fmt; size_t size; u16 width, height; u32 param, border; u16 lodBias; u8 maxLevel, minLevel; };

C3D_TexEnv* C3D_GetTexEnv(int i);
void C3D_TexEnvInit(C3D_TexEnv*);
void C3D_TexEnvSrc(C3D_TexEnv*, C3D_TexEnvMode, GPU_TEVSRC, GPU_TEVSRC, GPU_TEVSRC);
void C3D_TexEnvOpRgb(C3D_TexEnv*, GPU_TEVOP_RGB, GPU_TEVOP_RGB, GPU_TEVOP_RGB);
void C3D_TexEnvOpAlpha(C3D_TexEnv*, GPU_TEVOP_A, GPU_TEVOP_A, GPU_TEVOP_A);
void C3D_TexEnvFunc(C3D_TexEnv*, C3D_TexEnvMode, GPU_COMBINEFUNC);
void C3D_TexEnvScale(C3D_TexEnv*, C3D_TexEnvMode, GPU_TEVSCALE);
void C3D_TexEnvColor(C3D_TexEnv*, u32);
void C3D_TexEnvBufUpdate(C3D_TexEnvMode, int);
void C3D_TexEnvBufColor(u32);
void C3D_ColorLogicOp(GPU_LOGICOP);
void C3D_AlphaBlend(GPU_BLENDEQUATION, GPU_BLENDEQUATION, GPU_BLENDFACTOR, GPU_BLENDFACTOR, GPU_BLENDFACTOR, GPU_BLENDFACTOR);
void C3D_AlphaTest(bool, GPU_TESTFUNC, int);
void C3D_DepthTest(bool, GPU_TESTFUNC, GPU_WRITEMASK);
void C3D_StencilTest(bool, GPU_TESTFUNC, int, int, int);
void C3D_StencilOp(GPU_STENCILOP, GPU_STENCILOP, GPU_STENCILOP);
void C3D_FogGasMode(GPU_FOGMODE, GPU_GASMODE, bool);
void C3D_FogColor(u32);
void C3D_FogLutBind(C3D_FogLut*);
void C3D_TexBind(int unit, C3D_Tex*);  // keeps the pointer

// ---- Targets and frames (tests/screen/chip.cpp)
enum GPU_COLORBUF : u32 { GPU_RB_RGBA8 = 0 };
enum GPU_DEPTHBUF : u32 { GPU_RB_DEPTH16 = 0, GPU_RB_DEPTH24 = 2, GPU_RB_DEPTH24_STENCIL8 = 3 };
enum GPU_TEXFACE { GPU_TEXFACE_2D = 0 };
struct C3D_FrameBuf { void* colorBuf; void* depthBuf; u16 width, height; GPU_COLORBUF colorFmt; GPU_DEPTHBUF depthFmt; bool block32; u8 colorMask : 4, depthMask : 4; };
bool C3D_Init(size_t commandBytes);
void C3D_Fini();
bool C3D_FrameBegin(u8 flags);
void C3D_FrameSplit(u8 flags);
void C3D_FrameEnd(u8 flags);
void C3D_SyncDisplayTransfer(u32* in, u32 inDim, u32* out, u32 outDim, u32 flags);
bool C3D_TexInit(C3D_Tex*, u16 w, u16 h, GPU_TEXCOLOR);
bool C3D_TexInitVRAM(C3D_Tex*, u16 w, u16 h, GPU_TEXCOLOR);
void C3D_TexDelete(C3D_Tex*);
u32 C3D_CalcDepthBufSize(u32 w, u32 h, GPU_DEPTHBUF);
void C3D_FrameBufTex(C3D_FrameBuf*, C3D_Tex*, GPU_TEXFACE, int level);
void C3D_FrameBufDepth(C3D_FrameBuf*, void*, GPU_DEPTHBUF);
void C3D_SetFrameBuf(C3D_FrameBuf*);
