// What the graphics need from the 3DS's own system. NOT RUN YET, like the rest
// of the files that only the 3DS build has.
#include "gfx_start.h"

#include <xd_host.h>

#include "../os/ctr/xd_ctr.h"
#include "graphics_shbin.h"

namespace {

bool s_back;  // from the HOME menu or from sleep

void systemEvent(APT_HookType what, void*) {
  if (what == APTHOOK_ONRESTORE || what == APTHOOK_ONWAKEUP) s_back = true;
}

void betweenFrames() {
  if (!xd_ctr_app_poll()) {
    // The player closed the program.
    C3D_Fini();
    gfxExit();
    xd_host_exit(0, 0);
  }
  if (!s_back) return;
  // Others have used the screen in the meantime.
  s_back = false;
  xd_graphics()->screen.showAgain();
}

}  // namespace

XdGraphicsHost xd_graphics_host() {
  static aptHookCookie hook;
  aptHook(&hook, systemEvent, nullptr);
  return {graphics_shbin, uint32_t(graphics_shbin_size), betweenFrames};
}
