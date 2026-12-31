/* For toolchain.cmake: the lock types that libctru's headers expect of the C
 * library. Only a compile check uses this; the sizes are the ones that matter. */
#ifndef XD_CHECK_LOCK_H
#define XD_CHECK_LOCK_H
#include <stdint.h>
typedef int32_t _LOCK_T;
typedef struct { int32_t lock; uint32_t thread_tag, counter; } _LOCK_RECURSIVE_T;
#endif
