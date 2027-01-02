// How much citro3d writes into the chip's command list, as far as our stand-ins need it: the
// same number of words for the same calls, and the same stop when the memory for them is full.
// Our own reading of what the library sends; tests/commands holds it against the real one.
#pragma once
#include <citro3d.h>

namespace sim {

// Groups of registers that citro3d sends together when one of its setters was called.
enum Group : u32 {
  kTarget = 1, kViewport = 2, kScissor = 4, kProgram = 8, kAttributes = 16, kBuffers = 32, kEffect = 64, kStages = 128,  // and the next 5 bits
  kTexture = 1u << 13,  // and the next 2
  kStageBuffer = 1u << 16, kFogTable = 1u << 17, kLight = 1u << 18, kSwitches = 1u << 19,
};
void listPower();               // everything as after C3D_Init
void touch(u32 groups);
void touchVec(int first, int n);
void touchInteger(int i);
void touchFixed(int i);
void listFog(bool on);
void listTexture(int unit, bool on);
void listDraw();                // the commands of one draw
bool listCut(bool* drawn);      // the end of a list; false: nothing was in it
extern u32 drawWords;           // of the last draw
extern u32 programWords;        // the shader's code and its description, sent once

}  // namespace sim
