# Texture path: design and findings

Turns every texture format XD's code can hand to the GameCube's GPU into one the New 3DS's GPU can draw: while the game
runs, through a cache that notices changed textures and palettes, and ahead of time, with a PC program the player runs
on their own files. All code here was written for this port. No game data is included, and none was used: every test
picture is computed.

**State:** tested on a PC. Not built with devkitARM, not run on a 3DS or in an emulator, never tried on real XD files.
[Not verified](#not-verified) lists what that leaves open.

Numbers are from `bench_textures` and the tests, on computed pictures (Dec 31, 2026). Line numbers are the XD decomp's at
commit 62d2f30.

## What XD's code can use

Three places make texture objects: `HSD_TObjSetup` (models, `tobj.cpp:1374`), `GStexture` (interface, effects, frame
buffer copies) and the HSD particle drawer (`psdisp.cpp:1708`).

| | Reachable from code |
|---|---|
| Texel formats | I4, I8, IA4, IA8, RGB565, RGB5A3, RGBA8, CMPR, C4, C8, C14X2: all eleven. Particles leave out C14X2 |
| Palettes | IA8, RGB565, RGB5A3. GStexture: 16, 256 or 1,024 entries; HSD: any count the file gives |
| Mipmaps | up to 8 levels in GStexture, up to the file's `maxLOD` in HSD, none for particles |
| Filters | all six; HSD turns trilinear off for paletted textures |
| Wrap | clamp, repeat, mirror; LOD bias from HSD files, no anisotropy on the PICA |
| Sizes | 1 to 1,024. GStexture rounds up to whole blocks, not to powers of two |
| Copy formats | the frame buffer can be copied to I4, I8, IA4, IA8, RGB565, RGB5A3, RGBA8 and single channels |

Which of these the disc's files really use, and how often, needs the disc.

## Where this differs from the first plan

1. **The plan's "no GX format is PICA-native, so everything is converted ahead of time"** holds for the byte layout only. The PICA has
   the same texel values for I4, I8, IA4, IA8, RGB565 and RGBA8, so these need re-tiling and no decision: no loss, and
   fast enough to do while the game runs. Paletted textures are exact too with IA8 and RGB565 palettes.
2. **RGB5A3 needs a compromise only sometimes.** Opaque texels alone are exact in RGBA5551; 4-bit colors with alpha on
   or off are exact in RGBA4. Soft alpha is off by at most 8 of 255 in RGBA4. Only a mix of 5-bit colors and soft
   alpha loses color as well.
3. **Offline work cannot cover everything**, because six kinds of texture are made while the game runs: text, movie
   planes, menu faces, the spots of one Pokemon, one fade pattern, and frame buffer copies.
4. **CMPR blends 5:3 on the GameCube**, not 2:1 as on a PC. Aurora decodes it that way, the PC port's own decoder does
   not. This code follows Aurora; nobody here measured a console.

## Recommended formats

| GX source | PICA format | Bits a texel, GX to PICA | Loss |
|---|---|---|---|
| I4 | L4, alpha read from red | 4 to 4 | none |
| I4, if the combiner cannot do that | LA4 | 4 to 8 | none |
| I8 | L8, alpha read from red, else LA8 | 8 to 8, else 16 | none |
| IA4 | LA4 | 8 to 8 | none |
| IA8 | LA8 while running; LA4 from the tool if within limits | 16 to 16 or 8 | none / alpha 8 of 255 |
| RGB565 | ETC1 from the tool; RGB565 while running | 16 to 4 / 16 | 40 to 44 dB / none |
| RGB5A3, C4, C8, C14X2 | what the tool measures as good enough; RGBA5551 or RGBA4 while running | 4, 8 or 16 to 4, 8 or 16 | see above |
| RGBA8 | ETC1, ETC1A4 or RGBA4 from the tool; RGBA8 while running | 32 to 4, 8, 16 / 32 | 40 dB or better / none |
| CMPR, opaque | ETC1 | 4 to 4 | 35 to 42 dB |
| CMPR with holes | ETC1A4 | 4 to 8 | 43 dB, alpha exact |

GX returns intensity in the alpha channel of I4 and I8; the PICA's L4 and L8 return 1. Its combiners can take alpha
from red instead, so the texture carries that wish (`AlphaFrom::Red`) and `alphaOperand()` applies it. For the two
512 x 512 text pages that means 128 KB each instead of 256 KB.

Interface pictures with hard, saturated edges do badly in ETC1 (27 dB on the test icon). The tool's limits (34 dB, and
no 4x4 block worse than 20 steps RMS) keep them at 16 bits. The limits are a judgment on computed pictures: check them
by eye on the real ones with `--compare`. LA4 for soft glows is within the limits but has 16 steps of alpha where IA8
had 256, which may show as bands; `--exact` avoids it.

ETC1 search, CMPR sources, one PC thread:

| Search | ground | creature skin | eye | Mtexel/s |
|---|---|---|---|---|
| fast (while running) | 40.0 dB | 35.2 dB | 32.4 dB | 8.9 |
| normal | 42.0 dB | 36.7 dB | 34.8 dB | 0.22 |
| best (tool) | 42.0 dB | 36.8 dB | 35.1 dB | 0.13 |

Re-tiling runs at 220 to 350 Mtexel/s on the same thread, CMPR to ETC1 at 10. So CMPR is what belongs in the pack.
PuebloCTR's source notes about 90 ms for one 256 x 256 ETC1A4 texture on the console, with its own encoder.

## Sizes, wrap and mipmaps

The PICA takes powers of two from 8 to 1,024. Each side is fitted on its own (`planAxis`):

- **Clamp:** the last row and column repeat up to the next size, and coordinates are scaled (`scaleS`, `scaleT`).
- **Repeat or mirror below 8 texels:** copies, turned over for mirror, then plain repeat. Exact.
- **Repeat or mirror of a side that is no power of two:** stretched, and reported as approximate. The SDK's debug build
  forbids this case, so it should not come up.

Sampling 38,880 points through a model of each GPU, inside and outside the picture, nearest and linear, gives the same
values for all but the stretched case.

Mipmaps come from the game's own levels, never rebuilt, since a game may put a different picture there. PICA levels stop
at 8 texels on the shorter side, so the smallest GX levels are lost and distant textures may shimmer a little more.
Rows are stored bottom first: GX's t = 0 at the top then works as it is.

## The cache

The key is a hash of all levels, a hash of the palette's entries, the size, the format, the channel order and the way
the sides were fitted. Hashing everything every frame would cost too much, so an image is read again only after the game
announces a write.

| Hook | Call |
|---|---|
| `DCStoreRange`, `DCFlushRange`, `DCInvalidateRange` and their NoSync forms | `noteWrite(address, bytes)` |
| `LCStoreData` in the movie decoder, or its end of frame | `noteWrite` for the three planes |
| `GStextureLockImage`, `GStextureUnlockImage` | `setWriting(image, true / false)` |
| `GXLoadTlut` | `TlutSlots::load`, then `apply` at the draw |
| `GXCopyTex` | `setCopy(address, bytes, w, h, target)` |
| after the last draw, before the command list goes to the GPU | `commit()` |
| start of a frame, with the last frame the GPU finished | `beginFrame()` |

Two things in XD's code shape this:

- **Text is drawn from a texture that is still being written.** `GSmsg.cpp:2067` writes a glyph, sends its quad, and
  goes on to the next in the same 512 x 512 I4 page; the flush comes at the end. Converting at the first draw would lose
  every later glyph. A texture marked with `setWriting` gets its memory at the draw and its texels at `commit()`.
  Only the 8-row strips that changed are made again.
- **Movie planes change without a flush.** The decoder stores them through the locked cache (`THPDec.cpp:1376`), and
  the `DCStoreRange` in `GStextureCreateFromMemory` covers 0 bytes there, because `totalSize` counts no level when
  `mipLevels` is 0 (`GStexture.cpp:492`). Hence the extra hook.

As a safety net, up to 32 KB of the images in use are hashed again each frame. A missed hook then shows for some frames,
is repaired, and is counted in `missedWrites` with its address.

Replaced textures keep their memory until the GPU has finished with them. Over the budget, the longest unused goes.

The cache is not safe to call from two threads. If a file or decompression thread announces writes, queue them.

## Meeting the other parts

- **Materials:** `MatTexBind::swz` goes in as `GxImage::order = gxOrder(swz[0], swz[1], swz[2], swz[3])`; the PICA's
  combiners cannot swap channels, so the texture is converted swapped. `alphaUsed` should be false where the material
  never reads the texture's alpha: it saves half for I4 and I8. Combiner operands go through `alphaOperand()` and
  `colorOperand()`.
- **Geometry:** `UnitBinding::sScale` and `tScale` are `GpuTexture::scaleS` and `scaleT`; both offsets stay 0.
- **System:** the hooks above, a `PackSource` over the SD card, and writing the miss list.
- **Frame buffer copies:** owned by the renderer; the cache only remembers which address shows which target.

## The PC program

It reads `.fsys` archives and unpacks their members, then looks for GStexture headers and HSD archives inside, and
follows the HSD pointer table to material textures and texture animations. Anything it does not find (HSD particle
banks, for one) the port converts while running and writes to a miss list, which the program also reads. A pack is
used only if its version and its alpha setting match the port's.

    xd_texconv pack textures.xdt PATH...              # folders of .fsys, .dat, .pkx, or the port's miss list
    xd_texconv pack --alpha-from-red --report t.csv --compare worst 50 textures.xdt PATH...
    xd_texconv info textures.xdt

`--compare` writes pictures from the player's game, and so does the miss list: both stay on the player's PC. A pack is
made of game pictures too and must never be shared or committed.

## Tests

`tools/test.sh` runs them with everything else. On made-up pictures and archives they make 96,086 checks, and a second
decoder in Python, written separately, compares 468,588 texels in all 11 GX formats and the 10 PICA formats the quick
converter can produce. For the tables above and a fast `xd_texconv`, build without the memory checks:

    cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release && cmake --build build/release
    build/release/bench_textures

## Files, and what was read for facts

Nothing was copied from any project named here. Dolphin's code was not opened.

| File | What it is | Outside sources read for facts |
|---|---|---|
| `platform/n3ds/gx/tex_types` | names, sizes and limits of both sides' formats | decomp `GXTexture.c`, `GXEnum.h`; 3dbrew registers; citro3d `texture.h` |
| `platform/n3ds/gx/tex_gx_decode` | all 11 GX formats and 3 palette formats to RGBA | the same; results compared by reading with Aurora and the PC port |
| `platform/n3ds/gx/tex_etc1` | ETC1 block encoder (three efforts) and decoder | Khronos OES_compressed_ETC1_RGB8_texture |
| `platform/n3ds/gx/tex_pica` | the PICA's tile order and texel formats, both ways | 3dbrew; byte and nibble order compared by reading with tex3ds and PuebloCTR |
| `platform/n3ds/gx/tex_convert` | size and wrap fitting, mipmaps, format choice, the quick converter | decomp `GStexture.cpp`, `tobj.cpp`, `psdisp.cpp` |
| `platform/n3ds/gx/tex_key` | content hash and key, the same on both machines | none |
| `platform/n3ds/gx/tex_pack` | `textures.xdt`: writer, checked reader | none |
| `platform/n3ds/gx/tex_miss` | list of textures the pack lacked, for the next pack | none |
| `platform/n3ds/gx/tex_cache` | the runtime cache | decomp `GStexture.cpp`, `GSmsg.cpp`, `pachiru.cpp`, `menuFace.cpp`, `backfb.cpp`, `GSmovie.cpp`, `THPDec.cpp` |
| `platform/n3ds/gx/tex_citro3d` | the only 3DS-specific part; type-checked only | libctru and citro3d headers |
| `tools/xd_texconv` | the player's PC program | decomp `gstexture.h`, `fsys.h`, `GSfsys2.cpp`, `tobj.h`, `archive.h`; PC port `lzss_fsys.c` |
| `tests/textures` | tests, picture generator, second decoder in Python, measurements | none |

## Not verified

- **On the 3DS:** nothing here has run on the console or in an emulator. `tex_citro3d.cpp` was only type-checked
  against libctru and citro3d headers on a PC. Conversion times on the console are unknown.
- **On XD's files:** the archive, GStexture and HSD readers have only seen files made up by the tests from the
  structures in the decomp. Damaged copies of those (3,150) caused no bad memory access.
- **CMPR's exact blend and rounding** on a console: taken from Aurora.
- **Plain ETC1 on the console.** PuebloCTR's source reports flicker with opaque ETC1 in one game, cause not found, and
  uses ETC1A4 instead. If XD shows it, `plainEtc1 = false` or `--no-plain-etc1` does the same at twice the size.
- **Trilinear filtering.** PuebloCTR also reports that nearest mipmap filtering was faster and safer on the console.
  This code passes on what the game asked for.
- **Repeat on sides that are no power of two:** what a GameCube really shows there is not reproduced.
- **Quality limits:** set on computed pictures, not on XD's.
