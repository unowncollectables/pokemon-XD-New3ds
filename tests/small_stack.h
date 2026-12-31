// Runs a function on a stack as small as the 3DS gives it. What lies below that
// stack can't be touched, so a function that needs more stops the test at once.
//
// Only ARM code uses as much stack here as on the 3DS (tests/arm/run_tests.py runs it).
// A PC's code takes more, and more still with memory checks in it, so there the stack is
// eight times as big and only gross mistakes show.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <sys/mman.h>
#include <type_traits>

extern "C" void xd_ctx_call(void* top, void (*work)());

namespace small_stack {

#ifdef __arm__
constexpr size_t TIMES = 1;
#else
constexpr size_t TIMES = 8;
#endif
constexpr size_t PROGRAM = 0x8000;  // what libctru gives a program that asks for nothing

struct Use { size_t used, size; };

// Tells how much of it was used. `bytes` is meant for ARM code.
template <class Work> Use run(size_t bytes, Work&& work) {
  using W = std::remove_reference_t<Work>;
  constexpr size_t PAGE = 0x10000;
  constexpr uint32_t FILL = 0x5AFE57ACu;
  const size_t size = (bytes * TIMES + PAGE - 1) / PAGE * PAGE, given = bytes * TIMES;
  auto* const at = static_cast<uint8_t*>(mmap(nullptr, PAGE + size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  if (at == MAP_FAILED || mprotect(at + PAGE, size, PROT_READ | PROT_WRITE)) std::abort();
  // The stack ends where the memory begins, so its top is not at the memory's end.
  auto* const words = reinterpret_cast<uint32_t*>(at + PAGE);
  for (size_t i = 0; i < given / 4; i++) words[i] = FILL;
  static W* s_work;
  s_work = &work;
  xd_ctx_call(at + PAGE + given, [] { (*s_work)(); });
  size_t untouched = 0;
  while (untouched < given / 4 && words[untouched] == FILL) untouched++;
  munmap(at, PAGE + size);
  return {given - untouched * 4, given};
}

}  // namespace small_stack
