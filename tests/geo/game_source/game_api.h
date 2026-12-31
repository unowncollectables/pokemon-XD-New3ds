// The plain-C door between the test and the game's source: the test includes
// no game header, and game_side.c includes nothing of ours but this.
#pragma once
#include "host.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct GsAttr { int attr, fetch, count, type, frac, stride; const void* array; } GsAttr;

enum { GS_RIGID, GS_SHARED, GS_ENVELOPE, GS_SHAPE_BLEND, GS_SHAPE_ADD };

typedef struct GsModel {
  int kind;
  int cullFront, cullBack;
  int lit, reflective;
  const GsAttr* attrs;           // ends at attr 0xFF
  const unsigned char* list;
  int listBlocks;                // of 32 bytes
  float view[3][4];
  int joints;
  float joint[24][3][4];         // joint 0 is the one being drawn
  float bind[24][3][4];
  int rootSkeleton;              // the drawn joint is the skeleton's root
  int slots;
  int slotLen[12];
  int slotJoint[12][4];
  float slotWeight[12][4];
  // Shapes: every shape has its own index list into one array each.
  int shapes, shapePoints, shapeNormals;
  const GsAttr* shapePos;
  const GsAttr* shapeNrm;
  const unsigned char* shapePosIdx[8];
  const unsigned char* shapeNrmIdx[8];
  float shapeBlend[8];
} GsModel;

void gsSetup(int flushPrims);                 // the register shadow GXInit() would leave
void gsDrawModel(const GsModel* m);           // through the game's HSD_PObjDisp()
void gsDrawSolid(int which);                  // through the SDK's GXDraw.c
void gsProjection(const float m[4][4], int ortho);
void gsPosMtx(const float m[3][4], int row);
void gsTexMtx(const float m[3][4], int row, int type);
void gsTexGen(int coord, int func, int src, int row, int normalize, int post, int count);
void gsViewport(float x, float y, float w, float h);
void gsScissor(int x, int y, int w, int h);
void gsCull(int mode);

// Lets the host record a display list the way GXBeginDisplayList does.
void xdListBegin(void* list, unsigned size);
unsigned xdListEnd(void);
#ifdef __cplusplus
}
#endif
