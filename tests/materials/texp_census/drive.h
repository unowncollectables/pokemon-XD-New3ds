// Runs the game's own material compiler on a made-up material description and
// returns the GX TEV state it programs. The game source is not part of this
// folder: the build points at a separate checkout (see README).
#pragma once
#include <stdint.h>
#include "mat_gx.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct DriveTev {       // optional per-texture custom combiner
  uint8_t on_color, on_alpha;
  uint8_t cop, aop, cbias, abias, cscale, ascale, cclamp, aclamp;
  uint8_t c[4], a[4];           // file encoding (values >= 0x80 / >= 0x40 are constants)
  uint8_t konst[4], tev0[4], tev1[4];
} DriveTev;

typedef struct DriveTex {
  uint32_t flags;               // mapping | lightmap | colormap | alphamap | bump
  float blending;
  uint8_t has_tev;
  DriveTev tev;
} DriveTex;

enum { DRIVE_MODULATE = 1, DRIVE_SWAP = 2 };  // the game's own material extensions

typedef struct DriveMat {
  uint32_t rendermode;
  uint8_t diffuse[4], specular[4];
  float alpha;
  int num_tex;
  DriveTex tex[12];
  int num_shadow;               // shadow maps active on this receiver
  int ext;                      // DRIVE_*
  uint8_t channels[4];
  uint8_t modulate[4];
} DriveMat;

typedef struct DriveOut {
  MatGxState gx;
  int stages_raw;               // number programmed, even past 16
  int texp_stages;              // from the material compiler alone
  int tex_bound;                // textures that got a slot
  uint8_t tex_kind[16];         // mapping kind per slot (0 uv, 1 reflect, 3 shadow...)
  const char* fail;             // assertion text if the game would have stopped
  int fail_line;
} DriveOut;

void drive_init(void);
int drive_material(const DriveMat* m, DriveOut* out);   // 1 = ok, 0 = asserted
#ifdef __cplusplus
}
#endif
