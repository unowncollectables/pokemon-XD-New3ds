/* Between game_probe.cpp and the room_*.cpp files. Each of those includes one
 * of the game's source files, so that it can reach what is private to it. */
#ifndef ROOM_H
#define ROOM_H
#include <dolphin/types.h>
extern "C" {
u32 probe_rnd();
f32 probe_float();
void probe_line(const char* name, int i);
void probe_show(u32 v);
void probe_show_float(f32 v);

void room_floor_start(); /* the game's room manager with the three parts that save something */
void room_floor_load();  /* what it does when a save is continued */
void room_floor_list();
void room_people_fill();
void room_people_list();
void room_camera_fill();
void room_camera_list();
void room_colsys_fill();
void room_colsys_list();
void room_script_fill(void* tiga);
void room_script_ready(void* tiga); /* a place for the script's variables */
void room_script_list(void* tiga);
}
#endif
