#include "command_list.h"

#include <cstring>

#include "pica_sim.h"

// A test without frames has all the memory it wants.
static u32 s_endless[0x10000];
u32* gpuCmdBuf = s_endless;
u32 gpuCmdBufSize = 0x10000, gpuCmdBufOffset;

namespace sim {

u32 drawWords, programWords;

namespace {
u32 touched;
bool vecs[96], integers[4], fixedOnes[12], fog, units[3], used;

// One command with n values: a header, and filled up to an even number of words.
u32 command(u32 n) {
  u32 sum = 0;
  for (; n > 256; n -= 256) sum += 258;
  return sum + ((n + 2) & ~1u);
}
void add(u32 words) {
  if (gpuCmdBufOffset + words > gpuCmdBufSize) { problem("the command list is full: libctru stops the program here"); gpuCmdBufOffset = 0; }
  gpuCmdBufOffset += words;
}
}  // namespace

void touch(u32 groups) { touched |= groups; }
void touchVec(int first, int n) { for (int i = 0; i < n; i++) vecs[first + i] = true; }
void touchInteger(int i) { integers[i] = true; }
void touchFixed(int i) { fixedOnes[i] = true; }
void listFog(bool on) { fog = on; touch(kStageBuffer); }
void listTexture(int unit, bool on) { units[unit] = on; touch(kTexture << unit); }

void listPower() {
  touched = kEffect | kTexture * 7 | kStages * 0x3F | kStageBuffer;
  memset(vecs, 0, sizeof vecs); memset(integers, 0, sizeof integers); memset(fixedOnes, 0, sizeof fixedOnes); memset(units, 0, sizeof units);
  fog = used = false;
}

void listDraw() {
  u32 n = 0;
  const auto group = [&](u32 g, u32 words) { if (touched & g) { n += words; touched &= ~g; } };
  if ((touched & kTarget) && used) n += 2 * command(1);
  group(kTarget, 5 * command(1) + command(3) + command(4));
  group(kViewport, command(4) + command(1));
  group(kScissor, command(3));
  group(kProgram, programWords + 15 * command(1) + command(8));
  group(kAttributes, 2 * command(2) + 2 * command(1));
  group(kBuffers, command(1) + command(36));
  group(kEffect, command(2) + command(4) + 12 * command(1));
  if (touched & kTexture * 7) {
    for (int u = 0; u < 3; u++) if (touched & kTexture << u && units[u]) n += command(5) + command(1);
    n += 3 * command(1);
    touched &= ~u32(kTexture * 7);
  }
  group(kStageBuffer, 3 * command(1));
  if (fog) group(kFogTable, command(1) + command(128));
  for (int i = 0; i < 6; i++) group(u32(kStages) << i, command(5));
  for (bool& b : fixedOnes) { if (b) n += command(1) + command(3); b = false; }
  for (int i = 0; i < 96;) {
    if (!vecs[i]) { i++; continue; }
    int end = i;
    while (end < 96 && vecs[end]) vecs[end++] = false;
    n += command(1) + command(u32(end - i) * 4);
    i = end;
  }
  for (bool& b : integers) { if (b) n += command(1); b = false; }
  group(kSwitches, command(1));
  n += 15 * command(1);
  drawWords = n;
  used = true;
  if (gpuCmdBuf == s_endless) { gpuCmdBufOffset = 0; return; }
  add(n);
}

bool listCut(bool* drawn) {
  if (!gpuCmdBufOffset) return false;
  if (used) add(3 * command(1));
  *drawn = used;
  used = false;
  add(command(1));
  if (gpuCmdBufOffset & 3) add(command(1));
  gpuCmdBuf += gpuCmdBufOffset;
  gpuCmdBufSize -= gpuCmdBufOffset;
  gpuCmdBufOffset = 0;
  return true;
}

}  // namespace sim

// Programs without the chip's other half have no frames; then the list is endless as well.
__attribute__((weak)) bool C3D_FrameBegin(u8) { return true; }
__attribute__((weak)) void C3D_FrameSplit(u8) {}
__attribute__((weak)) void C3D_FrameEnd(u8) {}
