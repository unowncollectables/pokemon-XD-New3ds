// Draws a movie's finished picture with the port's own geometry, material and
// texture code: the graphics part's side of xd_movie_quad.
//
// Whoever starts the renderer calls xd_movie_use_gpu() once, before the first
// movie. The parts given have to live as long as movies are played.
//
// Run on a PC with stand-ins for the 3DS libraries only; never on a 3DS.
#pragma once
#include "geo_citro3d.h"
#include "geo_frontend.h"
#include "xd_movie_screen.h"

// A picture goes into the game's drawing commands as a note (gx/xd_pipe.h,
// XD_PORT_MOVIE), because the game records its commands and has them played later.
// Whoever reads the commands calls xd_movie_play when the note comes out.
//
// `front` reads the commands, and `gpu` is what the draws end in.
void xd_movie_use_gpu(xdgeo::GeometryFrontEnd& front, xdgeo::GeoCitro3d& gpu);
// Before those go away.
void xd_movie_stop_gpu();

// Draws the picture of this note now. Everything read before it has to be drawn.
// Afterwards nothing of the pixel state, the textures or the lighting is as it was.
// Returns the texels that the 3DS's chip will read, or null if there was nothing to draw.
const void* xd_movie_play(uint32_t number);
// Notes that were overwritten before their turn came. None, if the game behaves as we think.
uint32_t xd_movie_lost();
