// Test stand-in for the few libctru calls the port makes. Written from
// the library's documented interface; it only has to satisfy our own code.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32;

enum GPU_FORMATS { GPU_BYTE = 0, GPU_UNSIGNED_BYTE = 1, GPU_SHORT = 2, GPU_FLOAT = 3 };
enum GPU_SHADER_TYPE { GPU_VERTEX_SHADER = 0, GPU_GEOMETRY_SHADER = 1 };
enum GPU_CULLMODE { GPU_CULL_NONE = 0, GPU_CULL_FRONT_CCW = 1, GPU_CULL_BACK_CCW = 2 };
enum GPU_SCISSORMODE { GPU_SCISSOR_DISABLE = 0, GPU_SCISSOR_INVERT = 1, GPU_SCISSOR_NORMAL = 3 };
enum GPU_Primitive_t { GPU_TRIANGLES = 0 };
// Pixel side: only the values that a test looks at have names.
enum GPU_TEVSRC : u32 {};
enum GPU_TEVOP_RGB : u32 {};
enum GPU_TEVOP_A : u32 {};
enum GPU_COMBINEFUNC : u32 {};
enum GPU_TEVSCALE : u32 {};
enum GPU_BLENDEQUATION : u32 {};
enum GPU_BLENDFACTOR : u32 {};
enum GPU_LOGICOP : u32 {};
enum GPU_TESTFUNC : u32 { GPU_NEVER, GPU_ALWAYS, GPU_EQUAL, GPU_NOTEQUAL, GPU_LESS, GPU_LEQUAL, GPU_GREATER, GPU_GEQUAL };
enum GPU_STENCILOP : u32 { GPU_STENCIL_KEEP, GPU_STENCIL_ZERO, GPU_STENCIL_REPLACE };
enum GPU_WRITEMASK : u32 { GPU_WRITE_DEPTH = 0x10 };
enum GPU_FOGMODE : u32 { GPU_NO_FOG = 0, GPU_FOG = 5 };
enum GPU_GASMODE : u32 { GPU_PLAIN_DENSITY = 0 };

struct DVLE_s {};
struct DVLB_s { DVLE_s* DVLE; };
struct shaderInstance_s { int dummy; };
struct shaderProgram_s { shaderInstance_s* vertexShader; };

DVLB_s* DVLB_ParseFile(u32* data, u32 size);
void DVLB_Free(DVLB_s*);
int shaderProgramInit(shaderProgram_s*);
int shaderProgramFree(shaderProgram_s*);
int shaderProgramSetVsh(shaderProgram_s*, DVLE_s*);
s8 shaderInstanceGetUniformLocation(shaderInstance_s*, const char* name);

void* linearAlloc(size_t n);
void linearFree(void* p);
int GSPGPU_FlushDataCache(const void* p, u32 n);
