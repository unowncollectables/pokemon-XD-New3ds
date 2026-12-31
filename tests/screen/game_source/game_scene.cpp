// A small scene drawn with the game's own graphics code: its layers, its 2D shapes, its
// textures, its copies of the screen and its picture loop. Compiled with the headers of
// the checkout, the way the game's files are. Everything drawn is made up here.
#include <dolphin/types.h>
#include <math.h>
#include <string.h>

enum GSgfxLayerID {};
enum GSgfxLayerType {};
enum GSgfxLayerPass {};
struct GSgfxVF;
struct GStexture;
#include <game/gsgfxlayer.h>
#include <game/gsgfxlayerinl.h>
#include "game_scene.h"

struct GSgfxLayer : GSgfxLayerInline {
  void beginSurface(u16);
  void endSurface();
  void FlushState();
  void InvalidateState();
  void setRenderStateAndSelect(GSgfxVF*);
  void textureCopy(GSgfxLayerPass, GStexture*, bool, unsigned char*, bool, bool, bool);
  u16 tokenMark();
};
class GSgfxMatrixStack {
 public:
  void* base;
  struct Entry { u32 flags; f32 m[3][4]; }* top;
};
struct Color { u8 r, g, b, a; };
struct _GSgfxInitParms { u8 halt; u8 pad[3]; u8 flags; u8 pad5; u16 height; s32 mode; u32 layerWidth, layerHeight; s32 layerFlags; };
void GSgfxInit(_GSgfxInitParms*);
void GSprimSetup2DRender(GSgfxLayer*);
extern "C" {
void* GSmemInit(void*, void*, s32);
s32 GSmemCreateHeap(void*, void*);
s32 GSmemSetCurrentHeap(s32);
void GSmemInitSysdolAllocator(void);
void* GSmemAllocAlign(u32, u16);
void GSscratchInit(s32);
void* OSGetArenaLo(void);
void* OSGetArenaHi(void);
void OSSetArenaLo(void*);
void DCFlushRange(void*, u32);
GSgfxLayer* GSgfxLayerFindByID(s32);
GSgfxVF* GSgfxVFGetPredef(s32);
void GSprimSetBlendMode(s32);
void GSprimDraw2DQuadWH(Color, f32, f32, f32, f32);
void GSprimDraw2DTexQuad(GStexture*, Color, f32, f32, f32, f32);
void GSgfxRender(void);
void GSgfxVideoSetClearColor(Color*);
void GSgfxPerfbarSetRenderMode(s32);
GStexture* GStextureCreate(u16, u16, s32, s32, u8);
void GStextureInit(u32);
void* GStextureLockImage(GStexture*, u8);
u32 GStextureUnlockImage(GStexture*);
bool GSgfxTokenCleared(u16);
void C_MTXPerspective(f32[4][4], f32, f32, f32, f32);
void PSMTXConcat(const f32[3][4], const f32[3][4], f32[3][4]);
void PSMTXRotRad(f32[3][4], char, f32);
void PSMTXTransApply(const f32[3][4], f32[3][4], f32, f32, f32);
void PSMTXMultVec(const f32[3][4], const f32*, f32*);
void PSMTXMultVecSR(const f32[3][4], const f32*, f32*);
void GXClearVtxDesc(void);
void GXSetArray(int, const void*, u8);
void GXSetVtxDesc(int, int);
void GXSetVtxAttrFmt(int, int, int, int, u8);
void GXCallDisplayList(const void*, u32);
}

static GSgfxLayer* layer;
static GStexture *picture, *screen;
static u8 *list, *corners, *colors;
static u32 listBytes;
static u16 lastMark;

static void texels(u8* out) {  // RGBA8: tiles of 4 by 4, alpha and red first, then green and blue
  for (int ty = 0; ty < 32; ty += 4)
    for (int tx = 0; tx < 64; tx += 4)
      for (int half = 0; half < 2; half++)
        for (int i = 0; i < 16; i++) {
          const u32 c = test_texel(tx + i % 4, ty + i / 4);
          *out++ = half ? c >> 16 : c;
          *out++ = half ? c >> 8 : c >> 24;
        }
}

void scene_start(void) {
  void* lo = GSmemInit(OSGetArenaLo(), OSGetArenaHi(), 4);
  GSmemSetCurrentHeap(GSmemCreateHeap(lo, OSGetArenaHi()));
  OSSetArenaLo(OSGetArenaHi());
  GSmemInitSysdolAllocator();
  _GSgfxInitParms p = {};
  p.flags = 2;
  p.height = 480;
  p.layerWidth = p.layerHeight = 0x50000;
  p.layerFlags = 0x10;
  GSgfxInit(&p);
  GSscratchInit(0);
  GSgfxPerfbarSetRenderMode(0);
  layer = GSgfxLayerFindByID(2);
  GStextureInit(16);
  picture = GStextureCreate(64, 32, 0x45, 0, 0);
  texels((u8*)GStextureLockImage(picture, 0));
  GStextureUnlockImage(picture);
  screen = GStextureCreate(0, 0, 0x45, 0, 0);

  // A model the way the game's files hold one: numbers with the high byte first, and a list of commands.
  corners = (u8*)GSmemAllocAlign(8 * 12, 32);
  colors = (u8*)GSmemAllocAlign(32, 32);
  for (int i = 0; i < 8; i++)
    for (int k = 0; k < 3; k++) {
      const f32 v = i >> k & 1 ? 1.0f : -1.0f;
      u32 b;
      memcpy(&b, &v, 4);
      for (int j = 0; j < 4; j++) corners[i * 12 + k * 4 + j] = u8(b >> (24 - 8 * j));
    }
  static const u8 inks[6][4] = {{230, 40, 40, 255}, {40, 200, 60, 255}, {50, 80, 230, 255}, {240, 220, 40, 255}, {40, 210, 220, 255}, {220, 60, 210, 255}};
  memcpy(colors, inks, 24);
  static const u8 faces[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
  list = (u8*)GSmemAllocAlign(64, 32);
  u8* w = list;
  *w++ = 0x81;  // four corners each, vertex format 1
  *w++ = 0;
  *w++ = 24;
  for (int f = 0; f < 6; f++) for (int i = 0; i < 4; i++) { *w++ = faces[f][i]; *w++ = u8(f); }
  while ((w - list) % 32) *w++ = 0;
  listBytes = u32(w - list);
  DCFlushRange(corners, 96);
  DCFlushRange(colors, 32);
  DCFlushRange(list, listBytes);
}

static void rect(const Color& c, f32 x, f32 y, f32 w, f32 h, int blend) {
  GSprimSetBlendMode(blend);
  GSprimDraw2DQuadWH(c, x, y, w, h);
  want_rect(blend ? 1 : 0, x, y, w, h, &c.r, blend);
}

void scene_frame(int f) {
  Color clear = {20, u8(40 + 10 * f), 70, 255};
  GSgfxVideoSetClearColor(&clear);  // for the next picture

  GSprimSetup2DRender(layer);
  // Recorded first, played last: see-through things have a list of their own.
  rect({255, 255, 255, 128}, 60 + 20 * f, 40, 120, 200, 1);
  rect({30, 60, 90, 255}, 40, 60, 200, 80, 2);
  rect({200, 120, 40, 255}, 20, 20, 160, 100, 0);
  rect({40, 160, 90, 255}, 100, 80, 160, 120, 0);
  GSprimSetBlendMode(0);
  GSprimDraw2DTexQuad(picture, {255, 255, 255, 255}, 40, 260, 168, 324);
  want_picture(0, 40, 260, 128, 64, 0);

  // A box in space, turning, in front of another one: from lists and tables in memory.
  f32 proj[4][4], turn[3][4], tilt[3][4];
  C_MTXPerspective(proj, 50.0f, 4.0f / 3, 1.0f, 100.0f);
  layer->hw.projType = 0;
  const f32 six[6] = {proj[0][0], proj[0][2], proj[1][1], proj[1][2], proj[2][2], proj[2][3]};
  memcpy(layer->hw.proj, six, sizeof six);
  layer->projectionDepthRange(1.0f, 100.0f);
  layer->zCompare(true, 3);
  layer->pixelMode(true, false, true);
  layer->cullMode(0);
  for (int k = 0; k < 2; k++) {
    PSMTXRotRad(turn, 'y', 0.35f * f + k);
    PSMTXRotRad(tilt, 'x', 0.5f);
    PSMTXConcat(tilt, turn, turn);
    PSMTXTransApply(turn, turn, 1.6f + 0.7f * k, -0.4f, k ? -9.0f : -7.0f);
    GSgfxMatrixStack::Entry* top = layer->matrixStack->top;
    memcpy(top->m, turn, 48);
    top->flags |= 1;
    layer->setRenderStateAndSelect(GSgfxVFGetPredef(0));
    layer->FlushState();
    GXClearVtxDesc();
    GXSetVtxDesc(9, 2);
    GXSetVtxDesc(11, 2);
    GXSetVtxAttrFmt(1, 9, 1, 4, 0);
    GXSetVtxAttrFmt(1, 11, 1, 5, 0);
    GXSetArray(9, corners, 12);
    GXSetArray(11, colors, 4);
    GXCallDisplayList(list, listBytes);
    layer->InvalidateState();
    static const f32 sides[6][3][3] = {
        {{-1, -1, -1}, {2, 0, 0}, {0, 2, 0}}, {{-1, -1, 1}, {2, 0, 0}, {0, 2, 0}}, {{-1, -1, -1}, {2, 0, 0}, {0, 0, 2}},
        {{-1, 1, -1}, {2, 0, 0}, {0, 0, 2}},  {{-1, -1, -1}, {0, 2, 0}, {0, 0, 2}}, {{1, -1, -1}, {0, 2, 0}, {0, 0, 2}}};
    for (int s = 0; s < 6; s++) {
      Quad3 q;
      PSMTXMultVec(turn, sides[s][0], q.corner);
      PSMTXMultVecSR(turn, sides[s][1], q.along);
      PSMTXMultVecSR(turn, sides[s][2], q.down);
      want_quad(0, &q, colors + 4 * s, proj[0][0], proj[1][1]);
    }
  }

  // The screen so far, small, in a corner of itself.
  layer->textureCopy((GSgfxLayerPass)1, screen, false, 0, false, false, false);
  want_copy(1);
  GSprimSetup2DRender(layer);
  layer->SetRenderPass(1);
  GSprimDraw2DTexQuad(screen, {255, 255, 255, 255}, 400, 320, 640, 480);
  want_picture(1, 400, 320, 240, 160, 1);
  rect({255, 0, 0, 100}, 380, 300, 100, 60, 1);

  lastMark = layer->tokenMark();
  GSgfxRender();
}

unsigned short scene_mark(void) { return lastMark; }
int scene_mark_passed(unsigned short m) { return GSgfxTokenCleared(m); }
void scene_bar(int on) { GSgfxPerfbarSetRenderMode(on); }
