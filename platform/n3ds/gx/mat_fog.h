// GameCube fog as the PICA200's 128-step fog table.
//
// The PICA looks its table up by the value in the depth buffer, so the table is
// built from the DepthMap that the draw itself uses. depth_map.h says what that
// is, and why perspective scenes go through the w-buffer.
#pragma once
#include <stdint.h>

#include "depth_map.h"

namespace xdgx {

enum GxFogType : uint8_t { GF_NONE = 0, GF_LINEAR = 2, GF_EXP = 4, GF_EXP2 = 5, GF_REV_EXP = 6, GF_REV_EXP2 = 7, GF_ORTHO = 8 };
struct GxFog { uint8_t type; float start, end; uint8_t color[4]; };

// Share of the fog colour, 0..1, at a distance ahead of the camera.
float mat_fog_amount(const GxFog& f, float distance);

// The table: entry i covers depth i/128 .. (i+1)/128. Bits 13-23 are the share of
// the fragment's own colour left, bits 0-12 the signed step to the next entry.
void mat_fog_table(const GxFog& f, const DepthMap& m, uint32_t out[128]);
// What the hardware makes of the table at one depth (share of the fragment's colour).
float mat_fog_lookup(const uint32_t table[128], float depth);

// Fog colour register for a pass of a plan (MatFog): multiply passes fade to
// white, add passes to black.
uint32_t mat_fog_color(const GxFog& f, uint8_t pass_fog);

}  // namespace xdgx
