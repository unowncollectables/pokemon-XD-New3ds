// What same_draws.cpp needs besides citro3d: library.cpp has it for the real library, and
// stand_in.cpp for the tests' own.
#pragma once
#include <cstdint>
#include <vector>

void prepare(const char* shader);
// The chip's registers as each draw since the last call found them, one number a draw.
// Empty with the stand-in, which keeps no commands.
std::vector<uint64_t> takeDraws();
// As after a visit to the HOME menu: the library sends everything again. False: it can't here.
bool returnFromHome();
// After C3D_Fini: the real library still knows the last shader, which is gone. A 3DS program
// starts it only once.
void libraryOver();
