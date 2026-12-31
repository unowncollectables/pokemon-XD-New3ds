# Exact or fast fused math

**State:** tested on a PC. Not built for the 3DS and not used by a program yet. Nothing here
has run on a 3DS or in an emulator.

The GameCube works out `a * b + c` with one rounding. The decomp marks every place where the
game does this. The ARM11 in the 3DS has no such instruction, so each one costs either a few
more instructions (exact) or a different last digit (fast).

## Decision

Exact where the result can reach the game's rules, saves, random numbers or where anything
stands. Fast where it only reaches the screen. The choice is made per source file, in
`tools/fused_policy.tsv`. Every line is listed with its reason in `exact-math-map.tsv`.

There are 362 lines with 456 uses in 49 files: 433 single precision, 23 double.

| Subsystem | Uses | Choice | Why |
|---|---|---|---|
| Collision (`GScolsys2*`) | 13 | exact | decides where the player can stand and what a step hits |
| Walking, people and their timers, area tests, field camera | 66 | exact | positions build up over time; the camera direction steers the player |
| Particle generators, name entry screen | 24 | exact | they decide how many random numbers are drawn, and battles draw from the same sequence |
| Joint animation the game reads back | 62 | exact | lifts, cameras and scripts ask where a joint is; the exact matrix routine is also the cheaper one |
| Text layout | 3 | exact | line breaks compare against a width |
| Square roots, trainer AI | 23 | plain double | proved to give the same bits, so it costs nothing |
| Drawing: particles, fades, menus, battle camera, blending | 265 | fast | only seen |

Totals are 168 exact, 265 fast and 23 where the two are the same. The third row matters most:
the game has one random number sequence, shared by battles and by decoration. A particle that
lives one frame longer changes the next critical hit.

## How far apart they are

Measured on a PC with both forms side by side (`tests/math/test_fused.cpp`), and with ten of
the game's own functions (`tests/math/compare_with_game.sh`).

- **One operation:** at most 0.000031 for colours (0 to 1), 0.00012 for world positions.
- **Colours after rounding to 8 bits:** 0.083 % of values differ by 1.
- **Skinned vertex:** at most 0.00016 of a pixel.
- **Walking, summed every frame:** 0.001 units apart after a minute, 0.0024 after ten, 0.0042
  after an hour. It grows, which is why it stays exact.
- **Eased cameras and key-framed animation:** do not drift. They are worked out fresh each frame.
- **Turned particles:** 0.0031 units after 10 seconds.
- **Random sequence:** with fast math 47 of 20,000 one-minute emitter runs drew a different
  number of random numbers.
- **The game's functions:** exact mode equals the game's own header in every one of about 4
  million calls. Fast mode differs in 27 to 93 % of calls by tiny amounts, up to 0.48 where a
  line and a plane are nearly parallel. No hit became a miss.

## What it costs

ESTIMATES from the published ARM11 timings and compiler output (`tools/vfp11_estimate.py`).
Nothing was timed on a 3DS.

| | exact | fast |
|---|---|---|
| one operation | 28 cycles | 10 |
| matrix scaled add (`HSD_MtxScaledAdd`) | 160 with `xd_mtx_scaled_add`, 458 without | 253 |
| spline point | 138 | 82 |
| rotation matrix | 150 | 118 |
| quaternion from angles | 209 | 170 |

So exact is 1.2 to 2.5 times the cost, not about 10 times. The ARM11 does double adds as fast
as single ones; only the multiply takes one cycle more, plus the conversions.

## Conditions

- Every thread that runs game code must round to nearest. Current libctru sets that up for its
  own threads. A thread made with the raw system call may not have it.
- Exact fused math is not enough for console-identical movement. The paired-single matrix
  functions and `sin`/`cos` have to match as well. Those are not covered here.
- The square root proof holds for a starting estimate within 1/4096. The console's is within
  1/5420.

## Files

| File | What it is |
|---|---|
| `platform/n3ds/compat/game/gc_fused.h` | read in place of the game's header of that name; picks exact or fast per file |
| `platform/n3ds/compat/xd_fused` | software fused multiply-add for doubles, square root |
| `platform/n3ds/compat/xd_kernels` | matrix scaled add, exact and estimated cheaper than the fast general form |
| `tools/fused_policy.tsv` | the choice for each source file |
| `tools/fused_policy.py` | checks the list against a decomp checkout and writes the flags for CMake or make |
| `tools/vfp11_estimate.py` | adds up published ARM11 timings over compiler output |
| `docs/exact-math-map.tsv` | every line, what depends on it, the choice and why |

Put `platform/n3ds/compat` in front of the game's include folder, and build each file with the
flags from `python3 tools/fused_policy.py cmake` (or `make`). A file with no flags is exact.

In the exact modes our header reads the game's own one from the player's checkout and only
changes how doubles are fused. In fast mode it doesn't read it. Nothing of the game's header is
in this repository.

## Tests

`tools/test.sh` runs these. Those marked * need `XD_DECOMP`, clang and a Linux host.

| Test | Checked | Wrong |
|---|---|---|
| Software fused double against the PC's own | 40 million | 0 |
| Exact single form against the PC's own | 60 million | 0 |
| Square root, every normal single | 16,777,216 | 0 |
| The header's seven names, fast mode, C and C++ | 2 million cases each | 0 |
| The same, both exact modes * | 2 million cases each | 0 |
| Ten of the game's functions, exact mode against the game's own header * | about 4 million calls | 0 |
| The list of files and uses against the checkout * | 456 uses in 49 files | 0 |

## Outside sources read

Nothing was copied. Facts, names and numbers only.

| For | Read |
|---|---|
| `gc_fused.h` | the decomp's `include/game/gc_fused.h`, for the seven names and where it asks for a fused double, and every file in the map |
| `xd_fused.c`, `test_sqrt.c` | the well-known method of rounding to odd, written from general knowledge; Aurora's square-root estimate table, to measure its error in a scratch test that is not included |
| `xd_matrix.c` | [its own list](graphics-start.md) |
| `xd_kernels.c` | the decomp's `mtx_base.cpp`, for what the function has to return |
| `vfp11_estimate.py` | ARM DDI 0274 (VFP11 manual) and GCC's `vfp11.md`, for the timings |
| `exact-math-map.tsv` | the decomp's sources; it names files, functions and lines and quotes none |

## Not verified

No run on ARM hardware or an emulator, no build with devkitARM, and no run of the whole game
in either mode.
