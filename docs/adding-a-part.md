# How parts are added

The port is one source tree with one build, so a new part joins what is already
on `main` rather than living beside it.

1. **Own code only.** List the outside sources that were read for facts, such as
   hardware documentation, in the part's notes. Compare the new files with those
   sources and leave out anything that was copied.
2. **One version of everything.** If two parts define the same type, constant or
   helper, keep one and make both use it.
3. **One build.** Add the files to the root `CMakeLists.txt`, with their tests.
4. **All tests.** Run `tools/test.sh`. A failing test is fixed, never removed or
   skipped.
5. **Honest state.** Update the table in the README. Say where a part has been
   tested: on a PC, in an emulator or on a console.

## Where things go

| Path | Contents |
| --- | --- |
| `platform/n3ds/<part>/` | Code for one part of the 3DS side |
| `platform/n3ds/gx/` | Turning the GameCube's graphics commands into 3DS ones |
| `platform/n3ds/include/` | The console's own headers as this port declares them, for the game's files and the system layer |
| `platform/n3ds/compat/` | What the game's own files are built with in place of the console's |
| `tests/<part>/` | PC tests for that part, using made-up data |
| `docs/` | One page of notes for each part |
| `tools/` | Scripts for building and checking |
| `build/` | Build output, never committed |

`platform/n3ds/gx/tev_state`, `tev_lower` and `tev_citro3d`,
`docs/tev-mapping.md` and `tools/build-tev-test.ps1` are kept free for the
colour-mixing code. It is written but hasn't been added here yet.
