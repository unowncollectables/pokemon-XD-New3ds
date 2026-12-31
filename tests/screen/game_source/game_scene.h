// Between the two halves of the test: the side with the game's own drawing code,
// and the side that knows what the picture has to be.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
struct Quad3 { float corner[3], along[3], down[3]; };  // in front of the camera, which looks along -z
// What the scene says about each thing it has the game draw. pass 0 is played before pass 1.
void want_rect(int pass, float x, float y, float w, float h, const unsigned char color[4], int blend);
void want_picture(int pass, float x, float y, float w, float h, int screen);  // 1: the copy of the screen
void want_quad(int pass, const struct Quad3* q, const unsigned char color[4], float scaleX, float scaleY);
void want_copy(int pass);
unsigned test_texel(int x, int y);  // 0xRRGGBBAA of the made-up texture, 64 by 32

void scene_start(void);
void scene_frame(int frame);
unsigned short scene_mark(void);         // the game's mark for the last picture
int scene_mark_passed(unsigned short);   // and whether the game thinks it is behind it
void scene_bar(int on);                  // the developers' time bar
void scene_stop(void);
#ifdef __cplusplus
}
#endif
