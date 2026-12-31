#!/usr/bin/env python3
"""Test the conversion of the game's data tables. All data is made up.

    table_tests.py --program FILE   every test of a program that is already built
    table_tests.py --others DIR     the same tests as a 32-bit program, and the
                                    ARM11 compile of the converter
    table_tests.py --decomp DIR --work DIR
                                    with the game's own code: compares each row
                                    description with the game's structures, then
                                    lets the game's functions read converted tables

The last form takes the game files that system/game_source/run_game_tests.py
has compiled into the work folder.
"""
import argparse, os, shutil, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SYSTEM = os.path.join(os.path.dirname(HERE), "system")
sys.path.insert(0, SYSTEM)
import run_tests  # noqa: E402

OURS = ["module_maker.c", "fill.c", "variables.c", "test_tables.c"]
FROM_SYSTEM = ["test_main.c", "fake_disc.c", "host_virtual.c", "bare32.c"]
system_layer = run_tests.layer


def layer():
    return system_layer() + [os.path.join(run_tests.LAYER, "tables", "xd_tables.c")]


def others(work):
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    sources = layer() + [os.path.join(HERE, f) for f in OURS] + [os.path.join(SYSTEM, f) for f in FROM_SYSTEM]
    exe = run_tests.build("32-bit", shutil.which("gcc") or shutil.which("clang"), [
        "-m32", "-O2", "-DBARE32", "-ffreestanding", "-fno-pic", "-no-pie", "-fno-stack-protector", "-U_FORTIFY_SOURCE",
        "-fno-tree-loop-distribute-patterns", "-nostdlib", "-static", *run_tests.bare_headers(work)], sources,
        os.path.join(work, "32-bit"))
    bad = 1 if exe is None else run_tests.run_all("32-bit", exe)
    if shutil.which("clang"):
        run_tests.layer = lambda: layer()[-1:]
        bad += run_tests.arm_compile(work)
    else:
        print("ARM11: NOT RUN, it needs clang")
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for a in ("--program", "--others", "--decomp", "--work"):
        ap.add_argument(a)
    o = ap.parse_args()
    if o.program:
        return run_tests.run_all(os.path.basename(o.program), o.program)
    if o.others:
        return others(o.others)
    if not (o.decomp and o.work):
        ap.error("nothing to do")
    import game_part
    return game_part.run(o.decomp, o.work)


if __name__ == "__main__":
    sys.exit(1 if main() else 0)
