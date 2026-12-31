// Textures the pack did not have, written to the player's SD card so that the offline tool can add them.
// The file holds pictures from the player's own copy of the game: it stays with the player and is never to be shared.
#pragma once

#include "tex_convert.h"

namespace xd::tex {

constexpr u32 kMissMagic = 0x4D544458;  // "XDTM", once at the start of the file, then the records
constexpr u32 kMissVersion = 1;

struct MissRecord {
    u32 imageBytes, tlutBytes;  // the data that follows this record, each padded to 4
    u16 width, height;
    u8 format, tlutFormat, levels, wraps;  // wraps: s | t << 4
    u8 order, reserved[3];
};
static_assert(sizeof(MissRecord) == 20, "miss file layout");

void appendMissHeader(std::vector<u8>& out);
bool appendMiss(const GxImage& img, const GxSampler& s, std::vector<u8>& out);  // false: not a readable image

// Calls fn(user, image, sampler) for each record; images point into data. Returns the number of records, and stops at
// the first damaged one (a file cut off when the power went is good up to there). -1: not such a file.
s32 readMisses(const u8* data, std::size_t bytes, void (*fn)(void*, const GxImage&, const GxSampler&), void* user);

}  // namespace xd::tex
