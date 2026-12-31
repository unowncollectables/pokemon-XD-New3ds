/* Big-endian numbers, as the GameCube stores them, read and written a byte at a time: any
 * address will do, and the machine's own byte order doesn't matter. */
#ifndef XD_BYTES_H
#define XD_BYTES_H
#ifdef __cplusplus
#include <cstdint>
#endif
#include <stdint.h>

static inline uint16_t xd_be16(const void *from) {
  const uint8_t *p = (const uint8_t *)from;
  return (uint16_t)(p[0] << 8 | p[1]);
}
static inline uint32_t xd_be32(const void *from) {
  return (uint32_t)xd_be16(from) << 16 | xd_be16((const uint8_t *)from + 2);
}
static inline void xd_put16(void *to, uint16_t v) {
  uint8_t *p = (uint8_t *)to;
  p[0] = (uint8_t)(v >> 8);
  p[1] = (uint8_t)v;
}
static inline void xd_put32(void *to, uint32_t v) {
  xd_put16(to, (uint16_t)(v >> 16));
  xd_put16((uint8_t *)to + 2, (uint16_t)v);
}

#ifdef __cplusplus
namespace xd {
inline std::uint16_t be16(const std::uint8_t *p) { return xd_be16(p); }
inline std::uint32_t be32(const std::uint8_t *p) { return xd_be32(p); }
}
#endif
#endif
