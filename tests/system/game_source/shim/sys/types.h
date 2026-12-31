/* The decomp has a sys/types.h of its own; the C library's must win. */
#ifndef XD_CHECK_SYS_TYPES_H
#define XD_CHECK_SYS_TYPES_H
#include_next <sys/types.h>
#endif
