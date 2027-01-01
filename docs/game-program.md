# The 3DS program with the game in it

`pokemon_xd` is one 3DS program made of the port in this repository and the game's own source files from
the player's own checkout of the public decompilation. Nothing of the game is in this repository, and the
program that comes out is for the person who built it alone.

**State:** devkitARM (GCC 16.1.0) built it on Dec 31, 2026, without an error. **It was never started** on
a 3DS or in an emulator. The first start will very likely stop somewhere; it is made to say where.

## Building it

On Windows, with devkitPro's 3DS tools, Python 3.8 or newer, and the checkout outside this folder:

```
tools\build-3ds.ps1 -Decomp C:\path\to\Pokemon-XD-Decomp
```

The program is `build\n3ds\pokemon_xd.3dsx`. No other project is needed: the declarations of the console's graphics
library come from the checkout too. Without `-Decomp` only the two test programs are built, and those need no Python.

## What the build does

1. `tools/game_files.py` reads the list of source files in the checkout's `configure.py` and copies them to the build
   folder. The checkout itself is only read.
2. The four `fix_*.py` tools for the game's files run on the copy: sizes on a 32-bit machine, numbers at odd addresses,
   movies, and drawing.
3. 516 files are compiled with the flags that `tools/game_files.py` knows. The PC tests take the same list and the same
   flags from it. Five files are left out, because the port or the C++ library has their work.
4. The game's graphics library (`tools/fix_gx.py`) and sound library are compiled beside them.
5. `tools/gen_dol_map.py` makes the list that ties addresses in the player's `main.dol` to this build.
6. All of it is linked with the port, libctru and citro3d. `pokemon_xd.map` beside it says what lies where.

Three functions of the game have the same names as functions of the C library or of the port, and get others
through the flags: `__assert`, `__fpclassifyf`, and one file's own two vertex calls.

## What it looks for when it starts

On the SD card, in `/3ds/pokemon-xd/`, one of these, made by the player from their own disc:

- `game/`, the disc as Dolphin's "Extract Entire Disc" writes it (`sys/` and `files/`)
- `game.iso`, `game.gcm` or `game.ciso`, one image file

Only the American version works. It writes `log.txt` and the folder `save/` there.

Without any of them it stops before it touches the graphics. The lower screen then says

```
Pokemon XD had to stop.

/3ds/pokemon-xd/game/sys/boot.bin is missing. The game folder needs the sys and files folders of an extracted disc
```

and START leaves. `log.txt`, and an emulator's log, should have these lines, with the real numbers of memory:

```
start: New 3DS, ... KB ordinary and ... KB linear memory, ... KB linear free
start: odd addresses can be read; the disc is looked for in /3ds/pokemon-xd/game
/3ds/pokemon-xd/game/sys/boot.bin is missing. The game folder needs the sys and files folders of an extracted disc
```

So a start without a disc already shows that the program loads, gets its memory, runs its helper threads and reads odd
addresses. Stopping after the first line means odd addresses; no line at all means it got no memory or no SD card.

## What was checked

| Test | What it does | Result |
|---|---|---|
| `n3ds_program_links` | builds the 3DS half of the root `CMakeLists.txt` with `arm-none-eabi-gcc` | every file compiles; no name is missing but 136 that libctru or citro3d declares, and none is there twice |
| `arm11_tests` | the port's PC tests again as ARM11 code, in qemu-arm | 45 of 45 |
| `arm11_pictures_game_source` | the game's start-up of its graphics, its layers and picture loop as ARM11 code, in qemu-arm, on the simulated 3DS | the same 30 pictures as on a PC, none of the 9 compared has a wrong pixel |

The first needs `LIBCTRU` and `CITRO3D` set to the include folders of those two, the others `g++-arm-linux-gnueabihf` and
`qemu-user`. The PC's tests of the [system layer](system.md), the [tables](tables.md), the [movies](movies.md) and the
[saves](saves.md) run the game's code from the same list of files.

Once, by hand, the program was linked completely, with libctru and citro3d compiled from their public source and empty
stand-ins for a few names that only devkitARM's own files have. It came to 3.3 MB of code, 0.8 MB of data and 1.4 MB of
empty memory. That file could not run: it had no shaders and no 3DS start-up code.

## Not known

- **Memory.** The program asks for 40 MB of ordinary and 64 MB of linear memory. A 3DS gives a `.3dsx` only what the
  program it was started from may use, and an emulator goes by its settings. If that is too little, it stops before its first line.
- **Odd addresses.** qemu lets more of them pass than a 3DS might.
- **Everything after the first picture**: no real room, model, sound or movie has gone through it.
- **Speed.**
