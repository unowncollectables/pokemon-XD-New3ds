# Movies

XD's movies are THP files: every frame is a small JPEG, with a block of compressed sound for
each language. This part decodes both, turns the picture into a 3DS texture, and leaves the
game's own movie player in charge of reading, timing and stopping.

**State:** tested on a PC only, with movies the tests make themselves. No movie from the disc
has been tried. Every file compiles for the 3DS's processor with GCC and libctru's headers, but
nothing here has been built with devkitARM or run on a 3DS or in an emulator.

## What XD uses movies for

| Number | Movie |
|---|---|
| 0x7D9, 0x7DA | the two logos at the start, read into memory whole |
| 0x7DB | the opening |
| 0x7DC | the demo that plays when the title screen is left alone |
| 0x7DD | the moving picture behind the title screen |
| 0x8EB | the ending |

Rooms can also show a movie on a screen that is part of the scene. The game then draws it into
a texture first. So movies are needed from the first second of the game on.

## The path of a picture

1. The game reads a frame block and `xd_movie_frame_ok` checks its sizes.
2. `xd_movie_picture` copies the compressed picture and hands it to the extra core.
3. `xd_thp_picture.c` decodes it to one plane of brightness and two of colour.
4. The 3DS's colour converter (Y2R) writes it into a texture, already in the GPU's tiles.
5. When the game draws the movie, `xd_movie_draw.c` calls `xd_movie_quad`, and `xd_movie_gpu.cpp`
   draws one rectangle with the port's own geometry, material and texture code.

The game drew movies with four TEV stages and three textures, which had to be converted
whenever they changed. Here that is one stage and one finished texture. The processor's
version of the colours, for when the converter fails, does the sums the game's stages do. The converter
came within 2 of 255 of it on the stand-in used in the tests.

The sound goes through `xd_movie_sound` to the decoder the mixer already has, and from there
the game's own way into its sound streams.

## Files

| File, in `platform/n3ds/movie/` | What it does |
|---|---|
| `xd_thp.h`, `xd_thp_file.c` | The file's header and frame blocks, checked before use |
| `xd_thp_picture.c` | The picture decoder |
| `xd_thp_sound.c` | The sound blocks, on top of `audio/xd_adpcm.c` |
| `xd_movie.h`, `xd_movie_game.c` | What the game's player calls; the hand-over to the extra core |
| `xd_movie_screen.h`, `xd_movie_screen.c` | Textures, and the colours by processor |
| `xd_movie_draw.c` | The four functions of the game's `THPDraw.cpp` |
| `xd_movie_gpu.h`, `xd_movie_gpu.cpp` | The rectangle: `xd_movie_quad` on top of `gx/` |
| `xd_movie_y2r.c` | 3DS only: the colour converter |
| `xd_movie_core2.c` | 3DS only: the thread on the extra core |
| `tools/fix_movies.py` | Changes six places in a copy of the game's movie player |
| `tools/xd_movie_check/` | A report on the player's own movies |

## Building it into the game

1. Run `tools/fix_movies.py` on the copy of the decomp, after `fix_32bit.py` and
   `fix_unaligned.py`. Put `platform/n3ds/movie` on the include path of the game's files.
2. Leave out the game's `THPDec.cpp`, `THPAudio.cpp` and `THPDraw.cpp`.
3. `os/ctr/main_ctr.c` calls `xd_movie_use_y2r()` and `xd_movie_use_core2()` before the game
   starts. Each returns nonzero if the 3DS says no. That is written to the log, and the processor, or the
   game's own thread, then does the work: the picture is right, but it will be slow.
4. Whoever starts the graphics calls `xd_movie_use_gpu(pipe, front, gpu)` with its three parts: the pipe
   the game writes drawing commands to, the `GeometryFrontEnd` that reads them, and the `GeoCitro3d` they end in.
   **Nobody does yet:** the port has no graphics start-up. Without the call the first movie stops the game
   and says so.

### The rectangle

`xd_movie_quad(picture, x, y, w, h)` is described in `xd_movie_screen.h`. What `xd_movie_gpu.cpp` makes of it:

- It hands on every command the game has written so far, so that those draws come first.
- The rectangle goes through the game's own screen mapping: 640 by 480 pixels onto the top screen or into a
  texture, whichever `BatchBuilder::config.target` names. The game's original asks for the whole frame,
  whatever viewport and scissor were set, and so does this.
- One stage shows the texture's colour. There is no blending, test or fog, and alpha and depth are not written.
- The texture is bound for every picture. It never enters the texture cache of `gx/`, because the same address
  holds other pictures later. citro3d empties the GPU's own texture cache at every bind.
- A picture rarely fills its texture, and black lies beyond it. The GameCube repeated the edge pixel there. So the last
  half pixel at the right and at the bottom is a strip of its own that stays on the edge pixel: eight
  triangles in all.
- Pixel state, texture unit 0 and the vertex settings are changed. A `BatchConsumer` has to set all of its own for
  each draw anyway.

### What the graphics part still owes

- **A start-up** that makes those three parts, and a frame loop round them.
- **A `BatchConsumer`** that joins materials and textures to the game's draws. Movies don't need it, everything else does.
- **The game's mark** (`GSgfxLayer::tokenMark`), which has to come back only after the GPU is done. The game
  reuses a picture's memory as soon as it does.
- **The copy of a drawn picture into a texture.** A screen in a room needs it: the game draws the movie, then copies it
  with its usual call.

## A damaged movie

Everything is checked against the size of its buffer before it is read or written: header, frame
sizes, tables, codes, and the sound. What is wrong is written to the log, and then the game's own
error path ends the movie: it stops the sound, gives back its memory, and goes on.

The original does not manage that by itself. It has an error path for pictures only. Wrong
sizes would make it read past its buffers, and a sound block without samples leaves its player
with a value that was never set. Those are the places `fix_movies.py` changes, and each change
leads into the path the game already had.

- With the extra core at work, damage in a picture is found after the call that asked for it. The
  bad picture is never drawn, and the call for the next one reports it. A movie's first and last
  pictures are decoded at once, so none is missed.
- THP has no checksum. Changed bytes that still make sense decode to a wrong picture, as they
  would on a GameCube.
- The title screen waits until its movie has started, and asks again for ever if it can't. With a
  damaged title movie the game would stay there. That is the game's own behaviour, left as it is.

## Speed

ESTIMATE for a 640 by 480 picture of 42 to 55 KB:

| Work | Time at 804 MHz | At 29.97 a second |
|---|---|---|
| Picture | 17 to 20 ms | 50 to 59 % of one core |
| Sound, each block | 0.1 ms | under 1 % |
| Colours by the converter hardware | not estimated; the processor sleeps | |
| Colours by the processor, only if the converter fails | 33 to 38 ms | about all of one core |

**How:** `tests/movies/arm_cost.py` runs GCC's machine code for the 3DS's processor in an
emulator and counts cycles with a model of its pipeline, branch prediction and first-level cache. A
cache miss was taken as 20, 50 and 100 cycles, which gives the range. The machine code's pictures
are the same as the PC build's, byte for byte. A model is not a measurement. The time grows with
the bytes in a picture, and how many the real movies have is not known here.

**On the game's thread** 18 ms is more than one 60th of a second, so the game would drop frames
during a movie. That is why the work goes to the New 3DS's extra core. There it comes after the
sound mixer (about 17 % of that core by its own estimate) and the disc reader. By these numbers
all three fit, with little to spare if a movie's pictures are much larger than the ones tried.

**Hardware:** the colour converter does the last step, and every 3DS has one. The New 3DS's video decoder
(MVD) can't help: it takes H.264, not JPEG. Converting the movies to H.264 beforehand would be
possible, but would change the pictures and need a step on the player's PC.

## Tests

| Test | What it shows |
|---|---|
| `movies_pictures` | 4.6 million pixels against the exact transform. The console cuts fractions off instead of rounding, and so does this. 2 % of the values differ from the exact sum's by one, all where it lies within 0.036 of the next whole number |
| `movies_sound` | Our encoder's sound, mono and stereo, against a second decoder in the test and against what went in |
| `movies_file` | Headers and frame blocks, and every kind of refusal |
| `movies_damage` | 120,000 damaged pictures and every possible cut: refused or decoded, never outside the buffers |
| `movies_screen` | Texture layout and colours |
| `movies_player` | Three movies at once through the calls the game makes, without and with a real second thread. Also run once under GCC's thread checker, by hand |
| `movies_drawing` | Films from the decoder through the game's drawing call onto a simulated 3DS: 3.4 million pixels, at most 3.6 of 255 from the film. Full screen, stretched, small, enlarged, over the edges and into textures; before and after the game's own draws; out of memory |
| `movies_converter` | The converter's code on a stand-in for it, and its failures |
| `movies_check_tool` | The report tool |
| `movies_other_decoders` | ffmpeg plays the same films. Pictures are at most 1 of 255 apart, the sound is exact. Pillow's JPEG decoder is asked as well where it is installed |
| `movies_game_source` | The game's own movie player, file reader and threads, compiled from a checkout: 95 cases, each once on one thread and once with the second core as late as it can be |

Of those 95 cases, 8 play a movie as it should be (stereo with two languages, mono, silent, 640 by 480,
repeated, from memory, on a screen in a room, paused and stopped and played again) and check
that every picture arrives once, in order, with the right colours, and that the sound is right. The
other 87 are damaged movies. Each has to come to an end and give all memory back.

Films with one sound channel are checked only by our own test: ffmpeg expects a shorter header in them
than the game's decoder reads.

`movies_game_source` needs `XD_DECOMP` and `XD_GX_HEADERS`. `arm_cost.py` is run by hand.

## Not known yet

- **Real movies.** Their size, rate, bytes per picture and sound layout. On the player's PC,
  `xd_movie_check` reports them for `.thp` files or the disc's `.fsys` archives and says whether
  every frame decodes. It only reads. It was tried on our own archives, not on the disc's.
- **The colour converter and the extra core on a 3DS.** The order in which it wants its settings, and
  its completion signal, come from libctru's headers and from what others have written about it.
- **The rectangle on a 3DS.** On a PC the drawn picture is checked pixel by pixel, but on our own model of the chip and
  with stand-ins for citro3d. Only a 3DS build can show that the real library and chip agree: the texture's layout and
  direction, the filter, the texture cache, and that nothing tears while the next picture is written.
- **Timing.** The speed above, and whether sound and picture stay together on the device.
- The start of a movie's sound has a gap of about 27 ms, because the game starts with one block ready.
  That is the game's own behaviour, seen here in its own code.

## Sources read for facts

The decomp's `GSmovie.cpp`, `movieStream.cpp`, `THPDec.cpp`, `THPAudio.cpp` and `THPDraw.cpp` for
the format, the rounding and the calls; the JPEG standard (ITU T.81); libctru's headers for Y2R,
threads and events; citro3d's source for what binding a texture does; ARM's manuals of the ARM11 family for the cycle model; the public description
of the 3DS's hardware at 3dbrew. The code and the encoder in the tests are our own. They were
compared with the decomp, the PC port, Aurora, libctru and citro3d with nothing copied found. The stand-in
header for the converter declares libctru's functions by their own names.
