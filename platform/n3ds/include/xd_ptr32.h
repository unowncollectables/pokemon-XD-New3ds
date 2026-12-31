/* Force-include this in every game file (after nothing, before everything).
 *
 * The decomp keeps some addresses as 32-bit numbers and turns them back into
 * pointers with pc_ptr32(). On the 3DS a program's own pointers are all below
 * 0x40000000, so they never collide with GameCube addresses: a number with the
 * top bit set is a GameCube address, anything else already is a pointer.
 * PORT_PTR32_HOOK is the decomp's own switch for supplying these two. */
#ifndef XD_PTR32_H
#define XD_PTR32_H
#include <dolphin/types.h>
#define PORT_PTR32_HOOK 1
#ifdef __cplusplus
extern "C" {
#endif
void* xd_gc_ptr(uint32_t gc_address);
#ifdef __cplusplus
}
#endif
static inline void* pc_ptr32(u32 v) { return (s32)v >= 0 ? (void*)(uintptr_t)v : xd_gc_ptr(v); }
static inline u32 gc_addr32(const void* p) { return (u32)(uintptr_t)p; }
#endif
