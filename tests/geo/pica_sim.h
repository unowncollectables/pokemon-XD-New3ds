// A small model of the PICA200's vertex side for the tests: reads geo.v.pica as
// text, checks it against the hardware's limits, fetches vertices the way the
// attribute registers describe them and runs the shader on each.
//
// It is our own reading of the hardware, not picasso and not a console. It can
// show that our numbers are right under that reading; it can't show that the
// real assembler takes the file or that the real chip agrees.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include <citro3d.h>

namespace sim {

struct Out { float pos[4], clr[4], tc0[4], tc0w[4], tc1[4], tc2[4]; };

struct Draw {
  std::vector<Out> v;           // one per index
  std::vector<u16> idx;
  int vx, vy, vw, vh, sx0, sy0, sx1, sy1;
  bool scissorOn;
  GPU_CULLMODE cull;
  bool wBuffer;
  float depthScale, depthOffset;
};

extern std::vector<Draw> draws;   // everything drawn since clear()
extern bool roundTo24;            // keep numbers at the PICA200's 24-bit precision
extern int instructions;          // of the shader, as counted by the parser
extern int maxExecuted;           // most instructions one vertex took
extern long linearBytes;          // linearAlloc minus linearFree
extern std::vector<std::string> problems;  // broken hardware rules

// What the depth buffer gets at a point with the given clip z / w and w.
double storedDepth(const Draw& d, double zOverW, double w);
bool loadShader(const char* path);
void resetLinearLimit(long limit);
void problem(const std::string& what);
void setLoop(int location, int timesLessOne, int first, int step);

// For tests of whole pictures. With a heap set, linearAlloc hands out that memory,
// and the chip has its own idea of what is in it: only what was flushed.
void useHeap(void* at, size_t bytes);
const void* asSeenByChip(const void* p, size_t bytes);   // null, and a problem, if it isn't there
u8* writtenByChip(void* p, size_t bytes);
void flushAll();
// If set, a draw isn't run at once but handed over, with everything it needs from the
// registers. The memory it names is read when it runs, as on the chip.
extern std::function<void(std::function<Draw()>)> later;

}  // namespace sim
