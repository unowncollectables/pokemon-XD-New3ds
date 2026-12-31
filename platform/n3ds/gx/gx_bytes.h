// Big-endian numbers, as the GameCube stores them, read a byte at a time: any
// address will do, and the machine's own byte order doesn't matter.
#pragma once

#include <cstdint>

namespace xd {

inline std::uint16_t be16(const std::uint8_t* p)
{
    return std::uint16_t(p[0] << 8 | p[1]);
}
inline std::uint32_t be32(const std::uint8_t* p)
{
    return std::uint32_t(be16(p)) << 16 | be16(p + 2);
}

}  // namespace xd
