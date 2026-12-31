// Whole-material GameCube state, as it stands when a draw is issued.
//
// This is the input of the material planner (mat_plan.h). It is plain data with
// the numeric values the GX API uses, so it can be filled from any GX front end.
// The numbers are hardware facts, spelled here in our own names.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { MAT_GX_MAX_STAGES = 16, MAT_GX_MAX_TEX = 8 };

// Colour argument of a TEV stage.
enum MatGxCC {
  MGX_CC_CPREV, MGX_CC_APREV, MGX_CC_C0, MGX_CC_A0, MGX_CC_C1, MGX_CC_A1,
  MGX_CC_C2, MGX_CC_A2, MGX_CC_TEXC, MGX_CC_TEXA, MGX_CC_RASC, MGX_CC_RASA,
  MGX_CC_ONE, MGX_CC_HALF, MGX_CC_KONST, MGX_CC_ZERO
};
// Alpha argument of a TEV stage.
enum MatGxCA {
  MGX_CA_APREV, MGX_CA_A0, MGX_CA_A1, MGX_CA_A2, MGX_CA_TEXA, MGX_CA_RASA,
  MGX_CA_KONST, MGX_CA_ZERO
};
// Stage operators. 8..15 are the comparisons: even = greater, odd = equal.
enum MatGxOp {
  MGX_OP_ADD = 0, MGX_OP_SUB = 1,
  MGX_OP_R8_GT = 8, MGX_OP_R8_EQ, MGX_OP_GR16_GT, MGX_OP_GR16_EQ,
  MGX_OP_BGR24_GT, MGX_OP_BGR24_EQ, MGX_OP_COMP8_GT, MGX_OP_COMP8_EQ
};
enum MatGxBias { MGX_BIAS_0, MGX_BIAS_ADDHALF, MGX_BIAS_SUBHALF };
enum MatGxScale { MGX_SCALE_1, MGX_SCALE_2, MGX_SCALE_4, MGX_SCALE_HALF };
// Raster channel feeding a stage.
enum MatGxChan { MGX_CHAN_COLOR0A0 = 4, MGX_CHAN_COLOR1A1 = 5, MGX_CHAN_NONE = 0xFF };

typedef struct MatGxHalf {      // the colour half or the alpha half of a stage
  uint8_t op, bias, scale, clamp, out; // out: 0 = PREV, 1..3 = REG0..REG2
  uint8_t in[4];                       // a, b, c, d
} MatGxHalf;

typedef struct MatGxStage {
  uint8_t coord, map, chan;     // 0xFF = none
  uint8_t ras_swap, tex_swap;   // index into swap[]
  uint8_t kcsel, kasel;         // GX konst selector values
  MatGxHalf c, a;
} MatGxStage;

typedef struct MatGxState {
  uint8_t num_stages;
  MatGxStage stage[MAT_GX_MAX_STAGES];
  uint8_t swap[4][4];           // swap tables: source channel for r,g,b,a
  uint8_t kcolor[4][4];         // K0..K3, rgba
  int16_t reg[4][4];            // initial PREV, REG0..REG2, rgba (signed 11 bit)
} MatGxState;

#ifdef __cplusplus
}
#endif
