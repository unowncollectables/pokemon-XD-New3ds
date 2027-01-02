/* A group of two made-up sound effects as the game's sound library loads it: a short tone with
 * the number 100, and a looped one with the number 101 that plays until its key goes up. */
#ifndef MADE_GROUP_H
#define MADE_GROUP_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { SHORT = 5000, LONG = 6997, LONG_LOOP = 1997, HZ_SHORT = 500, HZ_LONG = 400, GROUP = 7 };
enum { TABLE_SIZE = 0x200, SAMPLES_SIZE = 0x4000 };
/* Three tables of TABLE_SIZE bytes, and the samples. */
extern uint8_t *made_project, *made_pool, *made_sdir, *made_samples;
void make_group(void);
#ifdef __cplusplus
}
#endif
#endif
