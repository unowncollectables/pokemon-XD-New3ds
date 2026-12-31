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
| `platform/n3ds/gx/` | [Textures](docs/texture-path.md): GameCube formats to 3DS ones, with a cache | Tested on a PC. Not built for the 3DS yet |
| `platform/n3ds/gx/` | [Geometry](docs/geometry.md): the game's drawing commands to 3DS draw calls, with a vertex shader | Tested on a PC. Not built for the 3DS yet |
| `platform/n3ds/gx/` | [Materials](docs/materials.md): color mixing, lighting, blending, fog and heat haze as 3DS settings | Tested on a PC. Heat haze is approximate, and highlights per pixel have no shader yet. Not built for the 3DS yet |
| `platform/n3ds/gx/` | [Start-up and picture loop](docs/graphics-start.md): plays the game's drawing commands, joins the three parts above into draws, copies the screen, and shows the picture | Tested on a simulated 3DS with made-up scenes, drawn by the game's own drawing code too. Never built for the 3DS or run on one |
| `platform/n3ds/compat/` | [Exact math](docs/exact-math.md): which of the game's sums must match the GameCube bit for bit, and how | Tested on a PC. Not built for the 3DS yet |
| `platform/n3ds/` `os/`, `vi/`, `pad/`, `si/`, `dvd/`, `ar/`, `card/`, `hooks/` | [System layer](docs/system.md): threads, memory, time, screen timing, controls, disc files and memory cards, as the game expects them | Tested on a PC, with the game's own thread, file and save code too. Its 3DS side has never run |
| `platform/n3ds/card/` | [Saves](docs/saves.md): keeps the game's save in the GameCube's byte order on the card, so that it also loads there and in Dolphin | Tested on a PC with made-up saves, read by the game's own save code. American version only. Never tried with a real save, a GameCube or Dolphin |
| `platform/n3ds/tables/` | [Data tables](docs/tables.md): turns the game's Pokemon, move, item, battle, room and sound tables into the 3DS's byte order | Tested on a PC with made-up tables, read by the game's own code. Never tried with the real disc |
| `platform/n3ds/audio/` | [Sound](docs/audio.md): decoder, 64-voice mixer, music player, 3DS output, and the layer that puts the game's own sound library on top | Tested on a PC, with that library playing made-up sounds. Never heard on a 3DS |
| `platform/n3ds/movie/` | [Movies](docs/movies.md): picture and sound decoder, on the extra core, the 3DS's color converter, and the drawing | Tested on a PC with made-up movies: under the game's own movie player, and drawn on a simulated 3DS screen. Not built for the 3DS yet |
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
kept outside this folder, it also runs the game's own drawing, material and math source
and its sound library through the port's code. With `XD_GX_HEADERS` set to Aurora's `include` folder as well, it
compiles all the portable game files and runs the game's own thread, file and save code on the
system layer, its movie player on our decoder, and its drawing code on a simulated 3DS (that one needs g++-multilib). What a run leaves out, it says at the end.

On Windows with devkitPro's 3DS tools, `tools/build-3ds.ps1` builds the same tree for the
3DS. The 3DS programs so far are two tests that check their own pixels: one of made-up colors, one of a made-up room.
The script and an early state of the tree worked with the real compiler. The present state has only been
compiled with a general ARM compiler.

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
