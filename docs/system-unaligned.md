# Unaligned data on ARM11

The GameCube reads 2 and 4 byte values at any address. ARM11 does this for single integers when the system switches it on. It never does it for `vldr`/`vstr` (floats), `ldm`/`stm` or `ldrd`/`strd`, and the compiler chooses those freely for any address it believes is a multiple of 4. Then the program stops.

`os/ctr/main_ctr.c` checks the first part at start-up. That integers at odd addresses work in a 3DS program is expected, not yet seen here.

## How the places were found

1. All 517 files compiled for 32-bit with `-Wcast-align=strict`: 1,541 casts to a type that wants more alignment. Most are the game's own work buffers from its heap, which are aligned.
2. The ARM11 machine code of those lines: 41 use an instruction that cannot take an unaligned address. Each was looked at.
3. The game tests with an alignment check on every access (`run_game_tests.py --align`): one place before the fixes, none after.

A cast from `void*` gives no warning and the tests reach only part of the game, so this list can be incomplete.

## Fixed by `tools/fix_unaligned.py`

| Reader | Why the address is odd | Risk | Fix |
|---|---|---|---|
| Loading a saved area, `floorManager.cpp` | The area's state is stored right after the script's state, whose length depends on the texts in it. People, camera and collision state are then read from there, with float and multi-register loads. | **Stops the game**, only for some saves | Copy the state to an aligned block first |
| Dialogue text, `GSmsg.cpp`, 5 places | A control code is 2 bytes plus a 1 byte number, so the text after it is at an odd address | Integers only | Read and write as "any address" |
| Particle lists, `peParticle.cpp`, `peDistortion.cpp`, `peParticleStrip.cpp`, 8 places | Indices follow a 3 byte command, so always odd | Integers only | Same |
| Save file name check, `memcard.cpp`, 6 places | The 4 and 2 letter texts it compares with are placed anywhere by the compiler | Integers only | Same |

For the integer cases the change does not alter what the compiler emits today. It stops a later compiler from joining two of them into an instruction that fails.

## Read and found safe

- Everything that goes through the decomp's big-endian helpers (`gc_rd16`, `gc_rd32`, `gc_rdf32`): one byte at a time.
- Joint animation (`fobj.cpp`) and the particle programs (`psinterpret.cpp`): floats are put together from bytes.
- Display list walking in `dl.cpp`: counts are read from bytes.
- People state kept in memory while changing areas: the block is aligned.
- GBA Pokemon data (`gbaPokemon.cpp`, uses `ldm`): never reached, since the port has no link cable.
- Card, disc, DOL and module code in this layer: bytes only. Tested at odd addresses.

## Depends on the player's files

Model shapes (`shapeRender.cpp`), bounding boxes (`GSbound.cpp`), splines and lens flares read floats at offsets that the file itself gives. The files start aligned; whether every offset in them is a multiple of 4 needs the disc. A first run with the real files can check it: build with `-fsanitize=alignment` as `--align` does.

## For the graphics part

Vertices inside display lists follow a 3 byte header and can stand anywhere, floats included. Read them through bytes or `memcpy`, never through a `float*`.
