// What n3ds/main.cpp needs of the 3DS beyond the simulated one, to run on a PC.
#pragma once
#include <string>

#include "../chip.h"

inline const uint8_t graphics_shbin[4] = {};
inline const uint32_t graphics_shbin_size = 4;
enum { KEY_START = 8 };
inline uint64_t osGetTime() { static uint64_t t; return ++t; }
inline void gfxInitDefault() {}
inline void gfxExit() {}
inline void consoleInit(gfxScreen_t, void*) {}
inline void hidScanInput() {}
inline u32 hidKeysDown() { return KEY_START; }
inline bool aptMainLoop() { return true; }
inline void gspWaitForVBlank() { chip::finish(); }
inline std::string debugLog;
inline void svcOutputDebugString(const char* t, s32 n) { debugLog.append(t, size_t(n)); debugLog += "\n"; }
// The simulated chip writes to memory of its own; this is where the processor gets to see it.
inline void GSPGPU_InvalidateDataCache(const void* p, u32 n) { memcpy(const_cast<void*>(p), sim::asSeenByChip(p, n), n); }
