"""The half of the tests that runs with the game's own code; see table_tests.py."""
import os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SYSTEM = os.path.join(os.path.dirname(HERE), "system")
TOOLS = os.path.join(HERE, "..", "..", "tools")
sys.path.insert(0, os.path.join(SYSTEM, "game_source"))
import check_layouts, find_getters, game_program, run_tests  # noqa: E401,E402


def run(decomp, work):
    game = game_program.game_objects(work)
    source = os.path.join(work, "changed-source", "src")
    made = os.path.join(work, "tables-made")
    os.makedirs(made, exist_ok=True)
    bad = check_layouts.run(game)

    # The address list a real build makes, so that the made-up modules can fill
    # in the game's variables at their true places.
    nm, dol_map = os.path.join(made, "nm.txt"), os.path.join(made, "dol_map.s")
    open(nm, "w").write(subprocess.run(["nm", *game], capture_output=True, text=True).stdout)
    subprocess.check_call([sys.executable, os.path.join(TOOLS, "gen_dol_map.py"), "--symbols",
                           os.path.join(decomp, "config/GXXE01/symbols.txt"), "--source", source, "--nm", nm,
                           "--out", dol_map])
    getters = os.path.join(made, "getters.c")
    find_getters.write(game, source, getters)
    sources = [os.path.join(HERE, f) for f in ("module_maker.c", "fill.c", "game_readers.cpp")] + [getters, dol_map]
    exe = game_program.link(sources, game, os.path.join(work, "tables-test"), include=[HERE])
    return bad + run_tests.run_all("game", exe)
