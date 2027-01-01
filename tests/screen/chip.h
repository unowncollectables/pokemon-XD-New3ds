// The rest of the simulated 3DS: what becomes of the triangles that
// tests/geo/pica_sim.cpp puts through the shader. Textures and their filters, the
// six colour stages, fog, the tests, blending, targets in video memory, and the way
// of a finished picture to the screen.
//
// Nothing runs while the program records it. A frame's work is done when the
// program waits for the chip (C3D_FrameBegin) or a test lets it (finish()), from
// the memory as it is at that moment and as far as it was flushed. So a picture
// comes out wrong here for the same reasons as on the console: memory reused
// too early, a missing flush, a texture drawn into while it is read.
//
// It is our own reading of the public descriptions of the PICA200, made for these
// tests. It has not been compared with the chip.
#pragma once
#include <functional>
#include <vector>

#include "pica_sim.h"

namespace chip {

struct Pixel { u8 r, g, b, a; };
extern bool blind;   // leave out the draws, to get on faster to a picture that matters
struct Shown { bool set = false; std::vector<Pixel> px; };  // 400 by 240, top left first

void power(size_t videoMemory = 6u << 20);  // everything back to the start
void finish();                              // do what has been handed over
bool idle();
// What the top screen shows now.
Shown screen();
// A target or texture in video memory, row 0 at t = 0.
std::vector<Pixel> texture(const C3D_Tex& t);

extern float listUse;                       // what C3D_GetCmdBufUsage says
extern size_t videoMemoryInUse;
extern bool filters;                        // off: textures unsmoothed, as in Azahar's software renderer
// `mixed`: draws with textures from both kinds of memory at once.
struct Count { long frames, draws, pixels, transfers, presents, splits, mixed; };
extern Count count;
// Called for each draw before its pixels, for looking at what went wrong.
extern std::function<void(const sim::Draw&)> onDraw;

}  // namespace chip
