/* A tiny made-up disc: the right game code, invented files, an invented
 * main.dol. Nothing in it comes from a real game. */
#ifndef FAKE_DISC_H
#define FAKE_DISC_H
#include <dolphin/types.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { DISC_FOLDER, DISC_ISO, DISC_CISO };
/* Files: gsfsys.toc (100 bytes), dir/one.fsys (70000), dir/sub/Two.bin (32),
 * empty.dat (0), last.bin (5000). Byte i of file n is fake_byte(n, i). */
void fake_disc(int kind);
u8 fake_byte(int file, u32 i);
/* Bring the whole system up on it, with an 8 MB arena. */
void start_system(int kind);
#define FAKE_DATA 0x80004000u  /* 0x100 bytes, byte i = i */
#define FAKE_TEXT 0x80003100u
#define FAKE_BSS 0x80005000u
#ifdef __cplusplus
}
#endif
#endif
