// Fills in the game's own structures and calls the game's own drawing code.
// The functions below stand in for the parts of the game that are not under
// test here (allocation, joint animation, assembly-only matrix helpers).
#include <dolphin/gx.h>
#include <dolphin/mtx.h>
#include <math.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/list.h>
#include <sysdolphin/baselib/pobj.h>
#include <sysdolphin/baselib/tobj.h>
#include "__gx.h"
#include "game/gcdata.h"
#include "game_api.h"

extern void abort(void);
extern int printf(const char*, ...);

static GXData gxData;
GXData* const __GXData = &gxData;
unsigned int xdPipeWord[2];
float __float_epsilon[1] = {1.1920929e-07f};

// ---- pipe stores that were paired-single assembly

static void floats(const float* m, int from, int n) { for (int i = 0; i < n; i++) xdPut(4, &m[from + i]); }
void xdHost_WriteProjPS(const float* m, float* d) { (void)d; floats(m, 0, 6); }
void xdHost_Copy6Floats(const float* m, float* d) { for (int i = 0; i < 6; i++) d[i] = m[i]; }
void xdHost_WriteMTXPS4x3(const float* m, float* d) { (void)d; floats(m, 0, 12); }
void xdHost_WriteMTXPS3x3from3x4(const float* m, float* d) { (void)d; floats(m, 0, 3); floats(m, 4, 3); floats(m, 8, 3); }
void xdHost_WriteMTXPS3x3(const float* m, float* d) { (void)d; floats(m, 0, 9); }
void xdHost_WriteMTXPS4x2(const float* m, float* d) { (void)d; floats(m, 0, 8); }

// ---- matrix helpers, assembly in the game

void PSMTXCopy(const Mtx s, Mtx d) { for (int i = 0; i < 12; i++) (&d[0][0])[i] = (&s[0][0])[i]; }
void PSMTXConcat(const Mtx a, const Mtx b, Mtx ab) {
  Mtx t;
  for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++)
    t[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + (c == 3 ? a[r][3] : 0.0f);
  PSMTXCopy(t, ab);
}
static int invert(const Mtx s, float o[3][3]) {
  float c[3][3], d;
  for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) {
    const int a = (i + 1) % 3, b = (i + 2) % 3, e = (j + 1) % 3, f = (j + 2) % 3;
    c[i][j] = s[a][e] * s[b][f] - s[a][f] * s[b][e];
  }
  d = s[0][0] * c[0][0] + s[0][1] * c[0][1] + s[0][2] * c[0][2];
  if (d == 0.0f) return 0;
  for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) o[i][j] = c[j][i] / d;
  return 1;
}
u32 PSMTXInverse(const Mtx s, Mtx d) {
  float o[3][3];
  Mtx t;
  if (!invert(s, o)) return 0;
  for (int i = 0; i < 3; i++) {
    for (int j = 0; j < 3; j++) t[i][j] = o[i][j];
    t[i][3] = -(o[i][0] * s[0][3] + o[i][1] * s[1][3] + o[i][2] * s[2][3]);
  }
  PSMTXCopy(t, d);
  return 1;
}
u32 PSMTXInvXpose(const Mtx s, Mtx d) {
  float o[3][3];
  if (!invert(s, o)) return 0;
  for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) d[i][j] = o[j][i]; d[i][3] = 0.0f; }
  return 1;
}

// ---- game services outside this test

static HSD_JObj joints[24];
static HSD_JObj* current;
static int reflective;
HSD_JObj* HSD_JObjGetCurrent(void) { return current; }
HSD_TObj* _HSD_TObjGetCurrentByType(HSD_TObj* from, u32 mapping) {
  static char yes[4];
  return !from && reflective && mapping == TEX_COORD_REFLECTION ? (HSD_TObj*)yes : NULL;
}
void* HSD_Alloc(s32 size) {
  static float room[2][3 * 4096];   // the game asks for the vertex buffer, then the normal buffer
  static int next;
  if ((unsigned)size > sizeof room[0] || next > 1) abort();
  return room[next++];
}
void HSD_StateSetCullMode(GXCullMode mode) { GXSetCullMode(mode); }
u32 gc_size_note(u32 here, u32 console) { return here; }          // the port keeps books of struct sizes
u32 gc_class_size_next(u32 here, u32 console) { return here; }
void hsdInitClassInfo(HSD_ClassInfo* a, HSD_ClassInfo* b, char* c, char* d, s32 e, s32 f) {}
void OSReport(const char* s, ...) { printf("the game says: %s", s); abort(); }
void OSPanic(const char* file, int line, const char* s, ...) { printf("the game stops at %s:%d %s\n", file, line, s); abort(); }
void HSD_Panic(const char* file, u32 line, const char* s) { printf("the game stops at %s:%u %s\n", file, line, s); abort(); }
void __assert(const char* file, u32 line, const char* s) { printf("the game stops at %s:%u %s\n", file, line, s); abort(); }
void GXFlush(void) {}
void DCFlushRange(void* p, u32 n) {}
void GXResetWriteGatherPipe(void) {}
void GXBeginDisplayList(void* list, u32 size) { xdListBegin(list, size); }
u32 GXEndDisplayList(void) { return xdListEnd(); }
s32 GSmemShrink(void* p, s32 n) { return n; }

// ---- doors

void gsSetup(int flushPrims) {
  memset(&gxData, 0, sizeof gxData);
  gxData.lpSize = 0x22u << 24;
  gxData.bpMask = 0x0F0000FFu;
  gxData.suScis0 = 0x20u << 24;
  gxData.suScis1 = 0x21u << 24;
  for (int i = 0; i < 8; i++) {
    gxData.vatA[i] = 1u << 30;
    gxData.vatB[i] = 1u << 31;
    gxData.suTs0[i] = (0x30u + (u32)i * 2) << 24;
    gxData.suTs1[i] = (0x31u + (u32)i * 2) << 24;
  }
  gxData.vNum = (u16)flushPrims;
  gxData.vNumNot = !flushPrims;
  gxData.bpSentNot = 1;
  gxData.zScale = 1.6777216E7f;
  GXSetCurrentMtx(GX_PNMTX0);
  GXSetScissorBoxOffset(0, 0);
}
void gsDrawSolid(int which) {
  switch (which) {
    case 0: GXDrawSphere(10, 12); break;
    case 1: GXDrawSphere1(3); break;
    case 2: GXDrawCylinder(11); break;
    case 3: GXDrawTorus(0.3f, 9, 13); break;
    case 4: GXDrawCube(); break;
    case 5: GXDrawOctahedron(); break;
    case 6: GXDrawIcosahedron(); break;
    case 7: GXDrawDodeca(); break;
  }
}
void gsProjection(const float m[4][4], int ortho) { GXSetProjection((void*)m, ortho ? GX_ORTHOGRAPHIC : GX_PERSPECTIVE); }
void gsPosMtx(const float m[3][4], int row) { GXLoadPosMtxImm((void*)m, (u32)row); GXLoadNrmMtxImm((void*)m, (u32)row); }
void gsTexMtx(const float m[3][4], int row, int type) { GXLoadTexMtxImm((void*)m, (u32)row, (GXTexMtxType)type); }
void gsTexGen(int coord, int func, int src, int row, int normalize, int post, int count) {
  GXSetTexCoordGen2((GXTexCoordID)coord, (GXTexGenType)func, (GXTexGenSrc)src, (u32)row, (GXBool)normalize, (u32)post);
  GXSetNumTexGens((u8)count);
}
void gsViewport(float x, float y, float w, float h) { GXSetViewport(x, y, w, h, 0.0f, 1.0f); }
void gsScissor(int x, int y, int w, int h) { GXSetScissor((u32)x, (u32)y, (u32)w, (u32)h); }
void gsCull(int mode) { GXSetCullMode((GXCullMode)mode); }

static void describe(HSD_VtxDescList* d, const GsAttr* a) {
  GC_SETBE32(d->attr, a->attr);
  GC_SETBE32(d->attr_type, a->fetch);
  GC_SETBE32(d->comp_cnt, a->count);
  GC_SETBE32(d->comp_type, a->type);
  d->frac = (u8)a->frac;
  GC_SETBE16(d->stride, a->stride);
  GC_SETPTR(d->vertex, a->array);
}

void gsDrawModel(const GsModel* m) {
  static int ready;
  static HSD_PObj pobj;
  static HSD_VtxDescList verts[2][16], shapeDesc[2];
  static HSD_Envelope env[12][4];
  static HSD_SList slots[12];
  static HSD_ShapeSet set;
  static gc_ptr32(u8) posIdx[8], nrmIdx[8];
  static f32 blends[8];
  static int turn;
  Mtx pmtx;
  int i, k;
  if (!ready) { hsdPObj.parent.head.info_init(); ready = 1; }
  memset(&pobj, 0, sizeof pobj);
  pobj.parent.class_info = (HSD_ClassInfo*)&hsdPObj;
  // The game skips setup when the same description comes twice, so take turns.
  turn ^= 1;
  pobj.verts = verts[turn];
  for (i = 0;; i++) { describe(&verts[turn][i], &m->attrs[i]); if (m->attrs[i].attr == 0xFF) break; }
  pobj.display = (u8*)m->list;
  pobj.n_display = (u16)m->listBlocks;
  if (m->cullFront) pobj.flags |= POBJ_CULLFRONT;
  if (m->cullBack) pobj.flags |= POBJ_CULLBACK;
  for (i = 0; i < m->joints; i++) {
    memset(&joints[i], 0, sizeof joints[i]);
    memcpy(joints[i].mtx, m->joint[i], sizeof(Mtx));
    joints[i].envelopemtx = (MtxPtr)m->bind[i];
  }
  current = &joints[0];
  if (m->lit) current->flags |= JOBJ_LIGHTING;
  current->flags |= m->rootSkeleton ? JOBJ_SKELETON_ROOT : JOBJ_SKELETON;
  reflective = m->reflective;
  switch (m->kind) {
    case GS_RIGID: break;
    case GS_SHARED: pobj.u.jobj = &joints[1]; break;
    case GS_ENVELOPE:
      pobj.flags |= POBJ_ENVELOPE;
      for (i = 0; i < m->slots; i++) {
        for (k = 0; k < m->slotLen[i]; k++) {
          env[i][k].jobj = &joints[m->slotJoint[i][k]];
          env[i][k].weight = m->slotWeight[i][k];
          env[i][k].next = k + 1 < m->slotLen[i] ? &env[i][k + 1] : NULL;
        }
        slots[i].data = &env[i][0];
        slots[i].next = i + 1 < m->slots ? &slots[i + 1] : NULL;
      }
      pobj.u.envelope_list = &slots[0];
      break;
    default:
      pobj.flags |= POBJ_SHAPEANIM;
      memset(&set, 0, sizeof set);
      set.flags = m->kind == GS_SHAPE_BLEND ? SHAPESET_AVERAGE : SHAPESET_ADDITIVE;
      set.nb_shape = (u16)(m->kind == GS_SHAPE_BLEND ? m->shapes : m->shapes - 1);
      set.nb_vertex_index = m->shapePoints;
      describe(&shapeDesc[0], m->shapePos);
      set.vertex_desc = &shapeDesc[0];
      for (i = 0; i < m->shapes; i++) { GC_SETPTR(posIdx[i], m->shapePosIdx[i]); blends[i] = m->shapeBlend[i]; }
      set.vertex_idx_list = posIdx;
      if (m->shapeNrm) {
        set.nb_normal_index = m->shapeNormals;
        describe(&shapeDesc[1], m->shapeNrm);
        set.normal_desc = &shapeDesc[1];
        for (i = 0; i < m->shapes; i++) GC_SETPTR(nrmIdx[i], m->shapeNrmIdx[i]);
        set.normal_idx_list = nrmIdx;
      }
      if (m->kind == GS_SHAPE_BLEND) set.blend.bl = m->shapeBlend[0]; else set.blend.bp = blends;
      pobj.u.shape_set = &set;
  }
  PSMTXConcat((void*)m->view, joints[0].mtx, pmtx);
  HSD_POBJ_METHOD(&pobj)->disp(&pobj, (void*)m->view, pmtx, 0);
}
