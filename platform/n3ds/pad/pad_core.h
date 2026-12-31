/* Turning 3DS buttons into GameCube controller values. No state. */
#ifndef XD_PAD_CORE_H
#define XD_PAD_CORE_H
#include <dolphin/pad.h>
#include <xd_host.h>

typedef struct xd_pad_map {
    u16 key[14];         /* PAD_* bit for each XD_KEY_*, in that order */
    s16 stick_full;      /* circle pad reading taken as fully tilted */
    s16 stick_noise;     /* readings up to this are the centre */
    s16 cstick_full;
    s16 cstick_noise;
    u8 stick_max;        /* GameCube value at full tilt */
    u8 cstick_max;
    u8 trigger_click;    /* analog value from which a trigger counts as pressed */
} xd_pad_map;

extern const xd_pad_map xd_pad_default_map;
void xd_pad_convert(const xd_pad_map* map, const xd_buttons* in, PADStatus* out);
/* An analog trigger (0..255) to the two things the game can see. The 3DS's own
 * shoulder buttons only give 0 or 255; a caller with a real analog source can
 * use the same rule. */
void xd_pad_trigger(u8 analog, u8 click_at, u16 button, u8* value, u16* buttons);
#endif
