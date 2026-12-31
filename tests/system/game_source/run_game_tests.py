#!/usr/bin/env python3
"""Run parts of the game's own code on this system layer, in a 32-bit process.

    run_game_tests.py --work DIR --decomp DIR --gx DIR [--align]
                                compile the game's files into the work folder
    run_game_tests.py --work DIR [--align]
                                link them with the layer and run the tests

DIR after --decomp is a checkout of Pokemon-XD-Decomp outside this repository.
It is copied to the work folder, and tools/fix_32bit.py, fix_unaligned.py,
fix_movies.py and fix_drawing.py run on the copy. All of the game's portable files are linked into one x86 test
program together with the layer. Everything that belongs to other parts of the
port (graphics, sound, matrix math) is linked as a function that stops with its
own name, so a test can only pass on code that really ran. No disc, no game
data: the tests bring their own made-up files. --align, given both times, also
lists reads and writes at unaligned addresses.

What it shows: the game's thread, file, controller and save code work with this
layer when pointers have 4 bytes. What it does not: anything about ARM or a 3DS.
"""
import argparse, glob, os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import game_program  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("--work", required=True)
ap.add_argument("--decomp")
ap.add_argument("--gx")
ap.add_argument("--align", action="store_true")
o = ap.parse_args()
if o.decomp:
    game_program.compile_game(o.decomp, o.gx, o.work, o.align)
    sys.exit(0)
exe = game_program.link(sorted(glob.glob(os.path.join(HERE, "*.c*"))), game_program.game_objects(o.work),
                        os.path.join(o.work, "system-test"))
failed = game_program.run_tests.run_all("game", exe)
if o.align:
    seen = set()
    for t in subprocess.run([exe], capture_output=True, text=True).stdout.split():
        r = subprocess.run([exe, t], capture_output=True, text=True, timeout=30)
        seen |= {x.split("/src/")[-1] for x in (r.stdout + r.stderr).splitlines() if x.startswith("unaligned: ")}
    print(f"{len(seen)} places in the game used an unaligned address:")
    print("\n".join("  " + x for x in sorted(seen)))
sys.exit(1 if failed else 0)
