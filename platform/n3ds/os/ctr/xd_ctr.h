/* The 3DS side's own entry points. */
#ifndef XD_CTR_H
#define XD_CTR_H
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Before xd_system_init, after the libctru services are up. folder: where the
 * port keeps its log and reset code, like "/3ds/pokemon-xd". */
void xd_ctr_start(const char* folder);
/* Let the system handle HOME, sleep and closing. The graphics part must call
 * this once per picture, between two frames and never inside one, since the
 * program can be put to sleep here. False: the player closed the program. */
bool xd_ctr_app_poll(void);
#ifdef __cplusplus
}
#endif
#endif
