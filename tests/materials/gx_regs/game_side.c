// The small part of the graphics library's start-up that the test needs: its
// shadow registers with their numbers in the top byte.
#include "__gx.h"
static GXData shadow;
GXData* const __GXData = &shadow;
int __GXinBegin;
void regs_start(void) {
  memset(&shadow, 0, sizeof shadow);
  for (u32 i = 0; i < 8; i++) { shadow.tref[i] = (0x28 + i) << 24; shadow.tevKsel[i] = (0xF6 + i) << 24; }
  for (u32 i = 0; i < 16; i++) { shadow.tevc[i] = (0xC0 + 2 * i) << 24; shadow.teva[i] = (0xC1 + 2 * i) << 24; }
  shadow.zmode = 0x40u << 24; shadow.cmode0 = 0x41u << 24; shadow.cmode1 = 0x42u << 24; shadow.peCtrl = 0x43u << 24;
  shadow.iref = 0x27u << 24; shadow.IndTexScale0 = 0x25u << 24; shadow.IndTexScale1 = 0x26u << 24;
}
// Stage counts reach the chip with the next draw; the test asks for that here.
void regs_flush(void) { GX_WRITE_RAS_REG(shadow.genMode); }
