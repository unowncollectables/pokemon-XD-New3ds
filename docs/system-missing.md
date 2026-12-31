# What the game still needs to link

Counted by linking all 517 game files with this layer, matrix and GX headers from Aurora (the test `system_game_source` writes the list to `build/host/system-game/other_parts.txt`). 281 names belong to other parts. Another 38 come with devkitARM's C and C++ libraries.

| Part | Names | |
|---|---|---|
| Graphics | 179 | 177 `GX...` and `PortGX_ReadCPUFifoWriteReg`, `PortGX_SetArrayLE` |
| Matrix and vector math | 59 | `PSMTX...`, `C_MTX...`, `PSVEC...`, quaternions |
| Sound | 40 + 1 | 40 `snd...` and `AIInit`. All are there once the game's sound library is built with `audio/xd_musyx.c`; this test leaves them out. |
| Movies | 1 | `THPAudioDecode` |
| Exact math | 1 | `__frsqrte`. In `compat/xd_frsqrte.c`; the test leaves it out. |

Written here, but only to stop with their name when reached:

- `THPInit`, `THPVideoDecode`: the movie decoder. The first movie stops the game.
- `PERFStartFrame`, `PERFEndFrame`, `PERFPreDraw`, `PERFPostDraw`, `PERFDumpScreen`, `PERFStartAutoSampling`, `PERFStopAutoSampling`: the developers' performance bar. XD calls them only when the bar is switched on.

Not a missing name, but missing work:

1. **`common_rel` tables.** The game's portable branches expect the data of the disc's `common_rel` module rearranged into native structures. The PC port has about 2,000 lines for this. Without it the game reads its move, item and Pokemon tables wrongly.
2. **Address list from a full build.** `gen_dol_map.py` was run on object files made on a PC: 14 names the game asks for, 8,755 addresses, and all 249 variables and functions that the battle scripts name are covered. C++ methods and overloaded functions are left out, since our compiler spells them differently; a module that points at one stops with the address.
3. **Save-state of the current area.** Needs the script engine running, so it is untested.
