// Finds the textures in files of the player's own copy of the game. Four kinds of thing are understood:
//   FSYS archives, their members packed with LZSS or not
//   GStexture headers, alone or anywhere inside another file (menus, faces, effects)
//   HSD archives (.dat, also inside .pkx), through their pointer table: textures of materials and texture animations
//   lists of misses written by the port itself (tex_miss.h)
// What a file holds beyond these is not found here; the port then converts it as it runs and lists it as a miss.
#pragma once

#include "tex_convert.h"

#include <functional>
#include <string>

namespace xd::texconv {

using namespace xd::tex;

struct FindStats {
    u32 archives = 0, members = 0, damagedMembers = 0, hsdArchives = 0, gstextures = 0, hsdTextures = 0, misses = 0;
    u32 oddMipPointers = 0;  // GStexture headers whose level pointers disagree with the order the GPU reads them in
};

// `where` names file and member. The image points into memory that is gone when the call returns.
using Sink = std::function<void(const GxImage&, const GxSampler&, const std::string& where)>;

void findTextures(const u8* data, std::size_t bytes, const std::string& name, const Sink& sink, FindStats& stats);

// "LZSS" + sizes + tokens, as GSfsys unpacks it. False if the data ends early.
bool unpackLzss(const u8* data, std::size_t bytes, std::vector<u8>& out);

}  // namespace xd::texconv
