// See drive.h. Our own code: it declares what it calls through the game's
// headers, which are read from the external checkout at build time.
#include <setjmp.h>
#include <signal.h>
#include <sys/time.h>
#include <sysdolphin/baselib/mobj.h>
#include <sysdolphin/baselib/tobj.h>
#include <sysdolphin/baselib/texp.h>
#include <sysdolphin/baselib/tev.h>
#include "drive.h"

// stdio/stdlib would clash with the game headers' own copies
extern void* malloc(__SIZE_TYPE__);
extern void abort(void);

// ---- memory: one arena per material, so nothing leaks between runs
static _Thread_local char* arena;
static _Thread_local size_t arena_used;
enum { ARENA = 1 << 20 };
void* hsdAllocMemPiece(int size) {
  size_t n = ((size_t)size + 15) & ~(size_t)15;
  if (arena_used + n > ARENA) abort();
  void* p = arena + arena_used;
  arena_used += n;
  return p;
}
void hsdFreeMemPiece(void* p, int size) { (void)p; (void)size; }

// ---- the game's assertions end the run instead of the process
static sigjmp_buf stop;
static const char* stop_msg;
static int stop_line;
void __assert(const char* f, u32 line, const char* msg) { (void)f; stop_msg = msg; stop_line = (int)line; siglongjmp(stop, 1); }
void HSD_Panic(const char* f, u32 line, const char* msg) { __assert(f, line, msg); }

// ---- recording GX front end (only what the material path calls)
static DriveOut* rec;
static int in_range(int s) { return s >= 0 && s < MAT_GX_MAX_STAGES; }
void GXSetTevOrder(GXTevStageID s, GXTexCoordID coord, GXTexMapID map, GXChannelID chan) {
  if (!in_range(s)) return;
  rec->gx.stage[s].coord = (uint8_t)coord; rec->gx.stage[s].map = (uint8_t)map; rec->gx.stage[s].chan = (uint8_t)chan;
}
static void half_op(MatGxHalf* h, int op, int bias, int scale, int clamp, int out) {
  h->op = (uint8_t)op; h->bias = (uint8_t)bias; h->scale = (uint8_t)scale; h->clamp = (uint8_t)clamp; h->out = (uint8_t)out;
}
static void half_in(MatGxHalf* h, int a, int b, int c, int d) {
  h->in[0] = (uint8_t)a; h->in[1] = (uint8_t)b; h->in[2] = (uint8_t)c; h->in[3] = (uint8_t)d;
}
void GXSetTevColorOp(GXTevStageID s, GXTevOp op, GXTevBias bias, GXTevScale scale, GXBool clamp, GXTevRegID out) { if (in_range(s)) half_op(&rec->gx.stage[s].c, op, bias, scale, clamp, out); }
void GXSetTevAlphaOp(GXTevStageID s, GXTevOp op, GXTevBias bias, GXTevScale scale, GXBool clamp, GXTevRegID out) { if (in_range(s)) half_op(&rec->gx.stage[s].a, op, bias, scale, clamp, out); }
void GXSetTevColorIn(GXTevStageID s, GXTevColorArg a, GXTevColorArg b, GXTevColorArg c, GXTevColorArg d) { if (in_range(s)) half_in(&rec->gx.stage[s].c, a, b, c, d); }
void GXSetTevAlphaIn(GXTevStageID s, GXTevAlphaArg a, GXTevAlphaArg b, GXTevAlphaArg c, GXTevAlphaArg d) { if (in_range(s)) half_in(&rec->gx.stage[s].a, a, b, c, d); }
void GXSetTevSwapMode(GXTevStageID s, GXTevSwapSel ras, GXTevSwapSel tex) { if (in_range(s)) { rec->gx.stage[s].ras_swap = (uint8_t)ras; rec->gx.stage[s].tex_swap = (uint8_t)tex; } }
void GXSetTevSwapModeTable(GXTevSwapSel t, GXTevColorChan r, GXTevColorChan g, GXTevColorChan b, GXTevColorChan a) {
  uint8_t* w = rec->gx.swap[t & 3];
  w[0] = (uint8_t)r; w[1] = (uint8_t)g; w[2] = (uint8_t)b; w[3] = (uint8_t)a;
}
void GXSetTevKColorSel(GXTevStageID s, GXTevKColorSel k) { if (in_range(s)) rec->gx.stage[s].kcsel = (uint8_t)k; }
void GXSetTevKAlphaSel(GXTevStageID s, GXTevKAlphaSel k) { if (in_range(s)) rec->gx.stage[s].kasel = (uint8_t)k; }
void GXSetTevKColor(GXTevKColorID id, GXColor c) { uint8_t* k = rec->gx.kcolor[id & 3]; k[0] = c.r; k[1] = c.g; k[2] = c.b; k[3] = c.a; }
void GXSetTevColor(GXTevRegID id, GXColor c) { int16_t* k = rec->gx.reg[id & 3]; k[0] = c.r; k[1] = c.g; k[2] = c.b; k[3] = c.a; }
void GXSetNumTevStages(u8 n) { rec->stages_raw = n; rec->gx.num_stages = n > MAT_GX_MAX_STAGES ? MAT_GX_MAX_STAGES : n; }
void GXSetTevOp(GXTevStageID s, GXTevMode m) { (void)s; (void)m; __assert("drive", 0, "GXSetTevOp reached"); }
void GXPixModeSync(void) {}
void HSD_StateInvalidate(int m) { (void)m; }

// size bookkeeping the game's headers do on 64-bit hosts; not needed here
u32 gc_class_size_next(u32 host, u32 gc) { (void)gc; return host; }
u32 gc_size_note(u32 host, u32 gc) { (void)gc; return host; }

// ---- class tables: only the method pointers matter here
void hsdInitClassInfo(HSD_ClassInfo* c, HSD_ClassInfo* p, char* lib, char* type, s32 a, s32 b) { (void)c; (void)p; (void)lib; (void)type; (void)a; (void)b; }
extern HSD_MObjInfo _matGSmatObj;   // the game's own material class
// Its extra data per material: only the places it reads for a colour filter and a
// channel swap. The rest is padding, left at zero.
struct ExtraData { u16 pad0, wants; u32 pad1; void* owner; GXColor filter; u8 swap[4]; void* pad2[12]; };
struct BigMObj { HSD_MObj m; void* user; };

// The game's scheduler has no way out when a formula needs more than the four TEV
// registers: it goes on with register number 255 and writes past a 4-byte table.
// The build adds a bounds trap to that file; it lands here.
static void overrun(int sig) { (void)sig; stop_msg = "more than four TEV registers needed: the game's scheduler writes out of bounds"; stop_line = 0; siglongjmp(stop, 1); }

// It also tries every order of the stages, which grows without bound. A material
// that keeps this machine busy for 100 ms would have stalled the console for
// seconds, so it is counted and left.
static void too_long(int sig) { (void)sig; stop_msg = "the game's scheduler is still trying stage orders after 100 ms"; stop_line = 0; siglongjmp(stop, 1); }
static void watchdog(int ms) { struct itimerval t = {{0, 0}, {0, ms * 1000}}; setitimer(ITIMER_VIRTUAL, &t, NULL); }

void drive_init(void) {
  signal(SIGVTALRM, too_long);
  signal(SIGILL, overrun); signal(SIGTRAP, overrun); signal(SIGSEGV, overrun);
  hsdMObj.parent.head.info_init();
  hsdTObj.parent.head.info_init();
  _matGSmatObj.parent.head.info_init();
  if (!arena) arena = malloc(ARENA);
}

// When no stage order gets by with four registers in all (colour plus alpha), the
// scheduler returns its first stage over and over. Nothing drawn that way could
// have looked right on the console either.
static int gave_up(const HSD_TExpTevDesc* t) {
  const HSD_TevDesc* a = &t->desc;
  const HSD_TevDesc* b = a->next;
  if (!b) return 0;
  for (; b; b = b->next)
    if (a->flags != b->flags || a->coord != b->coord || a->map != b->map || a->color != b->color || memcmp(&a->u, &b->u, sizeof a->u)) return 0;
  return 1;
}

int drive_material(const DriveMat* d, DriveOut* out) {
  static struct BigMObj big;
  static HSD_Material mat;
  static HSD_TObj tex[16];
  static HSD_TObjTev tev[16];
  static struct ExtraData extra;
  memset(out, 0, sizeof *out);
  for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) out->gx.swap[i][j] = (uint8_t)j;
  rec = out;
  arena_used = 0;
  memset(&big, 0, sizeof big);
  memset(&mat, 0, sizeof mat);
  memset(tex, 0, sizeof tex);
  mat.diffuse = (GXColor){ d->diffuse[0], d->diffuse[1], d->diffuse[2], d->diffuse[3] };
  mat.specular = (GXColor){ d->specular[0], d->specular[1], d->specular[2], d->specular[3] };
  mat.alpha = d->alpha;
  big.m.parent.class_info = &_matGSmatObj.parent;
  big.m.rendermode = d->rendermode;
  big.m.mat = &mat;
  if (d->ext) {
    memset(&extra, 0, sizeof extra);
    extra.wants = (u16)d->ext;
    extra.owner = &big;
    extra.filter = (GXColor){ d->modulate[0], d->modulate[1], d->modulate[2], d->modulate[3] };
    memcpy(extra.swap, d->channels, 4);
    big.user = &extra;
  }
  for (int i = 0; i < d->num_tex; i++) {
    const DriveTex* s = &d->tex[i];
    HSD_TObj* t = &tex[i];
    ((HSD_Class*)t)->class_info = &hsdTObj.parent;
    t->flags = s->flags;
    t->blending = s->blending;
    t->next = i + 1 < d->num_tex ? &tex[i + 1] : NULL;
    if (s->has_tev) {
      HSD_TObjTev* v = &tev[i];
      memset(v, 0, sizeof *v);
      v->color_op = s->tev.cop; v->alpha_op = s->tev.aop;
      v->color_bias = s->tev.cbias; v->alpha_bias = s->tev.abias;
      v->color_scale = s->tev.cscale; v->alpha_scale = s->tev.ascale;
      v->color_clamp = s->tev.cclamp; v->alpha_clamp = s->tev.aclamp;
      memcpy(&v->color_a, s->tev.c, 4);
      memcpy(&v->alpha_a, s->tev.a, 4);
      memcpy(&v->konst, s->tev.konst, 4);
      memcpy(&v->tev0, s->tev.tev0, 4);
      memcpy(&v->tev1, s->tev.tev1, 4);
      v->active = (s->tev.on_color ? TOBJ_TEVREG_ACTIVE_COLOR_TEV : 0u) | (s->tev.on_alpha ? TOBJ_TEVREG_ACTIVE_ALPHA_TEV : 0u);
      t->tev = v;
    }
  }
  big.m.tobj = d->num_tex ? &tex[0] : NULL;
  tobj_shadows = NULL;
  tobj_toon = NULL;
  for (int i = 0; i < d->num_shadow; i++) {
    HSD_TObj* t = &tex[12 + i];
    ((HSD_Class*)t)->class_info = &hsdTObj.parent;
    // the fixed description the game gives its shadow maps
    t->flags = TEX_COORD_SHADOW | TEX_LIGHTMAP_SHADOW | TEX_COLORMAP_MODULATE | TEX_ALPHAMAP_PASS;
    t->next = tobj_shadows;
    tobj_shadows = t;
  }

  if (sigsetjmp(stop, 1)) { out->fail = stop_msg; out->fail_line = stop_line; return 0; }
  watchdog(100);
  HSD_MObjCompileTev(&big.m);
  watchdog(0);
  if (big.m.tevdesc && gave_up(big.m.tevdesc)) __assert("drive", 0, "more than four registers in all: the game's scheduler repeats one stage");
  // From here on: the draw-time half (what the game's setup function does for TEV).
  HSD_StateInitTev();
  HSD_TObj* list = big.m.tobj;
  HSD_TObj** tail = &list;
  while (*tail) tail = &(*tail)->next;
  if (d->rendermode & RENDER_SHADOW) *tail = tobj_shadows;
  HSD_TObjAssignResources(list);
  HSD_TExpSetupTev(big.m.tevdesc, big.m.texp);
  out->texp_stages = HSD_StateGetNumTevStages();
  HSD_TObjSetupVolatileTev(list, d->rendermode);
  HSD_StateSetNumTevStages();
  for (HSD_TObj* t = list; t; t = t->next)
    if (t->id != GX_TEXMAP_NULL) {
      out->tex_bound++;
      if ((unsigned)t->id < 16) out->tex_kind[t->id] = (uint8_t)(t->flags & TEX_COORD_MASK);
    }
  return 1;
}
