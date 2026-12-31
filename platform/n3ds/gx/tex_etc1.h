// ETC1 blocks (OES_compressed_ETC1_RGB8_texture), written from the published specification.
#pragma once

#include "tex_types.h"

#include <memory>

namespace xd::tex {

enum class EtcEffort : u8 {
    Fast,    // base colors from the averages only: for textures made while the game runs
    Normal,  // the neighbours of the averages too
    Best,    // a wider search, refined: for the offline tool
};

// Makes blocks. Its lists of colors to try are too big for the stacks this can run on, so it keeps them on the heap:
// have one for a whole picture, and one for each thread.
class Etc1Encoder {
public:
    Etc1Encoder();
    ~Etc1Encoder();

    // px: 16 texels row by row, in the order the block is stored (row 0 first). The result is the
    // specification's 64-bit word; the PICA wants it stored little-endian. Alpha is ignored unless skipTransparent,
    // which leaves texels of alpha 0 out of the error.
    u64 encode(const Rgba px[16], EtcEffort effort, bool skipTransparent = false);

private:
    struct Lists;
    std::unique_ptr<Lists> lists;
};
void etc1Decode(u64 block, Rgba out[16]);  // alpha 255

}  // namespace xd::tex
