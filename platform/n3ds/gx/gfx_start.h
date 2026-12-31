// The start of the graphics: called when the game sets up its graphics library
// (GXInit), before its first drawing command.
#pragma once
#include "render.h"

// What only the program knows. gfx_ctr.cpp has it for the 3DS, a test for itself.
struct XdGraphicsHost {
  const void* shader;        // geo.v.pica with mat_light.pica in it (tools/join_shader.cmake), through picasso
  uint32_t shaderBytes;
  void (*betweenFrames)();   // once per picture, with no frame open
};
XdGraphicsHost xd_graphics_host();

// The one renderer, or null before the start.
xdr::Renderer* xd_graphics();
// Everything back; for tests, and before the program ends.
void xd_graphics_stop();
