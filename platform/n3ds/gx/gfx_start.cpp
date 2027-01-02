#include "gfx_start.h"

#include <xd_system.h>

#include "xd_movie_gpu.h"

namespace {

// The first piece of memory for the chip's commands; see cmd_room.h for what comes after it.
constexpr size_t kCommandBytes = 0x80000;
static_assert(kCommandBytes / 4 > xdgeo::CommandRoom::kDraw + xdgeo::CommandRoom::kEnd, "any draw fits an empty list");

std::unique_ptr<xdr::Renderer> s_renderer;

void present(void* picture) { s_renderer->screen.show(picture); }
void black(int on) { s_renderer->screen.black(on != 0); }
void written(const void* p, size_t n) { s_renderer->memoryChanged(p, n); }
void movieWait(const uint8_t* texels) { s_renderer->waitFor(texels); }

}  // namespace

xdr::Renderer* xd_graphics() { return s_renderer.get(); }

extern "C" void xd_graphics_start(void) {
  // The game starts its library once; after a reset the program starts anew.
  if (s_renderer) xd_fatal("The graphics were started twice");
  const XdGraphicsHost host = xd_graphics_host();
  if (!C3D_Init(kCommandBytes)) xd_fatal("Not enough memory for the graphics chip's commands");
  s_renderer = std::make_unique<xdr::Renderer>();
  xdr::RenderConfig config;
  config.betweenFrames = host.betweenFrames;
  if (!s_renderer->init(host.shader, host.shaderBytes, config)) xd_fatal("The graphics did not start: not enough memory, or the wrong shader");
  s_renderer->movie = xd_movie_play;
  xd_movie_use_gpu(s_renderer->front, s_renderer->gpu);
  xd_movie_wait = movieWait;
  xd_gp_set_reader(s_renderer.get());
  xd_video_present = present;
  xd_video_black = black;
  xd_memory_written = written;
  xd_chip_busy = []() -> int { return xdr::Renderer::busy(); };
  xd_chip_asked = [](xd_chip_work* w) {
    static uint32_t drawn;
    auto& most = s_renderer->gpu.commands.most;
    *w = {s_renderer->stats.passes - drawn, (most.words + 255) / 256, most.lists, most.waits};
    drawn = s_renderer->stats.passes;
    most = {0, 0, 0};
  };
}

void xd_graphics_stop() {
  if (!s_renderer) return;
  xd_memory_written = nullptr;
  xd_chip_busy = nullptr;
  xd_chip_asked = nullptr;
  xd_video_present = nullptr;
  xd_video_black = nullptr;
  xd_movie_wait = nullptr;
  xd_gp_set_reader(nullptr);
  xd_movie_stop_gpu();
  s_renderer->exit();
  s_renderer.reset();
  C3D_Fini();
}
