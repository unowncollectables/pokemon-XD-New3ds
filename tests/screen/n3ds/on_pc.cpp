// Runs the 3DS program in main.cpp on a PC, on the simulated 3DS. So this checks the
// program and not the 3DS.
#define XD_ON_PC
#define main room_program
#include "main.cpp"
#undef main
#include "../scenes.h"

int main(int argc, char** argv) {
  if (argc < 2 || !sim::loadShader(argv[1])) { std::printf("usage: test_room_program graphics.v.pica\n"); return 2; }
  scenes::console();
  const int r = room_program();
  for (auto& p : sim::problems) std::printf("  hardware rule broken: %s\n", p.c_str());
  return r || !sim::problems.empty() || chip::videoMemoryInUse || sim::linearBytes;
}
