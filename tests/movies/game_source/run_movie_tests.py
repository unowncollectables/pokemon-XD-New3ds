#!/usr/bin/env python3
"""Play our own films with the game's own movie player, in a 32-bit process.

    run_movie_tests.py --work DIR

DIR is the folder with the game files that system/game_source/run_game_tests.py has
compiled, after tools/fix_movies.py changed its copy of the player. They are linked with
the system layer and this decoder. What belongs to the graphics and sound parts is a small
stand-in in movie_game.cpp, or stops with its name. No disc and no game data:
make_disc.c makes the films and the archive round them.
"""
import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
LAYER = os.path.normpath(os.path.join(HERE, "..", "..", "..", "platform", "n3ds"))
MOVIE = os.path.join(LAYER, "movie")
sys.path.insert(0, os.path.join(HERE, "..", "..", "system", "game_source"))
import game_program  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("--work", required=True)
o = ap.parse_args()
discs = os.path.abspath(os.path.join(o.work, "movie-discs"))
os.makedirs(discs, exist_ok=True)

# The films: name, width, height, frames, rate, channels, frequency, tracks
FILMS = [("stereo", 160, 112, 24, 29.97, 2, 32000, 2), ("silent", 160, 112, 24, 29.97, 0, 0, 0),
         ("mono", 96, 64, 20, 14.985, 1, 22050, 1), ("large", 640, 480, 5, 29.97, 2, 48000, 1)]
maker = os.path.join(discs, "make_disc")
subprocess.check_call(["gcc", "-std=gnu11", "-O2", os.path.join(HERE, "make_disc.c"),
                       os.path.join(HERE, "..", "make_movie.c"), "-lm", "-o", maker])
listing = os.path.join(discs, "discs.S")
with open(listing, "w") as f:
    f.write(".section .rodata\n")
    for name, *options in FILMS:
        folder = os.path.join(discs, name)
        os.makedirs(folder, exist_ok=True)
        subprocess.check_call([maker, folder, *map(str, options)])
        for part in ("boot.bin", "fst.bin", "main.dol", "gsfsys.toc", "movie.fsys"):
            label = name + "_" + {"main.dol": "dol", "gsfsys.toc": "toc", "movie.fsys": "fsys"}.get(part, part[:-4])
            f.write(f'.balign 4\n.globl {label}, {label}_end\n{label}: .incbin "{folder}/{part}"\n{label}_end:\n')
    f.write('.section .note.GNU-stack,"",@progbits\n')

ours = [os.path.join(MOVIE, f) for f in ("xd_thp_file.c", "xd_thp_picture.c", "xd_thp_sound.c", "xd_movie_game.c",
                                         "xd_movie_screen.c", "xd_movie_draw.c")]
ours += [os.path.join(LAYER, "audio", "xd_adpcm.c"), os.path.join(HERE, "movie_game.cpp"), listing]
exe = game_program.link(ours, game_program.game_objects(o.work), os.path.join(o.work, "movies-test"),
                        [os.path.join(LAYER, d) for d in ("audio", "compat", "movie")])
sys.exit(1 if game_program.run_tests.run_all("movies", exe) else 0)
