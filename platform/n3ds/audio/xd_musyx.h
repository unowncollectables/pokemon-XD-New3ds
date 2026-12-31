/* Settings of xd_musyx.c. */
#ifndef XD_MUSYX_H
#define XD_MUSYX_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* 1: the sound chip decodes the music streams itself, on channels of its own. Saves the
 * mixer up to four voices. Off until it has been heard on a real 3DS: start-up of the two
 * sides of a stereo pair and the chip's own decoder have not been checked there. */
extern int xd_musyx_streams_on_chip;

/* The most voices to play at once, 1 to 64 (the default). Above it the voices with the lowest
 * priority are dropped, as the console did when its chip ran out of time. */
void xd_musyx_set_voice_limit(unsigned n);
uint32_t xd_musyx_dropped(void); /* voices dropped so far */

#ifdef __cplusplus
}
#endif
#endif
