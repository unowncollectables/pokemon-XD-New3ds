#include "game/pxdvs/app/floor/floorManager.cpp"
#include "room.h"

extern "C" {
void peopleMakeAnywaySaveData(void*, s32);
void peopleRestoreAnywaySaveData(void*, s32);
s32 peopleGetAnywaySaveSize();
void floorFieldCameraInit();
void GScolsys2Init();
}

/* people.cpp hands these three on from the module it registers. */
static void people_make(int mode, void* p, u32 n) { if (mode == 3) peopleMakeAnywaySaveData(p, (s32)n); }
static void people_restore(int mode, void* p, u32 n) { if (mode == 3) peopleRestoreAnywaySaveData(p, (s32)n); }
static u32 people_size(int mode) { return mode == 3 ? (u32)peopleGetAnywaySaveSize() : 0; }
static u32 people_id() { return 0x13; }
static const char* people_name() { return "people"; }

extern "C" {
void room_floor_start() {
    static void* people[11];
    GSfloorInit(2, 8, 4, 4);
    people[6] = (void*)people_name, people[7] = (void*)people_make, people[8] = (void*)people_restore;
    people[9] = (void*)people_size, people[10] = (void*)people_id;
    floorRegisterModule(0xA, 0, (FloorModuleInterface*)people);
    floorFieldCameraInit();
    GScolsys2Init();
    _floorManager->m_stacks->getBottomOfStack()->setFloorID(0x123);
    room_script_ready(_floorManager->m_stacks->getBottomOfStack()->getScriptModule());
}
void room_floor_load() {
    _floorManager->execPreFunction(_floorManager->m_stacks->getBottomOfStack(), FLOOR_ENTER_MODE_3);
}
void room_floor_list() {
    /* Compared with the header in the game's memory */
    SaveHeader* h = (SaveHeader*)savedataGetStatus(0, 0x16);
    probe_line("sizes", -1);
    probe_show(h->m_valid), probe_show(h->m_size), probe_show(h->m_unkC), probe_show(h->m_unk10);
    probe_line("largest", -1), probe_show(h->m_total), probe_show(h->m_floorID);
    probe_line("largest so far", -1), probe_show(_floorManager->m_maxSize), probe_show(_floorManager->m_maxID);
    room_script_list(_floorManager->m_stacks->getBottomOfStack()->getScriptModule());
}
void* room_script() { return _floorManager->m_stacks->getBottomOfStack()->getScriptModule(); }

void flooSetFrameRate() {}
void* floorDataBiosGetPtr(u32) { static u32 some[64]; return some; }
u32 floorDataBiosGetGroupID(GSfloor_dd_*) { return 0x5124; }
void underTakerMenuResore() {}
void floorSetFadeScript(u32, u32) {}
void floorExecFadeIn() {}
u8 floorExecScriptIntegerByName(const char*, s32, s32, s32, s32) { return 1; }
void* GSthreadCreate(s32, s32, s32, s32, s32, void*) { return 0; }
void GSthreadSetName(void*, const char*) {}
}
