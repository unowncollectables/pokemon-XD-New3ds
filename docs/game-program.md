# The 3DS program with the game in it

`pokemon_xd` is one 3DS program made of the port in this repository and the game's own source files from
the player's own checkout of the public decompilation. Nothing of the game is in this repository, and the
program that comes out is for the person who built it alone.

**State:** devkitARM (GCC 16.1.0) builds it. On Jan 1, 2027 it was started in the emulator Azahar, never on a 3DS.
Without a disc it stops with its message, as it should. With the player's own disc it shows the game's first screen, the
health warning, at up to 60 pictures a second, and goes on by itself after a minute. Then it stopped while it loaded the
module with the game's tables, at an instruction it didn't know. [That is fixed](#the-second-stop) and not tried again yet.
On a PC and a made-up disc the same program now runs on until the game wants its first movie.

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
2. The five `fix_*.py` tools for the game's files run on the copy: sizes on a 32-bit machine, numbers at odd addresses,
   movies, drawing, and the lines that the start writes into the log.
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

## How far it got

With a disc, `log.txt` goes on with a line for every step of the game's own start, each written before the step
begins. So the last `start:` line names the one it stopped in. More kinds of line come in between:

```
start: 4.650 s, GSmodelInit
disc: 7.213 s, gsfsys.toc
start: 0.516 s, the first picture is shown
time: 10 s, 598 refreshes, 571 pictures
module: 65.902 s, 88, 6 sections, start code at 0000 of 08A0, 0 zeroed bytes
module: 65.903 s, 88: 69 tables with 1000 rows are ready
problem: Module 88: _prolog has the instruction EC21102A at 0008, which is not handled
stop: 65.903 s, Module 88: _prolog has the instruction EC21102A at 0008, which is not handled
```

`disc:` is a file the game asks for, and whether the disc has it. `time:` comes every 10 seconds for ten minutes, and shows
that the game still makes pictures. `module:` is a module that gets linked, and what it brought. Before the game stops over one,
`problem:` names each thing that is wrong with it, not only the first. `stop:` is the message on the lower screen. The numbers here are only examples. The first picture is an empty one.

The steps in their order: memory, graphics, sound memory, then about 50 parts of the game from `GSthreadInit` to
`GSthreadCreate`. From there its picture loop runs, and beside it the thread that goes through `menuNintendo`: after 2
seconds the first screen, `menuNintendoWarning`, which goes away with a button or after a minute. Then it loads its first two
packages of files and about 30 more parts start. While the second package loads, the console maker's logo fades in within
half a second; it fades out again when the package is there.

Where the game calls a function through a table that was filled at the start, its address is looked at first. A bad one
stops with a message on the lower screen and in the log:

```
The game's function that gives out memory is not a function: its address is FFFFFFFF. Something has overwritten it, or it was never set
```

`tools/fix_startup.py` puts both into the copy of the game's files; the code is `platform/n3ds/os/xd_progress.c`.

## The first crash

The game's model library keeps lists of free objects. The head of such a list has 44 bytes, on the GameCube and on a 3DS.
Two files, `list.cpp` and `id.cpp`, don't know what is in it and only keep room for it. For a PC that room is given as
seven pointers: 56 bytes where a pointer has 8, as it must be there, but 28 on a 3DS. Setting the second list
up wrote 16 bytes past its end. Right behind it, because of the order in which the files are linked, stood the table with the
game's functions for memory, and the first word written there is -1. The next call through that table jumped to address FFFFFFFF.

It didn't show on a PC because the tests linked the files in another order, so that something less important stood behind, and
because no test ran the whole start. Now one does, with the 3DS's order. Another compares each of the 6126 structures in the
game's files with the GameCube's. It found two more that were wrong, each with four bytes too many
in front: the camera's in `GScamera.cpp` and the fog's in `fog.cpp`. `tools/fix_32bit.py` corrects all four.

## The second stop

Modules on the disc are PowerPC programs. The port only needs the few stores that their start code, `_prolog`, makes, and
used to know the seven instructions that an optimising compiler needs for that. The real one sets up a frame pointer first
(`mr r31, r1`), as a compiler does that was not told to optimise. Now `platform/n3ds/os/os_prolog.c` knows the processor's
whole-number instructions, with branches, calls inside the module, and its data. Instructions for fractions are not among them: no start
code of a data module should need them, and if one does, the log lists them all.

The same search found what would have stopped it next: three variables that modules may fill and nothing in the game reads,
and two functions of the developers' debug menu, which are PowerPC code in the module. The menu stays closed; the game asks
whether the functions are there before it calls them.

## What was checked

| Test | What it does | Result |
|---|---|---|
| `n3ds_program_links` | builds the 3DS half of the root `CMakeLists.txt` with `arm-none-eabi-gcc` | every file compiles; no name is missing but 139 that libctru or citro3d declares, and none is there twice |
| `arm11_tests` | the port's PC tests again as ARM11 code, in qemu-arm | 45 of 45 |
| `arm11_pictures_game_source` | the game's start-up of its graphics, its layers and picture loop as ARM11 code, in qemu-arm, on the simulated 3DS | the same 30 pictures as on a PC, none of the 9 compared has a wrong pixel |
| `start_game_source`, `arm11_start_game_source` | the game's own `main` on a made-up disc and the simulated 3DS, with its files linked in the 3DS program's order | every step comes in its order; the first screen shows its two made-up pictures in the right place; a button ends it; two packed files of 150,000 bytes load right; a made-up module fills all 69 tables; the logo comes up; every later part starts; it ends where the first movie would play |
| `structures_game_source` | every structure of the game's files against the GameCube's | 6126 in 516 files, none different but for those the script names with a reason |

With the sizes as they were before, the last two fail: one with the first crash's message, the other with the four files' names.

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
- **Everything that needs the disc's data**: no real font, room, model, sound or movie has gone through it.
- **Numbers in the game's code** that stand for places in a structure. The comparison sees only the structures themselves.
- **Speed.**
