# The system layer: what the game asks of the console's own software

XD calls the GameCube's system library for memory, threads, time, screen timing, disc files,
controllers and memory cards. This part answers those calls. Graphics, sound and matrix math
belong to other parts and stop with their name until they are linked in.

**State:** tested on a PC. In the emulator Azahar it starts, `os/ctr/` included, which is the side that talks
to the 3DS: memory, helper threads, log, disc image, and the game's first 4.7 seconds. Never on a real 3DS.

More notes: [every call and who makes it](system-calls.md),
[what is still missing](system-missing.md), [unaligned data](system-unaligned.md).

## What is here

All paths are under `platform/n3ds/` unless they say otherwise.

| Files | What they do |
|---|---|
| `include/dolphin/` | Our own declarations of the calls the game makes. Goes before the decomp's headers. |
| `include/xd_system.h` | What the other parts may use from this layer. |
| `include/xd_host.h` | The few things this layer needs from the machine. |
| `include/xd_ptr32.h`, `xd_compat.h`, `libc/math.h` | Force-included or found first in every game file. |
| `os/xd_sched.c`, `xd_ctx.S` | The game's one CPU: threads by GameCube rules, interrupts at safe points. |
| `os/gsthread.c` | Coroutines for the game's own thread system. |
| `os/os_time.c`, `os_misc.c`, `xd_mem.c` | Clock, alarms, text, reset, settings; heap area, low memory, locked cache. |
| `os/os_rel.c`, `os_prolog.c` | Links the data of the disc's modules, and carries out their start code for the few stores it makes. It knows the PowerPC's whole-number instructions. |
| `tables/` | Converts the tables that those modules bring: [notes](tables.md). |
| `os/ctr/` | The 3DS side with libctru, and the program's `main`. **Never run.** |
| `vi/vi.c` | Refresh counting and frame pacing. |
| `pad/` | Buttons, sticks, C stick, triggers, rumble state. |
| `si/gba.c` | GBA link: answers "no cable". |
| `dvd/xd_disc.c`, `dvd.c` | Files from an extracted disc folder, `.iso`, `.gcm` or `.ciso`; async reads. |
| `dvd/dol.c`, `dol_map.c` | Tables and battle scripts from the player's own `main.dol`. |
| `ar/ar.c` | The 16 MB sound memory and its copy queue. |
| `card/card_fs.c`, `card.c` | GameCube memory card format and the card calls. |
| `hooks/portxd_original.c` | Extras of the PC port, each answered so the game does what the original does. |
| `compat/xd_runtime.c`, `xd_missing.c` | Small compiler leftovers; the calls that are not written and stop. |
| `tests/system/` | The tests, the made-up machine and disc they run on, and the tests with the game's own code. |
| `tools/fix_32bit.py`, `fix_unaligned.py` | Change a copy of the decomp checkout, never the checkout itself. Both are needed before compiling, then `fix_movies.py` ([movies](movies.md)), `fix_drawing.py` ([graphics](graphics-start.md)) and `fix_startup.py` ([the log of the start](game-program.md#how-far-it-got)). |
| `tools/gen_dol_map.py` | Makes the address list for `dol.c` and `os_rel.c` on the builder's machine. |

## Tests

`tools/test.sh` runs all of them. Each test is a process of its own on a made-up machine, whose
clock only moves when somebody waits, with a made-up disc.

| Test | What it runs | Result |
|---|---|---|
| `system` | the layer, 64-bit, with memory and overflow checkers | 94 of 94, 24,612 checks |
| `system_other_processors` | the same, 64-bit optimised, and 32-bit optimised without a C library | 94 of 94 each |
| | the layer compiled for the ARM11 with clang, nothing run | 26 files; more with `LIBCTRU` set to libctru's include folder, which adds `os/ctr/` |
| `system_real_threads` | the hand-over between threads, with real ones, a real clock and real files | 4 of 4 |
| `system_game_source` | the game's own code on this layer, 32-bit | 7 of 7, 170,503 checks |

The last one needs `XD_DECOMP`, a checkout outside this repository. Before it,
`game_files_compile` copies the decomp's source to the build folder, runs the four `fix_*.py` tools for the game's files
on the copy and compiles it, for this test and the ones of the [data tables](tables.md) and the
[movies](movies.md). The test links all 516 portable game files, which leaves out the three that the movie part replaces; without the tools 483 of them compile. XD's own `main()` then
runs from its first line through its heap set-up until it asks the graphics part for something, which this test hasn't. Its
thread system, file reader, controller reader and memory card code run on made-up files: 3,000
threads made and finished, chained reads, four saves and a load.

The tests replace eight game functions: `GSlogWrite`, `OSPanic`, `winMsgOpen`, `winMsgClose`,
`menuSubOpenYesNo`, `floorMakeSaveData`, `floorMemoryCardSaveCallback` and
`Hero::setRestertPos`. So the save messages were not tested here. The
state of the current area is tested in [Saves](saves.md).

These are compile and PC checks. This is not a matching build and not a 3DS build.

## Decisions

- **One kernel thread is the GameCube's processor.** Game threads and the game's own coroutines are stacks that this thread switches between. Strict priorities, no time slices, a preempted thread goes to the back of its queue, as in the console's OS. The game counts on "nothing else runs until I wait", which real 3DS threads on several cores would break.
- **Interrupts arrive at calls.** A callback runs on the game thread when the game enables interrupts, waits, yields or asks for a state. Other kernel threads post one with `xd_irq_post`. A loop that waits on a plain variable and calls nothing would hang; none was found in the game.
- **Interrupts have a stack of their own.** Some of the game's threads have 12 KB, and one of the handlers is the whole renderer. The stack is 64 KB, and overrunning it stops with a message. `xd_irq_stack_used` tells how much was ever needed.
- **Slow work is off the game thread.** One storage thread (core 2 on the 3DS) does disc reads and card writes. An asynchronous call never runs its callback before it returns.
- **One 3DS refresh is one GameCube field.** 59.83 Hz against 59.94, so the frame counter is 0.2% slow and the clock exact. Refreshes missed while the game was busy are all delivered, at most 8 in one go. The controller is sampled twice per refresh, as XD asks.
- **Two windows of memory keep their GameCube addresses' meaning.** 8 MB for `0x80000000` to `0x80800000`, filled from the player's `main.dol`, and 16 KB for the locked cache. Everything else is an ordinary pointer.
- **Missing means stopping.** An unwritten call, an unknown address or a wrong disc ends in a readable message. Nothing returns a made-up success.

## Saves

The card is a 16 Mbit GameCube card image, `save/MemoryCardA.USA.raw`, made and formatted on first use. An existing file is never replaced; a damaged one is repaired from its second copy or reported to the game. Cutting the power was tested at more than 300 points of a save: the card is usable after each.

**The save inside it is a GameCube save.** The game keeps its numbers low byte first here, so `card.c` converts XD's own file on its way to and from the card. [Saves](saves.md) has the details.

## What the other parts need

**Sound**
- Sound memory is `xd_aram()`, 16 MB, offset 0 = ARAM address 0. `ARQPostRequest` copies are done in order, callbacks later.
- Call back into the game only through `xd_irq_post`. Sound memory addresses the game passes may have gone through `OSCachedToPhysical`.
- `sndInit` and the rest are the sound part's; so is stopping on `sndQuit` before a reset.

**Graphics**
- Set `xd_video_present` and `xd_video_black`. `present` runs at the refresh where the picture is due.
- Call `xd_irq_poll()` in whatever the game polls: draw sync, draw done, FIFO state. Call `xd_ctr_app_poll()` between frames, or HOME and sleep do not work.
- `GXSetDrawSyncCallback` carries XD's frame counter. If it never fires, XD stops at its first frame.
- `DCFlushRange` and friends only order memory here. Cleaning the CPU cache before the GPU reads is the graphics part's.
- The texture objects have the console's own sizes (0x20 and 0x0C bytes), as in the graphics library that `tools/fix_gx.py` copies. `tools/fix_32bit.py` puts them back; the decomp's portable half has a PC library's.

**Exact math** supplies `__frsqrte` (`compat/xd_frsqrte.c`).

## Easy to get wrong

- **Pointers of 4 bytes are not a free pass.** The decomp's portable half counts with 8-byte
  pointers in 69 places. 29 files do not compile because of it, and about 20 places compile and
  read the wrong memory. `tools/fix_32bit.py` handles all of them.
- **The game's speed switches.** 30 steps a second in the field and in battle, 60 in menus and on
  the title.
- **Triggers.** XD reads how far they are pressed but never uses the values.
- **Tables in `main.dol`.** Battle scripts and some tables come from the player's own `main.dol`,
  and scripts point at the game's variables by address.

## Not verified

- Anything in `os/ctr/`: refresh timing, SD speed, sleep and HOME, restart, memory sizes. The New 3DS must give the program 40 MB of ordinary and 64 MB of linear memory.
- The ARM stack switch on a 3DS. It ran in qemu, under all the tests of this layer (`arm11_tests`).
- Most of the player's real disc files. The first screen's pictures and the first package load in Azahar. Tests use made-up files in the same formats.
- The real `main()` after its first graphics call. Its drawing and its picture loop run in [a test of their own](graphics-start.md).

## Next

1. Get [the program with the game in it](game-program.md) to its title, in an emulator.
2. Check the address list that the build makes against the player's real `main.dol` and `common_rel`.
3. A small program that starts the layer alone in an emulator: threads, file read, card, buttons,
   clock.

## Compiler flags the game files need on devkitARM

`-fno-short-enums` (devkitARM makes enums 1 byte by default; 78 of the 517 files come out different with that), `-fsigned-char`, `-fno-strict-aliasing`, `-fwrapv`, `-ffp-contract=off`, `-fms-extensions`, `-fno-exceptions`, `-DTARGET_PC=1 -DXD_PORT=1 -D_UINTPTR_T_DEFINED`, and the force-included headers. `tools/game_files.py` has them all, for the 3DS build and the tests. The linker warns about enum sizes against libctru; no enum crosses that border in this layer.

## Where the knowledge came from

All code here was written for this port, and nothing was copied from the projects below. Every
file was compared with them, by machine with names ignored and by reading them side by side. What
still matches is the declarations that the game needs to link and single common lines. Pieces that
came out too close were written again: the checksum in `dol.c`, the message queues, the reader of
the modules' start code, the picture places in `card.c` and `stricmp`. The two
`fix_*.py` tools hold short pieces of the decomp's text, only to find the lines they change.

| Our files | Read for facts |
|---|---|
| everything | Pokemon-XD-Decomp: every caller, and the SDK sources in it for exact behaviour |
| `os/`, `vi/`, `dvd/`, `ar/`, `card/`, `pad/`, `hooks/` | Pokemon-XD-PC-Port: which hooks exist and what callers expect of them |
| `os/ctr/`, `include/xd_host.h` | libctru's headers; PuebloCTR, for how a 3DS port divides this work |
| `card/card_fs.c`, `dvd/xd_disc.c`, `dvd/dol.c`, `os/os_rel.c`, `os/os_prolog.c` | General knowledge of the card, disc, DOL and REL formats, and of the PowerPC's instructions. What `tests/system/prolog_cases.h` expects of them was written down from qemu-ppc, by `make_prolog_cases.py` beside it |
| `tools/gen_dol_map.py` | The layout of the decomp's `symbols.txt` and `config.yml` |
| `tests/system/`, `tools/fix_*.py` | Pokemon-XD-Decomp |

The address list from `gen_dol_map.py` is generated, stays on the builder's machine and must not be committed.
