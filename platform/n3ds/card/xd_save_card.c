/* See xd_save_card.h. XD moves its file in these pieces only:
 *
 *   0x4000 or 0x6000 at 0           name, banner, icon and their sum
 *   0x2000 at a slot (write)        an empty slot, when the file is made
 *   0x200 at a slot (read)          its first bytes, to find the newer slot
 *   0x28000 at a slot               all of it
 *   0x26000 at a slot, then 0x2000  the same in two steps, in a trade with a
 *                                   Game Boy Advance: the last block makes the
 *                                   save valid once the other side is done
 *
 * One operation runs at a time, so one buffer is enough. */
#include "xd_save_card.h"
#include "xd_save.h"
#include <stdio.h>
#include <string.h>

enum { FIRST = 0x26000, LAST = XD_SAVE_SLOT - FIRST, BLOCK = 0x2000, HEAD = 0x6000 };

static uint8_t s_card[XD_SAVE_SLOT] __attribute__((aligned(32))); /* as it is on the card */
static uint8_t s_game[XD_SAVE_SLOT]; /* as the game has it */
static int s_waiting = -1; /* the slot whose last block is still to come */

int xd_save_card_is_ours(const uint8_t game[4], const uint8_t company[2], const char* name, uint32_t length) {
    return !memcmp(game, "GXXE", 4) && !memcmp(company, "01", 2) && !strncmp(name, "PokemonXD", 32) &&
           length == XD_SAVE_FILE;
}

static int slot_of(uint32_t offset, uint32_t* inside) {
    if (offset < XD_SAVE_SLOT_AT(0)) return -1;
    *inside = (offset - XD_SAVE_SLOT_AT(0)) % XD_SAVE_SLOT;
    return (int)((offset - XD_SAVE_SLOT_AT(0)) / XD_SAVE_SLOT);
}

int xd_save_card_write(const void* data, uint32_t length, uint32_t offset, xd_save_card_step* step, char why[256]) {
    uint32_t at = 0;
    int slot = slot_of(offset, &at), waiting = s_waiting;
    const uint8_t* d = data;
    s_waiting = -1;
    *step = (xd_save_card_step){s_card, length, offset};

    if (offset == 0 && length >= XD_SAVE_ICON && length <= HEAD) {
        memcpy(s_card, d, length);
        if (xd_save_icon(s_card, XD_CONSOLE_ORDER)) return 1;
        snprintf(why, 256, "The sum over the save's name and pictures is wrong.");
        return 0;
    }
    if (slot >= 0 && at == 0 && length == BLOCK && !(d[4] | d[5] | d[6] | d[7])) { /* an empty slot */
        memcpy(s_card, d, length);
        return 1;
    }
    if (slot >= 0 && at == 0 && (length == XD_SAVE_SLOT || length == FIRST)) {
        /* With FIRST, the game's buffer goes on: the last block is ready in it
         * and is written from there next. The sums need all of the slot. */
        xd_save_note note;
        xd_save_result r = xd_save_slot(d, s_card, XD_CONSOLE_ORDER, &note);
        if (r != XD_SAVE_CONVERTED) {
            snprintf(why, 256, "The game made a save that cannot be stored for a GameCube. %s", note.text);
            return 0;
        }
        if (length == FIRST) {
            memcpy(s_game + FIRST, d + FIRST, LAST);
            s_waiting = slot;
        }
        return 1;
    }
    if (slot >= 0 && slot == waiting && at == FIRST && length == LAST && !memcmp(d, s_game + FIRST, LAST)) {
        step->data = s_card + FIRST;
        return 1;
    }
    snprintf(why, 256, "The game wrote 0x%X bytes at 0x%X of its save, which it never does.", (unsigned)length,
             (unsigned)offset);
    return 0;
}

void xd_save_card_read(void* data, uint32_t length, uint32_t offset, xd_save_card_step* step) {
    uint32_t at = 0;
    int slot = slot_of(offset, &at);
    (void)data;
    s_waiting = -1;
    if (slot < 0) *step = (xd_save_card_step){0, length, offset};
    else *step = (xd_save_card_step){s_card, XD_SAVE_SLOT, XD_SAVE_SLOT_AT((uint32_t)slot)};
}

int xd_save_card_read_done(void* data, uint32_t length, uint32_t offset, char why[256]) {
    uint32_t at = 0;
    int slot = slot_of(offset, &at);
    if (slot < 0) {
        /* A wrong sum stays wrong: the game then writes this part again. */
        if (offset == 0 && length >= XD_SAVE_ICON && length <= HEAD) xd_save_icon(data, XD_PORT_ORDER);
        if (offset + length <= HEAD) return 1;
        snprintf(why, 256, "The game read two parts of its save at once, which it never does.");
        return 0;
    }
    xd_save_note note;
    if (at + length > XD_SAVE_SLOT) {
        snprintf(why, 256, "The game read past the end of a save slot.");
        return 0;
    }
    if (xd_save_slot(s_card, s_game, XD_PORT_ORDER, &note) == XD_SAVE_REFUSED) {
        snprintf(why, 256, "Save number %u on the memory card cannot be used by this port yet, and nothing was changed. %s",
                 (unsigned)note.count, note.text);
        return 0;
    }
    memcpy(data, s_game + at, length);
    return 1;
}
