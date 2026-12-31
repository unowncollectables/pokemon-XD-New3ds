// What goes into the 3DS's depth buffer. One rule for the whole port:
//
//   * Near is about 0 and far is 1, as on the GameCube. The buffer is cleared
//     to 1 and the game's compare functions are used as they are.
//   * A perspective scene stores distance / far distance, through the
//     PICA200's w-buffer. Its fog table has 128 even steps over the stored
//     value, so this spreads them evenly over the distance; with an ordinary
//     depth buffer nearly all of them lie right in front of the camera.
//   * An orthographic draw stores the GameCube's own depth when it has the
//     buffer to itself. Over a perspective scene its depths are moved to the
//     scene's scale, so that the two still compare the way they did.
//
// Geometry makes one DepthMap per draw (DrawBatch::depth), and the fog table is
// built from that same DepthMap. citro3d's own default is the other way round
// (near 1, far 0) and must not be mixed in.
#pragma once

namespace xdgx {

struct DepthMap {
  // The projection: clip z = p4 * z + p5 for view-space z (negative ahead), in
  // -w..0 as on GX; w = -z in perspective, 1 in orthographic.
  float p4 = 0, p5 = 0;
  bool ortho = false;
  // Stored depth: scale * clip z + offset * w with the w-buffer, else
  // scale * clip z / w + offset. As C3D_DepthMap(!wBuffer, scale, offset).
  bool wBuffer = false;
  float scale = 1, offset = 1;
  // With scale 0 and no w-buffer the whole draw has one depth; this is its distance.
  float distance = 0;
};

// GX depth, 0..1, is `vpFar` + `vpRange` * clip z / w; 1 and 1 for the full range
// that the game's code sets. A smaller range is right at its two ends and
// straight in between.
DepthMap depthMap(float p4, float p5, bool ortho, float vpRange = 1, float vpFar = 1);
// Whether p4 and p5 are a perspective the w-buffer can take (near > 0, far beyond it).
bool depthIsPerspective(float p4, float p5);
// An orthographic draw over a scene drawn with the perspective (sceneP4, sceneP5).
// viewLo and viewHi are the lowest and highest view-space z of the draw. A flat
// draw is exact; a sloped one is right at both ends and straight in between.
DepthMap depthMapOver(float sceneP4, float sceneP5, float p4, float p5, float vpRange, float vpFar, float viewLo, float viewHi);
// Where a GX depth lies in such a scene, as the stored value.
float depthInScene(float sceneP4, float sceneP5, float gxDepth);

// Stored depth at a distance ahead of the camera, and back.
float depthAt(const DepthMap& m, float distance);
float distanceAt(const DepthMap& m, float depth);

}  // namespace xdgx
