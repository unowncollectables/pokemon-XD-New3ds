// The other side of same_draws.cpp with the tests' own citro3d, which counts words and keeps none.
#include "chip.h"
#include "same_draws.h"

#include <cstdio>
#include <cstdlib>
#include <sys/mman.h>

void prepare(const char* shader) {
  constexpr uintptr_t at = 0x30000000;
  constexpr size_t size = 48u << 20;
  void* p = mmap(reinterpret_cast<void*>(at), size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
  if (p != reinterpret_cast<void*>(at) || !sim::loadShader(shader)) { std::printf("no memory, or no shader\n"); std::exit(1); }
  sim::useHeap(p, size);
  chip::power();
  chip::blind = true;
}
std::vector<uint64_t> takeDraws() {
  for (const auto& p : sim::problems) if (p.find("the program here") != std::string::npos) { std::printf("stopped: %s\n", p.c_str()); std::exit(1); }
  return {};
}
bool returnFromHome() { return false; }
void libraryOver() {}
