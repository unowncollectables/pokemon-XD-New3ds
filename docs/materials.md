# XD's materials on the PICA200

How much colour maths can Pokemon XD's materials ask for, how is it drawn on a
3DS, and what surrounds it: lighting, blending, depth, fog, shadows and the
heat-haze effects. Everything here comes from running or reading source. No disc
was used, so "the code can build this" is known and "the game uses this" is not.

**State:** tested on a PC. devkitARM builds it. In the Azahar emulator the 26 fixed set-ups ran once, on Dec 31,
2026: 22 came out right and 4 wrong. The cause is fixed (see [The first stage and the buffer](#the-first-stage-and-the-buffer)),
and that hasn't run there yet. Never run on a 3DS.

## 1. How large materials get

The game builds each material's TEV stages while running, from flags in the model
file. We compiled that part of the decompiled game for a PC, unmodified, and fed
it made-up materials. `tests/texp_census/` does this; every number below is from
its output.

| Set | Materials tried | Different TEV set-ups | Most GX stages |
|---|---|---|---|
| Plain: 0-1 texture, nothing added while running | 14,148, all there are | 5,585 | **6** |
| The same plus all the game adds while running: bump, up to 2 shadows, environment map, shiny colours, colour filter | 1,017,360, all | 248,457 | **12** |
| 2 textures | 5,531,904, all | 1,385,888 | **9** |
| 3 textures | 1,200,000, random | 976,252 | 12 seen |
| 4-8 textures, with some of the above | 100,000, random | 96,011 | **16** seen |
| 1-2 textures with a combiner table of their own from the model file | 100,000, random | 77,938 | **16** seen |
| 0-2 textures from a common subset, with everything added while running | 36,797,328, all | 8,432,880 | 10 |

"All" means all combinations of the flags the compiler looks at (colour source,
lit, specular, alpha source, the texture's use, colour and alpha blend mode).
Constant colours do not change the stage count unless they are plain 0 or 1; the
test uses in-between values, which is the larger case.

**The maximum is 16**, the GameCube's own limit. Nothing we tried went past it.
Some made-up materials break the game's compiler: when a formula needs more than
four colour registers it writes outside a table, repeats one stage or stops at a
check, and with many independent stages its search takes very long. Those can't be
on the disc in working form. They are counted apart: under 0.1% of the sets up to
three textures, 6.7% of the made-up combiner tables.

The sets stop at two shadows on one surface. The game has room for five, and each adds
one stage, so row two could reach 15 in a crowded scene.

So "at most 3 stages" does not hold for model materials. One lit texture with a
highlight already takes up to 6. The counts of what the disc really uses need the
model files. The census can take the flags found there, but a reader for them is not
written.

### Why stages are the wrong thing to count

The PICA has 6 stages, 3 textures and one vertex colour. A GX stage for stage
translation runs out of vertex colours first: 194,024 of the 248,457 set-ups in
row two read both lit colours, and 71,608 use extra colour registers.

## 2. The fix: read the whole material as a formula

`mat_plan` takes all stages at once, turns them into one expression and rebuilds
that for the PICA.

1. Anything made only of constants and the two lit colours moves into the vertex
   colour: `rgb = clamp(base + m0 * lit + m1 * specular)`. This ends most cases of
   "needs a second colour channel" and all the extra registers that only hold
   constants.
2. The two uses of vertex alpha are folded the same way:
   `alpha = (p0 + p1 A0)(q0 + q1 A1)`, which covers GX's `(1 - A1) A0`.
3. What is left is placed on six stages by search, using the "previous buffer"
   where a value has to wait, and constants wherever a stage has room. The buffer's start
   colour serves as one more constant, from the second stage on.
4. If a highlight still needs a colour of its own there are three ways, chosen by
   hints from the caller:
   - one highlight colour (`spec_is_scalar`): its strength travels in vertex alpha;
   - the PICA's own lighting (`spec_from_fragment_light`): fits most often, costs GPU time, and its shader is
     not written yet;
   - otherwise a second pass that adds the highlight.
5. If it does not fit one pass, the formula is cut at a product, sum, difference
   or mix, and the parts are combined by blending. Each pass says how its fog must
   be set (normal, black, white).
6. A see-through material that can't be cut in place is drawn into a second colour
   target and then put on the screen (`MF_OFFSCREEN`).
7. If nobody reads the alpha (`alpha_unused`), it is not worked out at all.

Emboss bump mapping is exact: GX's `prev + (T1 - T2) R` leaves the 0..1 range in
between, so it is rebuilt as `s = T1 + (1 - T2) - 1/2`, `m = mix(1/2, s, R)`,
`out = prev + m - 1/2`. That holds as long as the two heights differ by no more
than half; past that it clips. The height
map read at two places takes two texture units.

This is the port's only way from TEV to PICA. An earlier one, written apart from it, turned
each GX stage into one to three PICA stages and was up to 193 of 255 off on emboss. It was left out
when the two were joined: this one covers all it did with fewer stages. Its one advantage was
that a result stayed valid when constants changed; see the cost below. Its list
of the game's fixed set-ups and its 3DS test are kept, and now test `mat_plan`.

### The set-ups the game spells out itself

Particles, layers, the library's presets, shadows and emboss have fixed stages in the code.
`material_setups` plans all 26 with made-up colours, opaque and blended. Each takes one pass:

| Set-up | GX stages | PICA stages |
|---|---|---|
| Particles, kinds `80000480` and `80100480` | 3 | 3 |
| Particles, kinds `00000400` (and `00000480`, the same set-up) and `00100480` | 1, 2 | 2, 3 |
| Other particle kinds | 1-2 | 1 |
| Layers, modes 0 to 7 | 1-2 | 1, or 2 for modes 2 and 7 |
| Presets, used twice in a row | 2 | 1-3 |
| Shadow on a lit colour | 2 | 1 |
| Emboss on a lit colour | 3 | 3 |

The worst difference is 3 of 255. Emboss with heights further than half apart is up to 127 off.

### The first stage and the buffer

A PICA stage reads from the "previous buffer" what an earlier stage left there. What a stage
writes, and the colour the buffer starts with, can be read one stage later. So the first stage finds
nothing of ours in it: 0 in Azahar, and on a console we don't know.

The plans used to put a second constant there for the first stage too, and our model of the PICA let
them. Four of the 26 set-ups mix two constants by a texture in their first stage. On Dec 31, 2026 they came out up to 236
of 255 off in Azahar's software renderer. With the model put right, the same four failed on a PC by the same
numbers, and so did materials among the made-up ones. Now no plan reads the buffer in the first stage, and the simulated
3DS complains if one does.

**A cost to watch:** the constants are part of a plan. A particle whose colour changes needs a new
plan, 2 to 5 microseconds each on this PC and unmeasured on a 3DS. If a scene has hundreds of
these in a picture, plans whose constants can be swapped will be needed.

### Results

Every plan was compared with the GameCube formula on random texture and light
values (both sides are our own integer models, see "Not verified").

Opaque draws whose alpha nobody reads, share of the different set-ups. "Plain" is
with no hint about the light, "PICA light" with highlights from the PICA's own
lighting:

| Set | Hint | 1 pass | 2 passes | 3 or more | No plan | Worst difference |
|---|---|---|---|---|---|---|
| Plain, 0-1 texture | none | 50% | 50% | 0 | 0 | 4 of 255 |
| | PICA light | 100% | 0 | 0 | 0 | 5 |
| With all the game adds | none | 28% | 42% | 29% | 0.8% | 7 |
| | PICA light | 47% | 32% | 21% | 0 | 8 |
| 2 textures | none | 35% | 65% | 0 | 0 | 6 |
| | PICA light | 96% | 4% | 0 | 0 | 6 |
| 3 textures | none | 60% | 39% | 0.2% | 0.01% | 6 |
| | PICA light | 88% | 12% | 0.2% | under 0.01% | 6 |
| 4-8 textures | none | 42% | 20% | 29% | 8% | 7 |
| | PICA light | 47% | 17% | 28% | 8% | 7 |
| Own combiner table | none | 75% | 23% | 1% | 0.9% | 14 |
| | PICA light | 96% | 3% | 0.8% | 0.6% | 15 |

These are shares of what the code can build, not of what the game draws. See-through
draws need the alpha, which costs little up to three textures; with four to eight,
47% have no plan. For sets of more than 400,000 set-ups every third or fourth was
planned.

The table is from before the change in [The first stage and the buffer](#the-first-stage-and-the-buffer). The "plain" row
was measured again after it and is the same; the others weren't.

"Worst difference" leaves out the plans that finish a sum by blending. Those are
flagged, and were checked in one direction only: never darker than the GameCube.
How much brighter they come out where a highlight passes white was not measured.


Errors come from the 3DS's 8-bit steps: GX keeps 10 bits and a sign between
stages. In the pure stress test of random TEV programs (`mat_unit_test`, not real
materials), 17 of 60,000 were off by more than 16 of 255, at most 71; those stack
several times-four stages.

What a plan can't promise is in its flags: a product or a clamp now done per
vertex instead of per pixel (`MF_VERTEX_PRODUCT`, `MF_VERTEX_CLAMP`), a sum that
passes white between passes (`MF_LATE_CLAMP`: never darker than GX, can be
brighter), and multiply passes under fog (`MF_FOG_MUL`).

Not solved: materials with four or more textures whose alpha needs more than
three of them, and the handful listed as "no plan". `mat_plan` returns false with
a reason; nothing is dropped silently. The way out would be drawing part of the
formula into a texture first. It is worth writing only if the disc has such a
material.

Cost: on this PC, planning takes 7 microseconds for the middle case of 4,000
random one- and two-texture materials, 44 for the slowest hundredth and 8
milliseconds for the worst one. Plan when a model loads, and keep plans by
`mat_canonicalize`'s result. A material whose constant colours are animated has to
be planned again when they change.

## 3. The state around it

The game's layer code writes graphics registers directly, so all of this can be
read from the register stream: `mat_regs` takes the 0x61 commands and gives the
TEV, pixel, fog and warp state; `mat_lighting_from_xf` takes the light memory and
channel registers that the geometry part already collects.

| What | On the GameCube | On the 3DS | Exact? |
|---|---|---|---|
| Blending | 8 factors, add or subtract, 16 logic ops | same | yes. Logic op with a split material: refused |
| Alpha test | two compares joined | one test, or two draws that never overlap | 187 of 256 compare pairs for every reference value. The game's own uses are all one test |
| Depth | test, write, order against alpha test | same; later passes test "equal", plus the stencil where that is not enough | yes, except materials that write depth for pixels their alpha test drops (flagged) |
| No alpha in the picture | battle and field target is RGB only | factors using it become 1 or 0 | yes |
| Lit channels | up to 8 lights, 2 colours, 2 alphas | block for the vertex shader: any mix up to 15 vectors (2 per sun, 3 per highlight, 4 per lamp or spot), otherwise software | shader within 0.02 of 255 of the rule; GX itself rounds up to 3 |
| Highlights per pixel | none | PICA lighting table | within 1.3 of 255 at the game's default shininess, 3.4 at 100. Smoother than GX, which interpolates per vertex |
| Fog | 5 curves over depth | 128-step table | see below |
| Fog range adjust | corrects fog towards the screen's sides | nothing | no: the sides get a little less fog |
| Projected shadow | up to 5 maps of 384, 512 or 640 wide | 3DS target, matrix rewritten | shape yes; a lamp's shadow needs texture unit 0, so two on one surface take more passes |
| Heat haze | indirect textures | grid of shifted corners | no, approximation |

### Fog needs the w-buffer

The PICA looks fog up by the value in the depth buffer. With the ordinary depth
buffer nearly all 128 steps lie right in front of the camera:

| Near, far | Ordinary depth | W-buffer |
|---|---|---|
| 1, 1000 | up to 223 of 255 off, 57 on average | up to 6, 0.03 on average |
| 1, 30000 | up to 252, 110 on average | up to 6, 0.03 on average |

So the whole port has one depth rule, in `depth_map.h`: near is 0, far is 1, the
buffer is cleared to 1 and the game's compare functions are used as they are.
Perspective scenes store distance / far through the w-buffer. Geometry picks the
`DepthMap` of each draw and sets it, and the fog table is built from that same
`DepthMap`, so the two can't disagree. [geometry.md](geometry.md) says how 2D
layers over a scene are handled. The registers' fog kind (perspective or
orthographic) has to match the projection it is read with. No draw that breaks this was found
in the game's code, but `MatRegs::fog` does not check it.

`depth_and_fog` draws made-up scenes through both parts and follows points of
their triangles through both machines: fog within 13 of 255 at worst and 0.04 on
average, and every depth comparison came out as on the GameCube.

### The two heat-haze effects

- **Model warp** (`effects.cpp`): the model shows a copy of the screen, shifted by
  its own texture: blue moves it sideways, green up and down, 128 is rest, at most
  128 pixels divided by the distance. Here the shift is taken at the vertices.
- **Screen warp** (`layerEffect.cpp`, "distortion" layers): the particles of a move
  are drawn into a black screen, the blue channel is copied out through a slight
  blur, and the saved picture is redrawn shifted right and down by up to 127 pixels
  times the move's strength.

A PICA texture coordinate can't depend on a texture. `mat_warp` therefore draws the
particles into a small target (40x30 to 64x48) and uses each of its pixels as the
corner of a grid. With soft made-up puffs the shift is off by 0.1 to 0.2 game
pixels on average and 5 to 8 at the worst spot; with hard edges 1.3 to 1.7 and up to
75. The game's own screen fades already use a 40x30 grid of this kind. The grid
can be filled by the CPU, or the GPU can read the small target as vertex data in
its tiled order; the second way saves a wait but is an untested idea.

### Screen copies

`mat_copy_plan` gives the 3DS texture for each copy format. Grey copies (shadow
maps) need one drawing pass, because the PICA can't draw to a grey texture. The
copy filter (a slight vertical blur) is left out.

## 4. Where it meets the other parts

- **Geometry:** `mat_light.pica` replaces the line `; ---- LIGHTING ----` in
  `geo.v.pica`, with the declarations from its header. Together they are 132 of 512
  instructions and 96 of 96 vectors, by our own parser. The block wants the raw
  vertex colour in r9, so set the colour scale to 1/255 and the offset to 0. The
  lit colour must not be used as a texture coordinate source after it (`u?pos` and
  `u?nrm` both set) unless that is the finished colour.
- **Command stream:** pass every 0x61 word to `MatRegs::write`, in order. The
  geometry part's own register copy keeps one value per number, but 0xE0-0xE7 hold
  two things each (colour registers and constants).
- **Textures:** `MatTexBind` gives map, coordinate and channel order per unit.
  Swapped channels need a texture converted in that order.
- **Second colour target and shadow maps** are the renderer's to create.
- **PICA lighting for highlights** needs two more shader outputs (normal as a
  quaternion, a constant view vector). `mat_frag_spec` and its table are ready;
  that shader and the citro3d side are **not written**.

- The piece that joins textures, plans and draws is `render.cpp`: [Start-up and picture loop](graphics-start.md).

## 5. Different from the earlier research

- Model materials go to 16 stages, not 3. With one texture it is 6, or 12 with what
  the game adds.
- The game replaces part of the material compiler with its own (`GSmaterial.cpp`):
  an extra multiply stage for shiny Pokemon and colour filters, channel swaps, and
  an environment map added while running.
- A shiny Pokemon that receives a shadow loses its colour swap on the GameCube too:
  the shadow stage resets the swap table. The plan keeps that.
- There are up to five shadow maps, not one.
- The model warp is signed, the screen warp is not, and both read other channels
  than plain red and green.

## 6. Not verified

- Nothing here has run on a 3DS. In an emulator only the 26 fixed set-ups have been tried.
- The comparison is between our model of the TEV and our model of the PICA. Neither
  was checked against hardware. The PICA register values were checked against
  libctru's published list, the logic, blend and test numbers included.
- What per-vertex products and clamps look like on real models.
- Which materials, lights, fog settings and warp strengths the disc really uses.
- The light count. Seven suns fit the shader, or three lamps, or a mix; more goes to
  software.

## 7. Files

| `platform/n3ds/gx/` | What it is | Read for facts |
|---|---|---|
| `depth_map.*` | The one rule for the depth buffer, shared with geometry | Decompilation: `mtx44.c`, `GXTransform.c`; citro3d's `C3D_DepthMap`; PuebloCTR: that the w-buffer gives even fog steps on a console |
| `mat_gx.h` | A material's TEV state as plain data | Decompilation: `GXEnum.h`, `baselib/tev.cpp`, `texp.cpp` |
| `mat_pica.h` | One PICA colour stage and its register words | 3dbrew, libctru's `enums.h`: the numbers |
| `mat_plan.*` | Whole material to PICA passes | Decompilation: `baselib/mobj.cpp`, `tobj.cpp`, `texp*.cpp`, `GSmaterial.cpp`: which formulas occur. The method is ours |
| `mat_state.*` | Blending, alpha test, depth, masks, pass order | Decompilation: `baselib/state.cpp`, `mobj.cpp`, `blur.cpp`, `filter.cpp`, `video.cpp`; libctru for the numbers |
| `mat_light.*`, `mat_light.pica` | Lit channels: software, shader block, highlight table | Decompilation: `baselib/lobj.cpp`, `mobj.cpp`; 3dbrew for the table's bit layout |
| `mat_fog.*` | The fog table | Decompilation: `baselib/fog.cpp`, `GXPixel.c`; 3dbrew for the bit layout |
| `mat_warp.*` | Heat haze, screen copies, shadow matrix | Decompilation: `GSmodel/effects.cpp`, `shadow.cpp`, `GSgfxM/`, `wazaSequence.cpp`, `GStexture.cpp`, `baselib/shadow_base.cpp` |
| `mat_regs.*` | Reads the state back from the command stream | Decompilation: `GXTev.c`, `GXPixel.c`, `GXBump.c`, `gamecube.cpp`: bit positions |
| `mat_citro3d.*` | The only part that touches the 3DS | citro3d's function names |

For when a stage can read the buffer: Azahar's software renderer.

All of it was written for this port. No line comes from any of these projects.

## 8. Tests

| Test | What it does |
|---|---|
| `material_plans` | Hand cases and 60,000 random TEV programs against the GameCube formula |
| `material_setups` | The 26 set-ups the game's code spells out, planned and compared with the GameCube formula |
| `material_program`, `material_program_notices` | The 3DS program below on a PC, and that it reports a spoiled picture |
| `material_state` | Alpha test, blending, lighting (also through the shader's text), fog, warps, registers |
| `material_citro3d` | That no field gets lost on the way to citro3d, against stand-ins |
| `depth_and_fog` | Geometry and materials drawing together, as above |
| `material_registers_game_source` | Needs `XD_DECOMP` and clang. Random calls into the game's own graphics library, read back by `mat_regs` |
| `material_census_game_source` | Needs `XD_DECOMP` and clang. The game's own material compiler over all 14,148 plain materials, every one planned and drawn |

`tests/materials/n3ds/` is the same check as a 3DS program: it draws the 26 set-ups through
`mat_citro3d`, reads its own pixels back and prints the largest difference of each, then PASS or
FAIL (more than 6 of 255). `tools/build-3ds.ps1` builds it with the rest of the tree on
Windows, into `build/n3ds/material_setups.3dsx`. For a set-up that is off, the log (an emulator's, not the
screen) also has the colours of its worst tile and the stages that drew it.

The census program is built too. For the larger sets run
`build/host/material_census SET WORKERS SAMPLES` with `one`, `two`, `three`,
`many`, `custom` or `runtime`; `two` needs about 2 GB of memory and `runtime`
about 10. `CENSUS_COUNT` and `CENSUS_PLAN_MAX` set how many materials are tried
and planned. The game's source is read from the checkout outside this folder;
altered copies go to the build folder only.

## 9. Next, on the PC

1. Run `material_setups.3dsx` in Azahar again. Then try there: two passes, highlight in alpha, the fog
   table with the w-buffer, one alpha test in two draws.
2. Read the material flags of every model on the disc and run them through the
   census. That turns "possible" into "used" and shows whether the open cases
   matter.
