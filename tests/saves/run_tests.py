#!/usr/bin/env python3
"""Build the save conversion, its tests and its PC tool, and run them.

    python3 tests/saves/run_tests.py

Needs gcc or clang on Linux; what a missing one leaves out is said. All saves
are made up.
"""
import os, shutil, struct, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
TREE = os.path.join(HERE, "..", "..")
OURS = os.path.join(TREE, "platform", "n3ds")
TABLES = "0x0736C588u"
SAN = ["-g", "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
WARN = ["-std=c11", "-Wall", "-Wextra", "-Werror"]
bad = 0


def run(*cmd):
    return subprocess.run([str(c) for c in cmd], capture_output=True, text=True)


def check(ok, what):
    global bad
    if not ok:
        bad += 1
        print("FAILED:", what)


def ours(*names):
    return [os.path.join(OURS, "card", n + ".c") for n in names]


def unit_test(tmp, number, name, cc, flags):
    """Returns a line to print, and what went wrong or None."""
    if not shutil.which(cc):
        return f"{name}: no {cc} here, left out", None
    exe = os.path.join(tmp, f"unit{number}")
    if "-m32" in flags:
        probe = os.path.join(tmp, "probe.c")
        with open(probe, "w") as f:
            f.write("#include <stdio.h>\nint main(void) { return 0; }\n")
        if run(cc, *flags, probe, "-o", exe).returncode:
            return f"{name}: no 32-bit C library here, left out", None
    r = run(cc, *WARN, *flags, "-DTABLES=" + TABLES, "-I" + os.path.join(OURS, "card"), os.path.join(HERE, "test_save.c"),
            *ours("xd_save", "xd_save_map", "xd_save_card"), "-o", exe)
    if r.returncode:
        return f"{name}: does not build", name + " does not build\n" + r.stderr[:2000]
    r = run(exe)
    last = r.stdout.strip().splitlines()[-1] if r.stdout else "no answer"
    return f"{name}: {last}", name + "\n" + (r.stdout + r.stderr)[-3000:] if r.returncode else None


def unit_tests(tmp):
    builds = [("gcc, checked", "gcc", SAN), ("gcc -O2", "gcc", ["-O2"]), ("gcc -O2, 32 bits", "gcc", ["-O2", "-m32"]),
              ("clang -O0", "clang", ["-O0"]), ("clang -O3", "clang", ["-O3"])]
    with ThreadPoolExecutor() as ex:
        for line, wrong in ex.map(lambda b: unit_test(tmp, b[0], *b[1]), enumerate(builds)):
            print(line)
            check(wrong is None, wrong)


def the_tool(tmp):
    global bad
    before, checks = bad, 0
    inc = ["-I" + os.path.join(OURS, "include"), "-I" + os.path.join(OURS, "card"), "-I" + HERE]
    fs = os.path.join(OURS, "card", "card_fs.c")
    tool, maker = os.path.join(tmp, "xd_saveconv"), os.path.join(tmp, "make_files")
    warn = ["-std=gnu11", "-Wall", "-Wextra", "-Werror"]
    r = run("gcc", *warn, *SAN, *inc, os.path.join(TREE, "tools", "xd_saveconv.c"), *ours("xd_save", "xd_save_map"), fs, "-o", tool)
    check(r.returncode == 0, "the tool does not build\n" + r.stderr[:2000])
    r2 = run("gcc", *warn, *SAN, *inc, os.path.join(HERE, "make_files.c"), *ours("xd_save_map"), fs, "-o", maker)
    check(r2.returncode == 0, "make_files does not build\n" + r2.stderr[:2000])
    if r.returncode or r2.returncode:
        return
    d = os.path.join(tmp, "files")
    os.mkdir(d)
    check(run(maker, d).returncode == 0, "make_files")
    inputs = {n: open(os.path.join(d, n), "rb").read() for n in os.listdir(d)}
    p = lambda n: os.path.join(d, n)
    data = lambda n: open(p(n), "rb").read() if os.path.exists(p(n)) else b""

    def works(what, *cmd, says=()):
        nonlocal checks
        checks += 1
        r = run(tool, *cmd)
        check(r.returncode == 0 and not r.stderr and all(s in r.stdout for s in says), f"{what}: {r.returncode} {r.stdout}{r.stderr}"[:2000])

    def refuses(what, reason, *cmd):
        nonlocal checks
        checks += 1
        r = run(tool, *cmd)
        made = [n for n in os.listdir(d) if n not in inputs and n not in known]
        check(r.returncode == 1 and reason in r.stderr and "Nothing was written" in r.stderr and not made,
              f"{what}: {r.returncode} {r.stderr} {made}"[:2000])

    def same(what, a, b):
        nonlocal checks
        checks += 1
        check(a == b and len(a) > 0, what)

    def file_on_card(card, game, name):  # its own reading of the card's format
        copies = []
        for block in (1, 2):
            c = card[block * 0x2000:][:0x2000]
            words = struct.unpack(">4094H", c[:0x1FFC])
            s = sum(words) & 0xFFFF
            t = sum(w ^ 0xFFFF for w in words) & 0xFFFF
            good = struct.unpack(">2H", c[0x1FFC:]) == (0 if s == 0xFFFF else s, 0 if t == 0xFFFF else t)
            copies.append((good, struct.unpack(">h", c[0x1FFA:0x1FFC])[0], c))
        maps = []
        for block in (3, 4):
            c = card[block * 0x2000:][:0x2000]
            words = struct.unpack(">4094H", c[4:])
            s, t = sum(words) & 0xFFFF, sum(w ^ 0xFFFF for w in words) & 0xFFFF
            good = struct.unpack(">2H", c[:4]) == (0 if s == 0xFFFF else s, 0 if t == 0xFFFF else t)
            maps.append((good, struct.unpack(">h", c[4:6])[0], c))
        if not all(c[0] for c in copies + maps):
            return None
        directory, blocks = max(copies)[2], struct.unpack(">4096H", max(maps)[2])
        for i in range(127):
            e = directory[64 * i:][:64]
            if e[:4] == game and e[8:40].rstrip(b"\0") == name:
                b, out, chain = struct.unpack(">H", e[0x36:0x38])[0], b"", []
                while b != 0xFFFF:
                    chain.append(b)
                    out += card[b * 0x2000:][:0x2000]
                    b = blocks[b]
                return e, out, chain
        return None

    known = set()
    def out(n):
        known.add(n)
        return p(n)

    # what is in it
    works("info", "info", p("console.gci"), says=["slot 1: save number 40, whole, GameCube", "would load slot 2", '"NEWER", 1001 in money, saved 41'])
    works("info port", "info", p("port.gci"), says=["the port's byte order", '"NEWER"'])
    works("info card", "info", p("console.raw"), says=['"NEWER"'])
    works("info damaged", "info", p("one_damaged.gci"), says=["slot 2: damaged", "would load slot 1", '"OLDER", 1000 in money'])
    works("info, repairable card", "info", p("one_bad_copy.raw"), says=['"NEWER"'])
    works("info strange", "info", p("strange.gci"), says=["slot 2: save number 41 cannot be converted", "unknown start"])

    # there and back. port.gci and console.gci are made separately from the same numbers.
    works("to port", "port", p("console.gci"), out("a.gci"))
    works("and back", "console", p("a.gci"), out("b.gci"))
    same("back to the same bytes", data("b.gci"), inputs["console.gci"])
    works("port's to console", "console", p("port.gci"), out("c.gci"))
    works("and back", "port", p("c.gci"), out("d.gci"))
    same("back to the same bytes", data("d.gci"), inputs["port.gci"])
    works("already right", "console", p("console.gci"), out("e.gci"))
    same("already right", data("e.gci"), inputs["console.gci"])
    same("directory entry kept", data("a.gci")[:64], inputs["console.gci"][:64])
    works("one good slot is enough", "port", p("one_damaged.gci"), out("f.gci"), says=["slot 2: damaged"])

    # whole cards
    works("card to port", "port", p("console.raw"), out("a.raw"))
    works("and back", "console", p("a.raw"), out("b.raw"))
    same("card back to the same bytes", data("b.raw"), inputs["console.raw"])
    same("only the save's blocks change", data("a.raw")[:0xA000], inputs["console.raw"][:0xA000])
    works("export", "export", p("console.raw"), out("g.gci"))
    e, body, chain = file_on_card(inputs["console.raw"], b"GXXE", b"PokemonXD")
    same("export is entry and data", data("g.gci"), e + body)
    check(chain != list(range(chain[0], chain[0] + 43)), "the test's save should lie in pieces")
    same("export holds the save", body, inputs["console.gci"][64:])
    works("export from the port's order", "export", p("port.raw"), out("h.gci"))
    same("export converts", data("h.gci")[64:], data("c.gci")[64:])
    for card in ("empty.raw", "used.raw"):
        for save in ("console.gci", "port.gci"):
            n = out(f"import-{card}-{save}.raw")
            works("import", "import", p(save), p(card), n)
            found = file_on_card(open(n, "rb").read(), b"GXXE", b"PokemonXD")
            checks += 1
            check(found is not None and found[1] == (inputs["console.gci"] if save == "console.gci" else data("c.gci"))[64:]
                  and found[0][:0x36] == inputs[save][:0x36] and found[0][0x38:] == inputs[save][0x38:64], f"import {save} into {card}")
            if card == "used.raw":
                for g, name in ((b"GAAE", b"first"), (b"GCCE", b"third"), (b"GDDE", b"fourth")):
                    same("other files stay", file_on_card(open(n, "rb").read(), g, name), file_on_card(inputs[card], g, name))
            works("info after import", "info", n, says=['"NEWER"'])

    # refusals: nothing written, nothing changed
    n = p("no.out")
    refuses("Europe", "European or Japanese", "port", p("europe.gci"), n)
    refuses("Japan", "European or Japanese", "port", p("japan.gci"), n)
    refuses("Europe on a card", "only the American", "port", p("europe.raw"), n)
    refuses("another game", "not a save of Pokemon XD", "port", p("other.gci"), n)
    refuses("cut off", "cut off", "port", p("short.gci"), n)
    refuses("empty file", "neither", "port", p("nothing.gci"), n)
    refuses("30 bytes", "neither", "port", p("start.gci"), n)
    refuses("both damaged", "cannot be converted safely", "port", p("both_damaged.gci"), n)
    refuses("strange room", "cannot be converted safely", "port", p("strange.gci"), n)
    refuses("no save there", "no save of Pokemon XD", "port", p("used.raw"), n)
    refuses("bad card", "damaged", "port", p("bad.raw"), n)
    refuses("missing file", "No such file", "port", p("nowhere.gci"), n)
    refuses("output exists", "exists already", "port", p("console.gci"), p("console.gci"))
    refuses("output exists", "exists already", "port", p("console.gci"), p("port.gci"))
    refuses("output nowhere", "No such file", "port", p("console.gci"), p("no/such/place.gci"))
    refuses("import over a save", "has a save", "import", p("console.gci"), p("console.raw"), n)
    refuses("import, full", "full", "import", p("console.gci"), p("full.raw"), n)
    refuses("import, 127 files", "full", "import", p("console.gci"), p("many.raw"), n)
    refuses("import from a card", "not a .gci", "import", p("console.raw"), p("empty.raw"), n)
    refuses("import into a gci", "not a whole", "import", p("console.gci"), p("port.gci"), n)
    refuses("export from a gci", "not a whole", "export", p("console.gci"), n)
    if os.path.exists("/dev/full"):
        r = run(tool, "port", p("console.gci"), "/dev/full")
        checks += 1
        check(r.returncode == 1, "a full disk")
    for name, was in inputs.items():
        same("input untouched: " + name, data(name) or b"-", was or b"-")
    print(f"tool: {checks} checks, {bad - before} failed")


def main():
    tmp = tempfile.mkdtemp()
    unit_tests(tmp)
    the_tool(tmp)
    shutil.rmtree(tmp)
    print("all good" if not bad else f"{bad} problem(s)")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
