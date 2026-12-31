#include "game/pxdvs/GSAPI/GScolsys/GScolsys2.cpp"
#include "room.h"

extern "C" {
void GSgfxVFInit(GSgfxVF*) {}
void GSgfxVFCreate(GSgfxVF*) {}
void GSgfxVFSetElement(GSgfxVF*, s32, s32, s32, s32) {}
void room_colsys_fill() { for (auto& o : GScolsys2.floors[0].objs) o.flags = (u16)probe_rnd(); }
void room_colsys_list() {
    for (int i = 0; i < 64; i++) probe_line("walls", i), probe_show(GScolsys2.floors[0].objs[i].flags);
}
}
