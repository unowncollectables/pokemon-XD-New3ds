// What mat_citro3d.cpp last set, kept for the tests to look at.
#pragma once
#include <citro3d.h>

struct MockState {
  C3D_TexEnv env[6]; u32 buf_update[2], buf_color;
  bool logic; u32 logic_op, eq[2], factor[4];
  bool atest; u32 afunc; int aref;
  bool ztest; u32 zfunc, mask;
  bool stencil; u32 sfunc, sop[3]; int sref;
  u32 fog_mode, fog_color; C3D_FogLut* fog;
  C3D_Tex* tex[3]; int binds;
  float f[96][4]; int i[4][4];
};
extern MockState mock;
