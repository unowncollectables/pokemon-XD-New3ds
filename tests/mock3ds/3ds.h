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
enum GPU_TEVOP_RGB : u32 { GPU_TEVOP_RGB_SRC_ALPHA = 2, GPU_TEVOP_RGB_ONE_MINUS_SRC_ALPHA, GPU_TEVOP_RGB_SRC_R, GPU_TEVOP_RGB_ONE_MINUS_SRC_R };
enum GPU_TEVOP_A : u32 { GPU_TEVOP_A_SRC_ALPHA, GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA, GPU_TEVOP_A_SRC_R, GPU_TEVOP_A_ONE_MINUS_SRC_R };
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
// Textures: numbers and places of the fields as the chip has them.
enum GPU_TEXCOLOR : u32 { GPU_RGBA8, GPU_RGB8, GPU_RGBA5551, GPU_RGB565, GPU_RGBA4, GPU_LA8, GPU_HILO8, GPU_L8, GPU_A8, GPU_LA4, GPU_L4, GPU_A4, GPU_ETC1, GPU_ETC1A4 };
enum GPU_TEXTURE_WRAP_PARAM : u32 { GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_BORDER, GPU_REPEAT, GPU_MIRRORED_REPEAT };
enum GPU_TEXTURE_FILTER_PARAM : u32 { GPU_NEAREST, GPU_LINEAR };
enum GPU_TEXTURE_MODE_PARAM : u32 { GPU_TEX_2D = 0, GPU_TEX_PROJECTION = 3 };
constexpr u32 GPU_TEXTURE_ETC1_PARAM = 1u << 5;
constexpr u32 GPU_TEXTURE_MAG_FILTER(u32 v) { return v << 1; }
constexpr u32 GPU_TEXTURE_MIN_FILTER(u32 v) { return v << 2; }
constexpr u32 GPU_TEXTURE_WRAP_T(u32 v) { return v << 8; }
constexpr u32 GPU_TEXTURE_WRAP_S(u32 v) { return v << 12; }
constexpr u32 GPU_TEXTURE_MIP_FILTER(u32 v) { return v << 24; }
constexpr u32 GPU_TEXTURE_MODE(u32 v) { return v << 28; }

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
void* linearMemAlign(size_t n, size_t alignment);
void linearFree(void* p);
int GSPGPU_FlushDataCache(const void* p, u32 n);

// Where the next command goes (tests/geo/command_list.cpp).
extern u32 *gpuCmdBuf, gpuCmdBufSize, gpuCmdBufOffset;  // sizes in words
inline void GPUCMD_SetBuffer(u32* at, u32 size, u32 offset) { gpuCmdBuf = at; gpuCmdBufSize = size; gpuCmdBufOffset = offset; }

// The chip as a whole: video memory, events, moving pictures, the screens
// (tests/screen/chip.cpp).
void* vramAlloc(size_t n);
void vramFree(void* p);
u32 osConvertVirtToPhys(const void* p);  // 0 for memory the graphics chip can't reach
enum GSPGPU_Event { GSPGPU_EVENT_VBlank0 = 2, GSPGPU_EVENT_PPF = 4, GSPGPU_EVENT_P3D = 5 };
typedef void (*ThreadFunc)(void*);
void gspSetEventCallback(GSPGPU_Event id, ThreadFunc cb, void* data, bool oneShot);
enum GSPGPU_FramebufferFormat { GSP_RGBA8_OES = 0, GSP_BGR8_OES = 1 };
enum gfxScreen_t { GFX_TOP = 0, GFX_BOTTOM = 1 };
int gspPresentBuffer(unsigned screen, unsigned swap, const void* fbA, const void* fbB, u32 stride, u32 mode);
enum GX_TRANSFER_FORMAT { GX_TRANSFER_FMT_RGBA8 = 0, GX_TRANSFER_FMT_RGB8 = 1 };
constexpr u32 GX_BUFFER_DIM(u32 w, u32 h) { return h << 16 | (w & 0xFFFF); }
constexpr u32 GX_TRANSFER_IN_FORMAT(u32 f) { return f << 8; }
constexpr u32 GX_TRANSFER_OUT_FORMAT(u32 f) { return f << 12; }
constexpr u32 GX_CMDLIST_FLUSH = 2;
