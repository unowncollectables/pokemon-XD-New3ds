# How the geometry half works

Takes the GameCube drawing commands that Pokemon XD writes and turns them into
draw calls for the New 3DS: vertices, matrices, bone slots, texture
coordinates, culling, viewport, scissor and depth range. Texture data, TEV,
lighting and blending are left to the other parts of the port.

**State:** tested on a PC. Nothing here has run on a 3DS or in an emulator, and
the shader has not been through picasso. [Not verified](#not-verified) lists
what that leaves open.

## Why it reads commands and not GX calls

XD does not only call the GX library. Its own graphics layer (GSgfx), its
menus, effects and particles write register commands straight into the
write-gather pipe; about 40 of the game's source files do. A layer made of
replacement GX functions would miss them. Library calls end up as the same
bytes, so the byte stream is where all drawing passes, and that is the door
here:

    game or SDK code -> WritePipe -> CommandReader -> MeshBuilder -> BatchBuilder -> your BatchConsumer -> GeoCitro3d

On the 3DS, `GXWGFifo` becomes an `xdgeo::WritePipe`. The assignments in the
game's code (`GXWGFifo.u8 = ...`) compile as they are. Three SDK spots need
port code: the assembly blocks (six in `GXTransform.c`, one in `GXLight.c`), `GXBeginDisplayList` and
`GXEndDisplayList` (use `beginList` and `endList`), and every
`DCFlushRange`-type call (tell `memoryChanged`).

## What XD draws with

| Who | Vertex formats | Matrices | Texture coordinates |
|---|---|---|---|
| HSD models | Whatever the model file says, format 0; display lists called whole | rigid: 1; shared: 2; envelope: up to 10; shape animation: 1 with float vertices | through TEXn or identity, then a second matrix; reflections from the normal with TEXMTX0-9, normalized; shadows from the position; toon from colour |
| GSgfx | 9 fixed formats and built ones: XY or XYZ in s16 or float, up to 2 RGBA8 colours, up to 4 coordinates | matrix 9 | as asked per coordinate |
| HSD particles | formats 0-5: s16 with 6 fraction bits, RGBA4, coordinates as u8 indices or floats; also lines and points | 1 | TEXMTX0, 2x4 |
| Shadows | u8 XY quad with its own viewport and scissor | 1 | - |

All primitive types occur: quads, triangles, strips, fans, lines, line strips
and points.

## Decisions

- **Screen.** The 3DS top screen is mounted turned by 90 degrees. The turn, the
  viewport and the 640x480 to 320x240 scale (or 400x240 stretched) all go into
  the projection matrix, so nothing is turned afterwards. Drawing into a texture
  uses the same code without the turn.
- **Depth.** Both machines clip z to -w..0, so z goes through as it is. What is
  stored follows the port's one rule (`depth_map.h`): near 0, far 1, buffer
  cleared to 1, compare functions as the game sets them. Perspective scenes store
  distance / far through the PICA200's w-buffer, because fog needs it
  ([materials.md](materials.md)). An orthographic draw keeps the GameCube's depth
  when the buffer is its own. Over a perspective scene it is moved to the scene's
  scale: exact for a flat sprite, right at both ends for a sloped one.
  `DepthScene` keeps track of what is in the buffer, and starts over when an EFB
  copy clears it. `kNoteDepthMixed` marks the draws whose order can't be promised:
  sloped 2D over a scene, a scene over 2D, two lenses with different near or far
  planes, or a viewport with a partial depth range.
- **Culling.** Clockwise is the front on the GameCube. The SDK's own solids,
  drawn with back faces culled, show their outsides under this rule.
- **Numbers.** s8, u8, s16 and float stay as they are in memory, with a scale in
  the shader. u16 becomes float, because the PICA200 has no such type.
- **Bones.** A vertex carries its slot number, and the shader holds 10 position
  and 10 normal matrices, the most a GameCube draw can use. Meshes are split only
  if a smaller limit is asked for.
- **Texture coordinates.** The two GameCube matrices are multiplied into one on
  the CPU. When a coordinate can't be done that way, for instance when the vertex picks its
  texture matrix, it is worked out per vertex on the CPU.
- **Kept meshes.** A display list is converted once and drawn from the copy until
  its memory changes. `verifyCache` compares the memory on each use and counts
  what nobody reported; use it in debug builds.
- **Lines and points** become triangles in clip space. Anything thinner than one
  pixel on the 3DS is widened to one (`minLinePixels`).

## Where the other parts connect

- **Textures and TEV** implement `BatchConsumer`. `bindUnits` says which GX
  coordinate feeds each of the three units, with a scale and offset for how the
  image was stored. `draw` sets the pixel state and calls `GeoCitro3d::draw`.
  Returning true asks for another pass over the same mesh.
- **Material plan** (`mat_plan.h`): `MatPass::tex[i].coord` goes into
  `UnitBinding::coord`, and `num_passes` maps to the pass number.
- **Projective textures** work per pixel on unit 0 only. Set the unit to
  projection mode when `GeoCitro3d::wantsProjection` says so. On other units
  `kNoteVertexDivide` warns that the division is per vertex.
- **Lighting** goes at the LIGHTING mark in `geo.v.pica`. The header of that file
  lists the registers it gets and may use. Free: c74-c95, i0-i3, b9-b15.
- **System layer** calls `memoryChanged` from the cache functions.

## Differences from the earlier research

- "At most 3 TEV stages" does not hold everywhere. `glow.cpp` has a mode with
  4 stages and 4 coordinates, reachable from the world map menu, the move demo
  and scripts. `THPDraw.cpp`, the movie player, also uses 4 stages. The PICA200
  has 3 texture units, so the glow needs two passes; the pass protocol above is
  there for that.
- "All GX use goes through three closed systems" is true, but one of them writes
  registers itself, so replacing GX functions is not enough.

## Next, on the PC

1. Put `geo.v.pica` through the installed picasso and fix what it rejects.
2. Compile `geo_citro3d.cpp` with the installed devkitARM.
3. Draw the test solids and a made-up skinned shape in Azahar and compare them with
   the numbers here.

## Tests

`tools/test.sh` runs the tests with made-up draws along with everything else:
3,278,052 checks. To run the game's own drawing source through the same path as
well, 1,106,633 more, give it a checkout of the decompilation that lies
**outside** this repository (needs clang and a Linux host):

    XD_DECOMP=/path/to/Pokemon-XD-Decomp tools/test.sh

That writes altered copies of a few of the game's files to the build folder
only. Never commit them.

| Made-up draws | Checked | Failed | Largest error |
|---|---|---|---|
| Exact numbers | 185,715 vertices | 0 | 0.00005 pixel |
| 4 matrices at most | 96,984 vertices | 0 | 0.00004 pixel |
| Numbers cut to the PICA200's 24 bits | 186,930 vertices | 0 | 0.005 pixel, texture 0.1 % |

| The game's drawing source | Checked | Failed | Largest error |
|---|---|---|---|
| SDK solids (`GXDraw.c`) | 11,100 triangles | 0 | below 0.00001 pixel |
| HSD models: rigid, two bones, 1 to 10 matrices, shape animation (`pobj.cpp`) | 150,192 vertices | 0 | 0.00005 pixel |
| GSgfx formats and display lists (`vf.cpp`, `dl.cpp`, `gamecube.cpp`) | 9,742 triangles | 0 | 0.00004 pixel |

Both run with memory and undefined-behaviour checking on.

## Left out, and flagged in `DrawBatch::notes`

- The offset of emboss bump mapping (`kNoteEmboss`): the coordinate comes
  through unshifted.
- The second vertex colour channel (`kNoteColor1`): the PICA200 has one.
- Lighting. The shader has a marked place for it, and `mat_light.pica` is the block
  that goes there. The two are not joined in a program yet.
- Texture coordinates made from binormals (`kNoteBinormalSource`): that unit is
  switched off. No use of this was found in the game's source.

## Not verified

- `geo.v.pica` has never been assembled. The tests read it with their own
  small interpreter, which could share a wrong idea about picasso's syntax.
- `geo_citro3d.cpp` has only been compiled against `tests/mock3ds/` and
  type-checked against the public libctru and citro3d headers.
- Nothing has been drawn on a 3DS or in Azahar, and nothing has been timed.
- No real model has been read. The formats, bone counts and number of texture
  coordinates in the disc's files are unmeasured.
- That arrays lie below 0x40000000 on the 3DS, which the game's 30-bit
  addresses rely on.
- Which end pixels lines get, and how far their texture offsets reach, on real
  hardware.

## Files, and what was read for facts

Nothing was copied from any project named here. Aurora was read only to see
which GX calls the PC port changes. PuebloCTR's GX decoder was not used.

| File | What it is | Outside sources read for it |
|---|---|---|
| `platform/n3ds/gx/geo_hw.h` | Names for the hardware's register numbers and formats | Decompilation: `src/dolphin/gx/*`, `include/dolphin/gx/GXEnum.h`, `GSgfxM/gamecube.cpp` |
| `geo_state.h` | The register state a draw depends on | same |
| `../compat/xd_bytes.h` | Reading big-endian numbers, shared by every part | none |
| `geo_vertex.*` | Vertex layouts and number formats | Decompilation: `GXAttr.c`, `GSgfxM/vf.cpp`, `gamecube.cpp` |
| `geo_cp.*` | Command stream reader, and a stand-in for the write-gather pipe | Decompilation: `GXGeometry.c`, `GXDisplayList.c`, `GXTransform.c`, `GSgfxM/dl.cpp`; PC port: how it marks host-order arrays |
| `geo_mesh.*` | Primitives to indexed triangles, repeated vertices merged, bone slots | Decompilation: `baselib/pobj.cpp` |
| `geo_xform.*` | Projection, viewport, scissor, culling, texture coordinates | Decompilation: `GXTransform.c`, `GXAttr.c`, `baselib/tobj.cpp`, `cobj.cpp`, `GSgfxM/layerFunc.cpp`, `video.cpp` |
| `geo_batch.*` | One finished draw as plain data; lines and points as triangles | Decompilation: `GXGeometry.c`, `baselib/psdisp.cpp` |
| `geo_frontend.*` | Ties it together and keeps meshes of display lists that don't change | Decompilation: `pobj.cpp`, `GSgfxM/layerFunc.cpp` |
| `geo_citro3d.*` | The only part that touches the 3DS | none; the citro3d and libctru calls are written from general knowledge |
| `geo.v.pica` | Vertex shader | comments in PuebloCTR's renderer (one fact: write every output on every path) |
| `tests/geo/geo_test.cpp`, `gx_ref.h`, `rig.h` | Tests with made-up draws, and an independent calculation to compare with | none |
| `tests/geo/pica_sim.*`, `mock/` | Small model of the PICA200's vertex side; stand-ins for the 3DS libraries | none; from general knowledge |
| `tests/geo/game_source/` | Runs the game's own drawing source through all of the above | Decompilation: the files that `build.sh` names, plus the headers they include |
