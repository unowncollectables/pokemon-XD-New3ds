#include "game/pxdvs/app/floor/floorFieldCamera.cpp"
#include "room.h"

static f32* const k_values[] = {&gCameraInitHeight, &gCameraHeight, &gCameraInitDistance, &gCameraDistance, &gCameraInitRotY,
                                &gCameraRotY, &gCameraInitFOV, &gCameraFOV, &gPowValue, &g_BlendingTime, &g_BlendingMaxTime};
extern "C" {
void* floorDataBiosGetCurrentPtr() { static u32 some[64]; return some; }
FieldCameraHeader* floorDataBiosGetFieldCameraListPtr(void*) {
    static u32 none; /* tables of the disc are high byte first on both sides */
    static u8 header[8];
    for (int i = 0; i < 8; i++) header[i] = (u8)((u32)&none >> (24 - 8 * (i % 4)));
    return (FieldCameraHeader*)header;
}
u8 cameraGetType() { return 1; } /* another kind of camera is on: nothing moves */
void room_camera_fill() {
    gFieldCameraEnabled = probe_rnd() & 1, gCameraVarsInitialised = probe_rnd() & 1, g_Blending = probe_rnd() & 1;
    g_currentIndex = (u16)probe_rnd();
    for (f32* v : k_values) *v = probe_float();
}
void room_camera_list() {
    probe_line("camera", -1), probe_show(gFieldCameraEnabled << 2 | gCameraVarsInitialised << 1 | g_Blending), probe_show(g_currentIndex);
    for (f32* v : k_values) probe_show_float(*v);
}
}
