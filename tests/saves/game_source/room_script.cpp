#include "game/pxdvs/GSAPI/GSScript/tiga.cpp"
#include "room.h"

using namespace GSscript;
enum { VARIABLES = 60 };
static tigaVariant s_variables[VARIABLES];
extern "C" {
void room_script_ready(void* p) { ((Tiga*)p)->gvars = s_variables; }
void room_script_fill(void* p) {
    Tiga* t = (Tiga*)p;
    t->stateId = (s32)probe_rnd(), t->nextHandle = (s32)probe_rnd(), t->unk930 = (s32)probe_rnd(), t->saveFlag = 1;
    for (auto& v : t->timers) v = probe_float();
    for (auto& v : t->userFlags) v = (u8)probe_rnd();
    t->gvarCount = VARIABLES;
    for (int i = 0; i < VARIABLES; i++) {
        if (i % 3 == 0) s_variables[i].setInteger((s32)probe_rnd());
        else if (i % 3 == 1) s_variables[i].setSingle(probe_float());
        else {
            ::GSvec* v = t->objManager.newVector();
            v->x = probe_float(), v->y = probe_float(), v->z = probe_float();
            s_variables[i].setVector(v);
        }
    }
}
void room_script_list(void* p) {
    Tiga* t = (Tiga*)p;
    probe_line("script", -1), probe_show((u32)t->stateId), probe_show((u32)t->nextHandle), probe_show((u32)t->unk930), probe_show(t->saveFlag);
    for (auto& v : t->timers) probe_show_float(v);
    for (auto& v : t->userFlags) probe_show(v);
    probe_line("variables", -1), probe_show((u32)t->gvarCount);
    for (int i = 0; i < t->gvarCount; i++) {
        probe_line("variable", i), probe_show((u32)s_variables[i].type);
        if (s_variables[i].type == 4) {
            ::GSvec* v = (::GSvec*)s_variables[i].value.pointer;
            probe_show_float(v->x), probe_show_float(v->y), probe_show_float(v->z);
        } else {
            probe_show((u32)s_variables[i].value.integer);
        }
    }
}
}
