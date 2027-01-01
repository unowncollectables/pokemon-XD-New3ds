// Runs the 3DS program in main.cpp on a PC, on the simulated 3DS. So this checks the
// program and not the 3DS. With a second word the textures are left unsmoothed, as in
// Azahar's software renderer.
#define XD_ON_PC
#define main room_program
#include "main.cpp"
#undef main
#include "../scenes.h"
#include "../../small_stack.h"

int main(int argc, char** argv) {
  if (argc < 2 || !sim::loadShader(argv[1])) { std::printf("usage: test_room_program graphics.v.pica [unsmoothed]\n"); return 2; }
  scenes::console();
  chip::filters = argc < 3;
  int r = 1;
  const small_stack::Use use = small_stack::run(small_stack::PROGRAM, [&] { r = room_program(); });
  std::printf("%zu of %zu bytes of stack used\n", use.used, use.size);
  if (std::getenv("XD_LOG")) std::printf("%s", debugLog.c_str());
  for (auto& p : sim::problems) std::printf("  hardware rule broken: %s\n", p.c_str());
  if (chip::count.mixed) std::printf("  %ld draws with textures from both kinds of memory\n", chip::count.mixed);
  return r || chip::count.mixed || !sim::problems.empty() || chip::videoMemoryInUse || sim::linearBytes;
}
