/* Changes the byte order of an XD save, in both directions.
 *
 * XD's file on a memory card is 0x56000 bytes: 0x6000 of name, banner and icon,
 * then two save slots of 0x28000. The game writes them in turn, so that the
 * older one is still there when a save is cut off. A slot is scrambled and has
 * four sums; both work on 16-bit numbers, so a slot has to be opened, changed
 * inside and closed again.
 *
 * Nothing here allocates, reads files or needs the machine to have one byte
 * order or the other. */
#ifndef XD_SAVE_H
#define XD_SAVE_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define XD_SAVE_FILE 0x56000u
#define XD_SAVE_SLOT 0x28000u
#define XD_SAVE_SLOT_AT(n) (0x6000u + (n) * XD_SAVE_SLOT)
#define XD_SAVE_ICON 0x3A44u /* the part of the first 0x6000 that has a sum */

typedef enum xd_order {
    XD_PORT_ORDER,    /* low byte first, as the port has it in memory */
    XD_CONSOLE_ORDER, /* high byte first, as a GameCube and Dolphin have it */
} xd_order;

typedef enum xd_save_result {
    XD_SAVE_CONVERTED,
    XD_SAVE_COPIED,  /* was in the wanted order already */
    XD_SAVE_EMPTY,   /* the slot was made ready but never saved to; copied */
    XD_SAVE_DAMAGED, /* its sums are wrong. The game must find the same: the
                      * counter and the card's number are converted, the sums
                      * stay wrong. */
    XD_SAVE_REFUSED, /* whole, but with something in it this code doesn't know.
                      * The output is a copy of the input and must not be used. */
} xd_save_result;

typedef struct xd_save_note {
    xd_save_result result;
    int from;         /* xd_order found, or -1 */
    uint32_t count;   /* which save this is; the higher one is the newer */
    uint32_t unknown; /* bytes that no known code uses and are not zero */
    char text[160];   /* for a person: why it was refused, or what is unusual */
} xd_save_note;

/* One slot of XD_SAVE_SLOT bytes. `in` is not changed and must not overlap `out`. */
xd_save_result xd_save_slot(const uint8_t* in, uint8_t* out, xd_order to, xd_save_note* note);

/* The sum over the banner and icon. `file` is the start of the file, at least
 * XD_SAVE_ICON bytes. Returns 0 and changes nothing if the sum is wrong in
 * both orders; the game then writes the pictures again by itself. */
int xd_save_icon(uint8_t* file, xd_order to);

/* A whole file. Returns 1 if every slot could be handled and at least one holds
 * a good save. Otherwise 0, with the reason in one of the notes. */
int xd_save_file(const uint8_t* in, uint8_t* out, xd_order to, xd_save_note notes[2]);

/* For tests and for looking inside: opens a slot in the order it is in, so that
 * the sections can be read. Returns the order, or -1 if the sums are wrong. */
int xd_save_open(const uint8_t* slot, uint8_t* plain);
/* Closes an opened slot again with fresh sums. */
void xd_save_close(uint8_t* plain, xd_order order);

#ifdef __cplusplus
}
#endif
#endif
