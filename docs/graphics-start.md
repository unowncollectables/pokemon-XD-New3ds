# Graphics start-up and picture loop

**State:** tested on a simulated 3DS, with made-up scenes, and in the emulator Azahar: `graphics_test`, built with
devkitARM, passes there in software and with OpenGL (Jan 1, 2027). Two faults it had before are written up under
[Stacks](#stacks) and [Addresses for the chip](#addresses-for-the-chip). Nothing here has run on a 3DS.

This part starts the 3DS's graphics when the game asks for them, plays the drawing commands the game has recorded,
joins geometry, textures and materials into real draws, makes the game's copies of the screen, tells the
game when the chip has finished, and shows the picture.

## The way of a picture

```
the game's code            GX functions of its own library (tools/fix_gx.py)
   |                          |
   v                          v
bytes in the game's rings  <- xd_pipe.h
   |  the game starts a ring: GXInitFifoPtrs, GXEnableBreakPt, GXSetGPFifo
   v
gx_fifo.cpp                plays it up to the break point, from the system layer's interrupts
   v
CommandReader -> GeometryFrontEnd -> Renderer (render.cpp) -> GeoCitro3d, Screen -> citro3d
                                        |
                     MatRegs, mat_plan, TextureCache, mat_light, mat_fog
```

The game runs its library in a mode where every layer records into a ring of its own. At the end of a
picture it plays the rings one after another, each started from the break point of the one before, then
a last one with the copy for the television. All of that stays the game's own code.

- **Marks.** `tokenMark` puts a number into the commands. It comes back to the game when the number is read,
  since from then on the port has its own copy of everything the draws before it need.
- **The end of a picture** is real: the break point behind the television copy, and `GXSetDrawDone`, wait
  until the 3DS's chip has moved the finished picture. Only then does the game reuse a movie's
  memory or show the picture.
- **Showing.** The game's video code hands a picture over at a refresh; `gfx_start.cpp` connects that to
  `Screen::show`. HOME and sleep are looked after once per picture, between two frames.

## Files

In `platform/n3ds/gx/` unless a path is given:

| File | Job | Written from facts in |
|---|---|---|
| `gfx_start.*` | `xd_graphics_start`: called by the game's `GXInit`; connects renderer, video, movies and memory | Decompilation: `GXInit.c`, `GSgfx.cpp`, `video.cpp` |
| `gfx_ctr.cpp` | 3DS only: the shader, HOME, sleep, closing | libctru's headers |
| `xd_pipe.h`, `gx_vertex_calls.c` | The way commands go in, and the vertex calls | Decompilation: how the game uses them |
| `gx_fifo.*` | Rings, break points, marks, draw-done, giving a picture up | Decompilation: `GXFifo.c`, `GXMisc.c`, `gpu.cpp`, `render.cpp`, `token.cpp` |
| `render.*` | The one place where draws are made: material, textures, light, fog, passes | the port's own parts; citro3d's source |
| `cmd_room.*`, `c3d_sent.h` | Room for the chip's commands, and only what has changed goes into them | citro3d's and libctru's source |
| `render_screen.*` | What is drawn into, copies of it, finished pictures | Decompilation: `GXFrameBuf.c`, `layerEffect.cpp`; citro3d's and libctru's source |
| `library/` | What the game's graphics library is compiled with | Decompilation: `src/dolphin/gx` |
| `../include/xd_gx.h`, `xd_vertex_calls.h` | What the game's files are compiled with | Decompilation: which vertex calls there are and how the game uses the pipe |
| `../compat/xd_matrix.c` | The library's matrix, vector and quaternion functions | Textbooks; Decompilation: `src/dolphin/mtx`, for signs and conventions |
| `tools/fix_gx.py` | Changed copies of the graphics library, in the build folder | |
| `tools/fix_drawing.py` | Changes two of the game's files in a copy | |
| `tools/join_shader.cmake` | Puts the lighting into the vertex shader | |

`GXInit` and its relatives come from the player's own checkout. Nothing of them is in this repository.

## Decisions

- **The game's own graphics library is kept.** It only turns calls into commands, and the port reads those.
  Leaving out what talks to the GameCube's chip was less work and less risk than writing 177 functions again. Some of the game's
  code writes commands itself, so the commands have to be understood anyway.
- **Half size.** The picture is 320 by 240 in the middle of the top screen, black on both sides.
  A copy of the screen keeps the pixels there are and is stretched when it is drawn.
- **One shader for everything**, `geo.v.pica` with `mat_light.pica` in it: 132 instructions.
- **Materials are worked out once.** The same registers give the same plan; plans are kept.
- **Materials of several passes** whose result is mixed with what lies behind them are first drawn beside the picture, then
  laid over it. Their fog comes in that last step.
- **Addresses.** The registers of the GameCube's chip keep 21 bits of a texture's address, too few for a 3DS.
  The two fix tools give them the 3 bits beside. One more is put back by `textureAddress`.
- **Commands.** libctru stops the program when the memory for a picture's commands is full, and citro3d doesn't tell in time
  (`C3D_GetCmdBufUsage` only changes when a list is cut). So `cmd_room.cpp` looks before every draw. If the next one
  might not fit, the list is cut and the next one begins in another piece of memory; without memory, or with 24 lists in the
  queue, the chip does what there is first. No draw is left out. And citro3d sends a setting again whenever it was set, changed or not:
  `c3d_sent.h` keeps what the chip already has. In made-up draws that is 184 words a draw in place of 499.
- **Stereo 3D is undecided.** Both eyes get the same picture.

## Not the same as on a GameCube

Each is counted in `Renderer::Stats`, unless it says otherwise.

| What | What happens |
|---|---|
| Heat haze and other bent pictures (indirect textures) | drawn without the bend |
| Copies of the depth buffer into a texture | refused; the texture keeps what it had |
| Textures that hold depths | drawn as they are, wrong |
| A copy when video memory is full of copies needed in the same picture | refused; twelve full-size ones in one picture do that |
| Copies that are repeated or mirrored and not a power of two wide or high | the edge goes on instead |
| Blur and gamma while copying | ignored, not counted |
| Alpha tests that need more than two comparisons on the 3DS | nearest one |
| Sums of several passes that go past white | brighter than on a GameCube where they are mixed or lie in fog. 16 of 960 made-up materials were visibly off for that |
| Light as a texture coordinate | worked out by the processor, right but slower |
| Rounding of the frame buffer to 6 bits a color | not imitated |

Materials that `mat_plan` can't do at all are left out and counted; the 960 made-up ones and the
26 of the game's fixed set-ups had none.

## Tests

| Test | What it does | Result |
|---|---|---|
| `pictures_room` | a made-up room over 6 pictures: lists, light, fog, a mirror, a menu | no pixel more than 8 of 255 off |
| `pictures_special` | copies in several formats and sizes, projected textures, parts of the screen | no pixel more than 4 of 255 off |
| `pictures_lists` | 2700 draws in a picture, 2.4 MB of commands: in one list, in 9 as the program has it, in 24 and more, and without memory for a second one | the same picture each time, no pixel differs; the program as it was stops here |
| `chip_commands` | 3600 made-up draws through the real citro3d and libctru's command writing, compiled from their source: everything sent for each draw, only what changed, one list, many | each draw finds the same registers and vertices every time; the largest draw takes 1474 words, and 1600 are kept free; the tests' stand-in counts the same words |
| `pictures_limits` | no memory, too many copies, broken-off pictures | each left out and counted, and the next picture is right |
| `pictures_materials_0` to `_7` | 960 made-up materials and the 26 fixed set-ups | all right but the 16 above |
| `pictures_frames` | a made-up game with rings, break points, marks, a movie and a menu, on the system layer | 14 pictures, mean below 0.1 of 255 off |
| `pictures_room_program` | the 3DS test program below, on the simulated 3DS | 13 of 13 pictures |
| `pictures_room_unsmoothed` | the same with textures left unsmoothed, as in Azahar's software renderer | 13 of 13 pictures |
| `pictures_game_source` | **the game's own code**: `GSgfxInit`, its layers, 2D shapes, textures, a box from lists and tables, a copy of the screen, `tokenMark`, `GSgfxRender` | 30 pictures; of the 9 compared no pixel is more than 10 of 255 off |
| `math_matrix` | the matrix functions against what they have to do | 4,273,035 checks |
| `math_matrix_game_source` | and against the console library's own C versions | 1,504,820 numbers, all less than 0.0001 off |

The picture a GameCube would make comes from a small software GameCube in `tests/screen/gx_painter.h`; in
`pictures_game_source` it is worked out from the scene's numbers alone. The simulated 3DS in `tests/screen/chip.cpp` starts its
work late, sees only memory that was flushed, and has 6 MB of video memory. Both are our reading of the chips, not the chips.

`pictures_game_source` needs `XD_DECOMP` and a compiler with 32-bit libraries (g++-multilib);
without those libraries it is shown as skipped. It is one program of all 516 game files, the graphics library, and every part of the
port but sound. The very first picture isn't compared: the game leaves out settings it thinks the chip has, and at
that moment, with this scene, it is wrong about the first list. Its stream has no projection there, so a
console wouldn't show those shapes either.

## Stacks

The first build with devkitARM showed that the 3DS test programs ran out of stack in an emulator: a program that asks for nothing gets 32 KB there, and
working out a material alone took more. Now:

- `mat_plan` and the ETC1 encoder keep what is big on the heap, for as long as they work. The longest materials take 15.8 KB of stack
  as ARM code, a texture 2.1 KB. No function of the port takes more than 2 KB (`n3ds_program_links` looks).
- In the game, the renderer runs on the [interrupts' own stack](system.md) of 64 KB and not on a game thread's.
- The test programs ask for 64 KB. `material_program` and `pictures_room_program` run them on 32 KB with nothing readable below it; as ARM
  code they take 5.8 KB and 17.7 KB, with the simulated 3DS on the same stack.

## Addresses for the chip

On Dec 31, 2026 `graphics_test` stopped in Azahar 2127.1.1 (software renderer) at its first picture. The log had an access to
address 0. Two things were found by reading the emulator's source. Both are changed, and since then the test passes there:

- **A target without depth memory.** The textures that copies of the screen go into had none, so the chip was given address 0. Reading and
  writing were off, so nothing should come of it, but 0 is no address. Now they name the frame buffer's depth memory and leave it alone.
- **Textures from two kinds of memory in one draw.** Units 1 and 2 can't be switched off through citro3d, and every unit that is on fetches.
  A copy reads the frame buffer in video memory while the other units still had textures in linear memory. That version of the
  emulator remembers the last kind of memory without a lock between its threads, so looking up both kinds at once can send one of them
  to a wrong place. This is most likely what ended the program. `Screen::leaveUnits` now gives unused units a small texture in the same kind
  of memory as the one in use. A material of the game that really needs both kinds can still meet this. Azahar's own source has had a fix since
  Dec 21, 2026, after 2127.1.1, and the OpenGL renderer doesn't work that way.

The simulated 3DS now refuses a target without depth memory, a unit whose texture is gone, pictures for the screen outside linear memory and
drawing past a target's edge, and it counts draws with both kinds of memory.

## On a 3DS

`tools/build-3ds.ps1` makes `graphics_test.3dsx`. It draws the made-up room through the whole renderer, reads each
picture back, compares it, and prints `GRAPHICS TEST PASS` or `FAIL` with the processor's time for each picture. Every picture is judged, whatever became of the one before. The
emulator's log has a line before each job for the chip, with the addresses as the chip gets them, and for a picture that is off where it is
off and its worst pixel. Azahar's software renderer doesn't smooth textures; the first picture finds that out, and the rest
are then compared with pictures that aren't smoothed either. It doesn't have the
rings and interrupts in it, which come with the game.

The build also makes the libraries `xd_graphics` and, with `XD_DECOMP`, `xd_gx_library`.

## Still missing for the first picture of the game

1. **[The 3DS program with the game in it](game-program.md), past its first screen.** That one shows in Azahar.
2. **The first run with the player's own disc.** No real room, model or movie has gone through this.
3. The functions named in [the list of what is missing](system-missing.md) that stop when reached.

What only a real build can show: that picasso takes the shader, that the stack, heap and video
memory are enough, how fast it is, and whether the 3DS's chip does what the simulated one does.
