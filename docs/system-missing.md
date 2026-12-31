# What the game still needs to link

Counted by linking all 516 game files with this layer, matrix and GX headers from Aurora (the test `system_game_source` writes the list to `build/host/game-files/system-test/other_parts.txt`). 289 names belong to other parts. Another 38 come with devkitARM's C and C++ libraries.

| Part | Names | |
|---|---|---|
| Graphics | 179 | 177 `GX...` and `PortGX_ReadCPUFifoWriteReg`, `PortGX_SetArrayLE`. All are there: in `gx/gx_fifo.cpp`, `gx/gx_vertex_calls.c` and the game's own library after `tools/fix_gx.py` ([start-up](graphics-start.md)); this test leaves them out. |
| Matrix and vector math | 59 | `PSMTX...`, `C_MTX...`, `PSVEC...`, quaternions. All in `compat/xd_matrix.c`; this test leaves them out. |
| Sound | 40 + 1 | 40 `snd...` and `AIInit`. All are there once the game's sound library is built with `audio/xd_musyx.c`; this test leaves them out. |
| Movies | 9 | `THPInit`, the four `THPGX...` of the drawing and four `xd_movie_...` calls. All are in [the movie part](movies.md); this test leaves it out. |
| Exact math | 1 | `__frsqrte`. In `compat/xd_frsqrte.c`; the test leaves it out. |

With every part linked (the test `pictures_game_source`) only the 41 names of the sound library are left, and `fmod` of the C library.

Written here, but only to stop with their name when reached:

- `PERFStartFrame`, `PERFEndFrame`, `PERFPreDraw`, `PERFPostDraw`, `PERFDumpScreen`, `PERFStartAutoSampling`, `PERFStopAutoSampling`: the developers' performance bar. XD calls them only when the bar is switched on.

Not a missing name, but missing work:

1. **Address list from a full build.** `gen_dol_map.py` was run on object files made on a PC: 14 names the game asks for, 8,751 addresses, and all 249 variables and functions that the battle scripts name are covered. C++ methods and overloaded functions are left out, since our compiler spells them differently; a module that points at one stops with the address.
2. **Save-state of the current area.** The game's own code for it writes and reads it right on a PC, see [Saves](saves.md). It has not run together with a real room and its scripts.
