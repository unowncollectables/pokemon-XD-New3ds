/* Drop-in versions of game math that is both hot and fused. */
#ifndef XD_KERNELS_H
#define XD_KERNELS_H
#ifdef __cplusplus
extern "C" {
#endif

/* dst = base + src * w for a 3x4 matrix, each cell with the console's single rounding.
 * Same results as the game's HSD_MtxScaledAdd(src, base, dst, w), which adds one bone's
 * share while blending a skin. dst may be the same matrix as src or base (the game passes
 * dst == base); partial overlap is not supported. */
void xd_mtx_scaled_add(const float src[3][4], const float base[3][4], float dst[3][4], float w);

#ifdef __cplusplus
}
#endif
#endif
