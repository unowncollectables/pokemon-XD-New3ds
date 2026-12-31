/* The vertex calls themselves, for the game's files and the graphics library's. */
#define XD_VERTEX_CALL(name, args, body) void name args { body }
#include <xd_vertex_calls.h>

void GXEnd(void) {}
