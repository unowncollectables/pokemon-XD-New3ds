/* The calls that give a vertex its values, one store or a few each. The macro
 * XD_VERTEX_CALL(name, arguments, body) decides whether they are declared or made. */
#include "../gx/xd_pipe.h"
#ifndef XD_VERTEX_CALL
#define XD_VERTEX_CALL(name, args, body) void name args;
#define XD_VERTEX_CALLS_DEFAULT
#endif
#ifdef __cplusplus
extern "C" {
#endif
#define XD_V1(name, sfx, T, put) XD_VERTEX_CALL(name##1##sfx, (T a), put(a);)
#define XD_V2(name, sfx, T, put) XD_VERTEX_CALL(name##2##sfx, (T a, T b), put(a); put(b);)
#define XD_V3(name, sfx, T, put) XD_VERTEX_CALL(name##3##sfx, (T a, T b, T c), put(a); put(b); put(c);)
#define XD_V4(name, sfx, T, put) XD_VERTEX_CALL(name##4##sfx, (T a, T b, T c, T d), put(a); put(b); put(c); put(d);)
#define XD_VX(name) XD_V1(name, x16, unsigned short, xd_put16) XD_V1(name, x8, unsigned char, xd_put8)
#define XD_PUT_S8(v) xd_put8((uint8_t)(v))
#define XD_PUT_S16(v) xd_put16((uint16_t)(v))
#define XD_PUT_S32(v) xd_put32((uint32_t)(v))

XD_V1(GXCmd, u8, unsigned char, xd_put8) XD_V1(GXCmd, u16, unsigned short, xd_put16) XD_V1(GXCmd, u32, unsigned int, xd_put32)
XD_V1(GXParam, u8, unsigned char, xd_put8) XD_V1(GXParam, u16, unsigned short, xd_put16) XD_V1(GXParam, u32, unsigned int, xd_put32)
XD_V1(GXParam, s8, signed char, XD_PUT_S8) XD_V1(GXParam, s16, short, XD_PUT_S16) XD_V1(GXParam, s32, int, XD_PUT_S32)
XD_V1(GXParam, f32, float, xd_putf) XD_V3(GXParam, f32, float, xd_putf) XD_V4(GXParam, f32, float, xd_putf)

XD_V3(GXPosition, f32, float, xd_putf) XD_V3(GXPosition, u8, unsigned char, xd_put8) XD_V3(GXPosition, s8, signed char, XD_PUT_S8)
XD_V3(GXPosition, u16, unsigned short, xd_put16) XD_V3(GXPosition, s16, short, XD_PUT_S16)
XD_V2(GXPosition, f32, float, xd_putf) XD_V2(GXPosition, u8, unsigned char, xd_put8) XD_V2(GXPosition, s8, signed char, XD_PUT_S8)
XD_V2(GXPosition, u16, unsigned short, xd_put16) XD_V2(GXPosition, s16, short, XD_PUT_S16)
XD_VX(GXPosition)

XD_V3(GXNormal, f32, float, xd_putf) XD_V3(GXNormal, s16, short, XD_PUT_S16) XD_V3(GXNormal, s8, signed char, XD_PUT_S8)
XD_VX(GXNormal)

XD_V4(GXColor, u8, unsigned char, xd_put8) XD_V3(GXColor, u8, unsigned char, xd_put8)
XD_V1(GXColor, u32, unsigned int, xd_put32) XD_V1(GXColor, u16, unsigned short, xd_put16)
XD_VX(GXColor)

XD_V2(GXTexCoord, f32, float, xd_putf) XD_V2(GXTexCoord, s16, short, XD_PUT_S16) XD_V2(GXTexCoord, u16, unsigned short, xd_put16)
XD_V2(GXTexCoord, s8, signed char, XD_PUT_S8) XD_V2(GXTexCoord, u8, unsigned char, xd_put8)
XD_V1(GXTexCoord, f32, float, xd_putf) XD_V1(GXTexCoord, s16, short, XD_PUT_S16) XD_V1(GXTexCoord, u16, unsigned short, xd_put16)
XD_V1(GXTexCoord, s8, signed char, XD_PUT_S8) XD_V1(GXTexCoord, u8, unsigned char, xd_put8)
XD_VX(GXTexCoord)

XD_V1(GXMatrixIndex, u8, unsigned char, xd_put8)

#undef XD_V1
#undef XD_V2
#undef XD_V3
#undef XD_V4
#undef XD_VX
#undef XD_PUT_S8
#undef XD_PUT_S16
#undef XD_PUT_S32
#ifdef __cplusplus
}
#endif
#ifdef XD_VERTEX_CALLS_DEFAULT
#undef XD_VERTEX_CALL
#undef XD_VERTEX_CALLS_DEFAULT
#endif
