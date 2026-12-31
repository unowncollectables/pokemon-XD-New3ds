/* Keeps XD's file on the memory card in the console's byte order while the game
 * reads and writes it in the port's.
 *
 * card.c asks here before each transfer of XD's own file. The game never sees
 * the difference, and the card can go to Dolphin or a GameCube as it is. A slot
 * that is still in the port's order is read as well and becomes a console slot
 * at the next save. */
#ifndef XD_SAVE_CARD_H
#define XD_SAVE_CARD_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct xd_save_card_step {
    uint8_t* data; /* what to move instead of the game's buffer, or NULL: move that */
    uint32_t length, offset;
} xd_save_card_step;

/* Is this XD's save? game: 6 bytes, game and maker; length in bytes. */
int xd_save_card_is_ours(const uint8_t game[4], const uint8_t company[2], const char* name, uint32_t length);

/* Before a write. Returns 0 and a reason if these bytes must not be written. */
int xd_save_card_write(const void* data, uint32_t length, uint32_t offset, xd_save_card_step* step, char why[256]);

/* Before a read, which may have to move more than was asked for; and after it,
 * to fill the game's buffer. xd_save_card_read_done returns 0 and a reason if the
 * save is whole but cannot be converted. Nothing may then be written to it. */
void xd_save_card_read(void* data, uint32_t length, uint32_t offset, xd_save_card_step* step);
int xd_save_card_read_done(void* data, uint32_t length, uint32_t offset, char why[256]);

#ifdef __cplusplus
}
#endif
#endif
