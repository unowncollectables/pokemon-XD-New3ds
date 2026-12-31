#include "pad_core.h"
#include <string.h>

/* L and R are the triggers, as XD uses them. SELECT is Z. ZL and ZR repeat L
 * and R, which are easier to hold with a thumb on the C stick. */
const xd_pad_map xd_pad_default_map = {
    {PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_X, PAD_BUTTON_Y, PAD_BUTTON_START, PAD_TRIGGER_Z, PAD_TRIGGER_L,
     PAD_TRIGGER_R, PAD_TRIGGER_L, PAD_TRIGGER_R, PAD_BUTTON_UP, PAD_BUTTON_DOWN, PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT},
    .stick_full = 145, .stick_noise = 12, .cstick_full = 130, .cstick_noise = 12,
    /* XD drops 10 and calls 56 (44 for the C stick) more full tilt, so 66 and
     * 54 are enough; real controllers reach about these. */
    .stick_max = 88, .cstick_max = 76, .trigger_click = 170};

/* Rounded up, so that a scaled tilt never exceeds its maximum. */
static u32 root(u32 v) {
    u32 r = 0;
    for (u32 bit = 1u << 15; bit; bit >>= 1)
        if ((r + bit) * (r + bit) <= v) r += bit;
    return r + (r * r < v);
}

/* Scale the tilt, not each axis, so that directions stay true. */
static void stick(int x, int y, int noise, int full, int max, s8* ox, s8* oy) {
    int len = (int)root((u32)(x * x + y * y));
    if (len <= noise) {
        *ox = *oy = 0;
        return;
    }
    int tilt = len >= full ? max : (len - noise) * max / (full - noise);
    *ox = (s8)(x * tilt / len);
    *oy = (s8)(y * tilt / len);
}

void xd_pad_trigger(u8 analog, u8 click_at, u16 button, u8* value, u16* buttons) {
    *value = analog;
    if (analog >= click_at) *buttons |= button;
}

void xd_pad_convert(const xd_pad_map* map, const xd_buttons* in, PADStatus* out) {
    memset(out, 0, sizeof *out);
    u16 b = 0;
    for (int i = 0; i < 14; i++)
        if (in->held >> i & 1) b |= map->key[i];
    u16 triggers = b & (PAD_TRIGGER_L | PAD_TRIGGER_R);
    b &= (u16)~(PAD_TRIGGER_L | PAD_TRIGGER_R);
    xd_pad_trigger(triggers & PAD_TRIGGER_L ? 255 : 0, map->trigger_click, PAD_TRIGGER_L, &out->triggerLeft, &b);
    xd_pad_trigger(triggers & PAD_TRIGGER_R ? 255 : 0, map->trigger_click, PAD_TRIGGER_R, &out->triggerRight, &b);
    out->button = b;
    stick(in->lx, in->ly, map->stick_noise, map->stick_full, map->stick_max, &out->stickX, &out->stickY);
    stick(in->cx, in->cy, map->cstick_noise, map->cstick_full, map->cstick_max, &out->substickX, &out->substickY);
    out->err = PAD_ERR_NONE;
}
