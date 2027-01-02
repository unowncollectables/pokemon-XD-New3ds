# Pokémon XD for the New 3DS

An early attempt at a native port of *Pokémon XD: Gale of Darkness* to the
New Nintendo 3DS. The aim is a port built from source, not an emulator.

**There is nothing to play yet.** This repository holds first building blocks,
added one at a time. Nothing here has run on a real 3DS.

## You need your own game

No game code, pictures, sound, text or disc data is included, and none will be.
A finished port would read those from the player's own copy of the game. Please
don't open issues asking for game files, and don't attach any.

## What is here

| Folder | What it is for | State |
| --- | --- | --- |
| `platform/n3ds/gx/` | [Textures](docs/texture-path.md): GameCube formats to 3DS ones, with a cache | Tested on a PC. Built with devkitARM, never run on a 3DS |
| `platform/n3ds/gx/` | [Geometry](docs/geometry.md): the game's drawing commands to 3DS draw calls, with a vertex shader | Tested on a PC. Built with devkitARM, never run on a 3DS |
| `platform/n3ds/gx/` | [Materials](docs/materials.md): color mixing, lighting, blending, fog and heat haze as 3DS settings | Tested on a PC. Heat haze is approximate, and highlights per pixel have no shader yet. Built with devkitARM. In the emulator Azahar all 26 color set-ups come out right |
| `platform/n3ds/gx/` | [Start-up and picture loop](docs/graphics-start.md): plays the game's drawing commands, joins the three parts above into draws, copies the screen, and shows the picture | Tested on a simulated 3DS with made-up scenes, drawn by the game's own drawing code too. Built with devkitARM. In the emulator Azahar its test passes, with both of its ways of drawing |
| `platform/n3ds/compat/` | [Exact math](docs/exact-math.md): which of the game's sums must match the GameCube bit for bit, and how | Tested on a PC. Built with devkitARM, never run on a 3DS |
| `platform/n3ds/` `os/`, `vi/`, `pad/`, `si/`, `dvd/`, `ar/`, `card/`, `hooks/` | [System layer](docs/system.md): threads, memory, time, screen timing, controls, disc files and memory cards, as the game expects them | Tested on a PC, with the game's own thread, file and save code too. In the emulator Azahar its 3DS side starts, reads the disc and runs the game's first steps |
| `platform/n3ds/card/` | [Saves](docs/saves.md): keeps the game's save in the GameCube's byte order on the card, so that it also loads there and in Dolphin | Tested on a PC with made-up saves, read by the game's own save code. American version only. Never tried with a real save, a GameCube or Dolphin |
| `platform/n3ds/tables/` | [Data tables](docs/tables.md): turns the game's Pokemon, move, item, battle, room and sound tables into the 3DS's byte order | Tested on a PC with made-up tables, read by the game's own code. In the emulator Azahar 61 tables of the real disc were converted |
| `platform/n3ds/audio/` | [Sound](docs/audio.md): decoder, 64-voice mixer, music player, 3DS output, and the layer that puts the game's own sound library on top | Tested on a PC, with that library playing made-up sounds. Never heard on a 3DS |
| `platform/n3ds/movie/` | [Movies](docs/movies.md): picture and sound decoder, on the extra core, the 3DS's color converter, and the drawing | Tested on a PC with made-up movies: under the game's own movie player, and drawn on a simulated 3DS screen. Built with devkitARM, never run on a 3DS |
| `pokemon_xd` | [The 3DS program](docs/game-program.md): everything above linked with the game's source from the player's own checkout | Built with devkitARM. In the emulator Azahar, with the player's own disc, it runs through the logos to the title, New Game and the name. It then stopped in the opening; that is fixed and not tried again yet. On a PC, with a made-up disc, it goes on to a first room to walk in. Not yet known with the real disc: anything after the name, and whether sound is heard |
| `tools/xd_movie_check/` | PC program that reports on the movies in the player's own files | Tested on made-up files only |
| `tools/xd_texconv/` | PC program that converts textures ahead of time from the player's own files | Tested on made-up files only |
| `tools/xd_saveconv.c` | PC program that shows and converts a save, and moves it onto or off a memory card file | Tested on made-up files only |
| `tests/` | Tests that run on a PC with made-up data | Working |
| `tools/` | The test command and the repository check | Working |
| `docs/` | Design notes, and [how parts are added](docs/adding-a-part.md) | |

This table changes only when a part is really on `main` and passes the tests.
Unfinished functions are marked as unfinished in the code, and say so when
called instead of pretending to work.

## Build and test

There is one source tree and one build. On Linux, or in WSL on Windows, with
CMake 3.20 or newer, a C and C++ compiler, Python 3 with numpy, and Git
(and ffmpeg and clang for two more checks):

```sh
tools/test.sh
```

That builds everything and runs every test together. With `XD_DECOMP` set to a checkout of the public decompilation,
kept outside this folder, it also compiles all the portable game files and runs the game's own
drawing, math, sound, thread, file, save and movie code on the port, on a simulated 3DS where that is needed. Some checks need
more tools, like an ARM compiler and qemu. What a run leaves out, it says at the end.

On Windows with devkitPro's 3DS tools, `tools/build-3ds.ps1` builds the same tree for the
3DS. The 3DS programs so far are two tests that check their own pixels: one of made-up colors, one of a made-up room.
With `-Decomp` and the path of a checkout, it also builds [the program with the game in it](docs/game-program.md).
devkitARM builds all three. In the emulator Azahar both tests pass, in software and with OpenGL (Jan 1, 2027). The program
with the game runs there [to the title, New Game and the start of the opening](docs/game-program.md). [Presses from a file](docs/presses.md) can take it further with nobody at the buttons.

## Rules for this repository

- Only code written for this project goes in. Nothing is copied from the game,
  a decompilation, another port or a library, whatever its licence. Each part's
  notes in `docs/` name what was read for facts.
- No disc images, archives, extracted files, compiled programs or build output.
  `tools/check_repo.py` refuses them, and it runs with the tests.
- Every change goes on top of the last one, and `main` always passes the tests.

No licence has been chosen yet.

## Credits

Made by [unowncollectables](https://github.com/unowncollectables).

This is an unofficial fan project. It isn't connected to or endorsed by
Nintendo, The Pokémon Company, Game Freak, Creatures or Genius Sonority. Their
names and trademarks belong to them.
