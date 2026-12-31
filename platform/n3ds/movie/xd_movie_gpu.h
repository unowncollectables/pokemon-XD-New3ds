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

// `pipe` is where the game's drawing commands go in, `front` reads them, and `gpu`
// is what its draws end in.
void xd_movie_use_gpu(xdgeo::WritePipe& pipe, xdgeo::GeometryFrontEnd& front, xdgeo::GeoCitro3d& gpu);
// Before those go away.
void xd_movie_stop_gpu();
