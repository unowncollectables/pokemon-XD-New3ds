// Test stand-in for citro3d: remembers the state and hands each draw to the
// simulated PICA200 in pica_sim.cpp.
#pragma once
#include "3ds.h"

union C3D_FVec { struct { float w, z, y, x; }; float c[4]; };
struct C3D_AttrInfo { int count; struct { int reg; bool fixed; GPU_FORMATS fmt; int comps; } a[12]; };
struct C3D_BufInfo { int count; struct { const u8* data; int stride, attribs; u64 perm; } b[12]; };

C3D_AttrInfo* C3D_GetAttrInfo();
C3D_BufInfo* C3D_GetBufInfo();
void AttrInfo_Init(C3D_AttrInfo*);
int AttrInfo_AddLoader(C3D_AttrInfo*, int reg, GPU_FORMATS f, int comps);
int AttrInfo_AddFixed(C3D_AttrInfo*, int reg);
void C3D_FixedAttribSet(int id, float x, float y, float z, float w);
void BufInfo_Init(C3D_BufInfo*);
int BufInfo_Add(C3D_BufInfo*, const void* data, ptrdiff_t stride, int attribs, u64 perm);

C3D_FVec* C3D_FVUnifWritePtr(GPU_SHADER_TYPE, int loc, int n);
void C3D_BoolUnifSet(GPU_SHADER_TYPE, int loc, bool v);
void C3D_BindProgram(shaderProgram_s*);
void C3D_SetViewport(u32 x, u32 y, u32 w, u32 h);
void C3D_SetScissor(GPU_SCISSORMODE, u32 left, u32 top, u32 right, u32 bottom);
void C3D_CullFace(GPU_CULLMODE);
void C3D_DepthMap(bool zbuf, float scale, float offset);
enum { C3D_UNSIGNED_BYTE = 0, C3D_UNSIGNED_SHORT = 1 };
void C3D_DrawElements(GPU_Primitive_t, int count, int type, const void* indices);
