"""Builds a 32-bit x86 test program out of the game's own files and ours."""
import glob, os, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
TESTS = os.path.dirname(HERE)
TOOLS = os.path.join(TESTS, "..", "..", "tools")
sys.path.insert(0, TESTS)
import run_tests  # noqa: E402

FLAGS = ["-m32", "-O2", "-DBARE32", "-fno-pic", "-fno-stack-protector", "-fno-tree-loop-distribute-patterns",
         "-U_FORTIFY_SOURCE", "-g0"]
GCC = subprocess.check_output(["gcc", "-dumpversion"], text=True).strip().split(".")[0]


def compile_game(decomp, gx, work, align=False):
    """Leaves in the work folder: changed-source, the parts of the checkout that
    are needed after the four fix tools; objects, its files with debug information."""
    shutil.rmtree(work, ignore_errors=True)
    copy = os.path.join(work, "changed-source")
    for part in ("src/game", "include"):
        shutil.copytree(os.path.join(decomp, part), os.path.join(copy, part))
    shutil.copy(os.path.join(decomp, "configure.py"), copy)
    for fix in ("fix_32bit.py", "fix_unaligned.py", "fix_movies.py", "fix_drawing.py"):
        subprocess.check_call([sys.executable, os.path.join(TOOLS, fix), copy])
    subprocess.check_call([sys.executable, os.path.join(HERE, "compile_game.py"), "--decomp", copy, "--gx", gx,
                           "--out", os.path.join(work, "objects"), "--gcc", "--", "-fno-pic", "-fno-stack-protector",
                           "-fno-threadsafe-statics", "-I" + os.path.join(run_tests.LAYER, "movie"), "-g", "-gdwarf-4", "-fno-eliminate-unused-debug-types",
                           *(["-fsanitize=alignment"] if align else [])])


def game_objects(work):
    found = sorted(glob.glob(os.path.join(work, "objects", "*.o")))
    if not found:
        sys.exit(f"{work} holds no compiled game files; run_game_tests.py --decomp makes them")
    return found


def names(files):
    have, want = set(), set()
    for line in subprocess.run(["nm", *files], capture_output=True, text=True).stdout.splitlines():
        t = line.split()
        if len(t) >= 2 and t[-2] in "Uw":
            want.add(t[-1])
        elif len(t) >= 2 and len(t[-2]) == 1 and t[-2] not in "UwaN" and (t[-2].isupper() or t[-2] in "vu"):
            have.add(t[-1])
    return have, want


def link(sources, game, out, include=()):
    """The system layer, the small C library, `sources` and the game's files as one
    program. Names of other parts (graphics, sound, math) become functions that
    stop with their name; the list goes to other_parts.txt."""
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    sources = run_tests.layer() + [os.path.join(run_tests.LAYER, "tables", "xd_tables.c")] + [
        os.path.join(TESTS, f) for f in ("bare32.c", "bare32_main.c", "fake_disc.c", "host_virtual.c")] + list(sources)
    headers = [*run_tests.bare_headers(out), *("-I" + d for d in (os.path.join(run_tests.LAYER, "include"), TESTS, *include))]

    def one(src):
        obj = os.path.join(out, os.path.basename(src) + ".o")
        if src.endswith(".cpp"):
            kind = ["g++", "-std=gnu++20", "-fno-exceptions", "-fno-rtti",
                    "-isystem", "/usr/include/x86_64-linux-gnu/c++/" + GCC]
        else:
            kind = ["gcc"] + ([] if src.endswith((".s", ".S")) else ["-std=gnu11", "-ffreestanding"])
        r = subprocess.run([*kind, "-Wall", *FLAGS, *headers, "-c", src, "-o", obj], capture_output=True, text=True)
        if r.returncode:
            sys.exit(r.stderr[:3000])
        return obj

    with ThreadPoolExecutor() as ex:
        ours = list(ex.map(one, sources))
    h1, w1 = names(ours)
    h2, w2 = names(game)
    # The address list may be missing: the layer looks for it itself.
    lost = sorted((w1 | w2) - h1 - h2 - {"_GLOBAL_OFFSET_TABLE_", "__init_array_start", "__init_array_end",
                                         "xd_dol_map", "xd_dol_map_count"})
    open(os.path.join(out, "other_parts.txt"), "w").write("\n".join(lost) + "\n")
    stub = os.path.join(out, "stubs.s")
    with open(stub, "w") as f:
        for i, n in enumerate(lost):
            if n == "xd_pipe":  # a full ring: the first byte ends in xd_pipe_turn, which stops
                f.write('.data\n.globl xd_pipe\nxd_pipe: .long 0, 0\n')
                continue
            f.write(f'.section .rodata\nn{i}: .asciz "{n}"\n.text\n.globl "{n}"\n"{n}": pushl $n{i}\n call t_not_ours\n')
        f.write('.section .note.GNU-stack,"",@progbits\n')
    subprocess.check_call(["gcc", "-m32", "-c", stub, "-o", stub + ".o"])
    exe = os.path.join(out, "program")
    # Our own objects come first: where a test replaces a function of the game,
    # the linker takes the first one it meets.
    r = subprocess.run(["gcc", "-m32", "-static", "-nostdlib", "-no-pie", "-Wl,--allow-multiple-definition", *ours, *game,
                        stub + ".o", "-o", exe], capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stderr[-3000:])
    print(f"{len(game)} game files linked, {len(lost)} names of other parts stop when called")
    print("replaced by the tests:", ", ".join(sorted(h1 & h2)))
    sys.stdout.flush()
    return exe
