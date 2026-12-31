/* Big-endian numbers, as the GameCube stores them, read a byte at a time: any address will
 * do, and the machine's own byte order doesn't matter. */
#ifndef XD_BYTES_H
#define XD_BYTES_H
#ifdef __cplusplus
#include <cstdint>
#endif
#include <stdint.h>

static inline uint16_t xd_be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static inline uint32_t xd_be32(const uint8_t *p) { return (uint32_t)xd_be16(p) << 16 | xd_be16(p + 2); }

#ifdef __cplusplus
namespace xd {
inline std::uint16_t be16(const std::uint8_t *p) { return xd_be16(p); }
inline std::uint32_t be32(const std::uint8_t *p) { return xd_be32(p); }
}
#endif
#endif
