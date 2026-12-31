/* glibc marks its math functions noexcept in C++, newlib does not, and two game
 * files declare fabs themselves. Without the mark this PC behaves like newlib. */
#include <features.h>
#pragma push_macro("__THROW")
#undef __THROW
#define __THROW
#include_next <math.h>
#pragma pop_macro("__THROW")
