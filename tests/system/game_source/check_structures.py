#!/usr/bin/env python3
"""Compare the game's structures in this build with the GameCube's.

    check_structures.py --work DIR --decomp DIR

Many of the game's files describe a structure twice: as the GameCube has it, and for a PC,
where a pointer takes 8 bytes. The 3DS's pointers take 4 bytes, like the GameCube's, so a
structure meant for a PC can come out with its parts in other places there, or too small for
what another file puts into it. Nothing else notices that: the program just overwrites what
stands behind. tools/fix_32bit.py corrects such spots; this looks for more.

Every file of the game is taken with the GameCube's half of its descriptions. The functions'
bodies are cut out, so that only the structures are left, and a 32-bit compiler writes down
where everything is. That is held against the files of this build, which
run_game_tests.py --decomp has left in the work folder. Errors are a part at another
offset, a part of another size (unless it is only padding), and a structure smaller than the
GameCube's. What is different on purpose is in DIFFERENT, with the reason.

What it does not see: numbers written into the code itself, and parts with another name in
each half.
"""
import argparse, collections, glob, os, re, shutil, subprocess, sys
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, "..", "..", "..", "tools"), os.path.join(HERE, "..", "..", "tables")]
import game_files  # noqa: E402
from dwarf_layout import Unit  # noqa: E402

SYSTEM = "the system layer has its own, in platform/n3ds/include"
VIEW = "begins at the part it is used for; the GameCube's counts from the layer's beginning"
DIFFERENT = {
    "OSContext": SYSTEM, "OSThread": SYSTEM, "OSMutex": SYSTEM, "OSAlarm": SYSTEM, "DVDFileInfo": SYSTEM,
    "GSDVDWork": "has a DVDFileInfo in it",
    "GSgfxLayerTgenView": VIEW, "GSgfxLayerChans": VIEW,
    "TigaChankView": "a class with virtual functions, which the GameCube's compiler lays out another way",
    "ArchiveBuf": "32 more bytes before the data, in every place that uses it",
    "SpriteBody": "its first pointer has a name of its own",
    "GSgfxTex": "the GameCube's half names 8 of the 12 bytes of its last part",
    "WsFightEffCmd": "not used by any code",
}
PADDING = re.compile(r"_?(pad|unk|gap|reserved)", re.I)
TOKEN = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|\w+|[^\S\n]+|.|\n', re.S)
KINDS = {"struct", "class", "union", "enum"}


def without_bodies(text):
    """The declarations of a preprocessed file: functions lose their bodies, variables their values."""
    tokens, out, head, i = TOKEN.findall(text), [], [], 0

    def skip(i):
        depth, lines = 0, 0
        while i < len(tokens):
            depth += (tokens[i] == "{") - (tokens[i] == "}")
            lines += tokens[i] == "\n"
            i += 1
            if not depth:
                break
        return i, "\n" * lines

    while i < len(tokens):
        t = tokens[i]
        if t == "{":
            h = [x for x in head if x.strip()]
            if h and (h[-1] == "=" or ("=" in h and "operator" not in h and ")" not in h)):
                i, lines = skip(i)
                out.append("{}" + lines)
                continue
            if ")" in h and (not KINDS & set(h) or h[-1] in (")", "const", "volatile", "throw")):
                # A constructor's list of values goes too.
                before = ""
                for k, x in enumerate(head):
                    if x == ":" and before == ")" and head[k + 1:k + 2] != [":"]:
                        del out[k - len(head):]
                        break
                    before = x if x.strip() else before
                i, lines = skip(i)
                out.append(";" + lines)
                head = []
                continue
        head = [] if t in "{};" else head + [t]
        out.append(t)
        i += 1
    return "".join(out)


def for_gamecube(f, decomp, out, empty):
    """The object file with the GameCube's structures of one file, or what the compiler said."""
    source, cxx = os.path.join(decomp, "src", f["source"]), f["cxx"]
    folders = ([os.path.join(decomp, "include", "hsd_ref")] if f["hsd"] else []) + [
        os.path.join(decomp, "include"), os.path.join(decomp, "include", "libc"), os.path.dirname(source),
        os.path.join(decomp, "src"), empty]
    r = subprocess.run(["gcc", "-m32", "-w", "-nostdinc", "-undef", "-D__MWERKS__=0x2405", "-D__PPCGEKKO__", "-DNDEBUG=1", "-DVERSION=0",
                        "-D__option(x)=0", "-D__declspec(x)=", "-Dasm=", "-Dregister=", *(["-D__cplusplus=199711L"] if cxx else []),
                        *("-I" + d for d in folders), "-E", "-x", "c", source], capture_output=True, text=True, errors="replace")
    if r.returncode:
        return f["source"], None, r.stderr
    text = without_bodies(r.stdout)
    text = re.sub(r":\s*\(*0x[8cC][0-9A-F]{3}[^;{},]*;", ";", text)  # variables at a fixed address
    text = re.sub(r"^\s*extern [^(){}\n]*;", "", text, flags=re.M)  # no variables, only what they are made of
    text = re.sub(r"\[\]\s*;", "[1];", text)
    text = re.sub(r"^.*_rows_check\[.*$|static_assert\s*\(.*?\)\s*;", "", text, flags=re.M)
    text = re.sub(r"^[^\n]*\b(sinf|cosf|tanf|acosf|asinf|atan2f|powf|fabsf|sqrtf)\s*\([^)]*\)[^{}\n]*;", "", text, flags=re.M)
    name = os.path.join(out, f["source"].replace("/", "__") + (".cpp" if cxx else ".c"))
    how = ["g++", "-std=gnu++98", "-fpermissive", "-fno-exceptions"] if cxx else [
        "gcc", "-std=gnu89", "-Wno-implicit-function-declaration", "-Wno-int-conversion", "-Wno-incompatible-pointer-types"]
    how += ["-m32", "-w", "-fms-extensions", "-fsigned-char", "-fno-short-enums", "-ffreestanding", "-fno-builtin",
            "-gdwarf-4", "-fno-eliminate-unused-debug-types", "-c", name, "-o", name + ".o"]
    # A few functions are declared with `static` and without it, which only some compilers take.
    for t in (text, re.sub(r'^(extern "C" )?static (inline )?', "", text, flags=re.M)):
        with open(name, "w") as file:
            file.write(t)
        r = subprocess.run(how, capture_output=True, text=True, errors="replace")
        if not r.returncode:
            return f["source"], name + ".o", ""
    return f["source"], None, r.stderr


def structures(path):
    """Name -> (bytes, {part: (offset, bytes)}) for every structure an object file knows."""
    unit, names, found = Unit(path), {}, {}
    for d in unit.dies.values():
        if d["tag"] == "typedef" and "type" in d and unit.bare(d) is not None:
            names.setdefault(unit.bare(d)["at"], unit.name(d))

    def size(die):
        try:
            return unit.size(die)
        except (KeyError, TypeError, ValueError):
            return None  # an array without an end, or a type that is only announced

    for d in unit.dies.values():
        name = unit.name(d) or names.get(d["at"])
        if d["tag"] in ("structure_type", "class_type", "union_type") and "declaration" not in d and name:
            found.setdefault(name, (size(d), {
                unit.name(m): (int(m.get("data_member_location", "0"), 0), size(unit.type_of(m))) for m in d["in"]
                if m["tag"] == "member" and "bit_size" not in m and unit.name(m)
                and ("data_member_location" in m or d["tag"] == "union_type")}))
    return found


def compare(pair):
    """What is different in one file, and how many structures were there to compare."""
    console, ours = map(structures, pair)
    wrong = {}
    for name in sorted(set(console) & set(ours) - set(DIFFERENT)):
        (size, parts), (our_size, our_parts) = console[name], ours[name]
        why = []
        if size and our_size and our_size < size and our_size > 1:  # 1 byte: only a name for the compiler
            why.append(f"{our_size:#x} bytes long instead of {size:#x}")
        for part in parts.keys() & our_parts.keys():
            (at, n), (our_at, our_n) = parts[part], our_parts[part]
            if at != our_at:
                why.append(f"{part} is at {our_at:#x} instead of {at:#x}")
            elif n != our_n and n and our_n and not PADDING.match(part):
                why.append(f"{part} has {our_n} bytes instead of {n}")
        if why:
            wrong[name] = "; ".join(sorted(why)[:4])
    return wrong, len(set(console) & set(ours))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--decomp", required=True)
    o = ap.parse_args()
    decomp, out = os.path.abspath(o.decomp), os.path.join(os.path.abspath(o.work), "structures")
    shutil.rmtree(out, ignore_errors=True)
    # Tables cut out of the disc's program are not here, and not needed.
    empty = os.path.join(out, "empty")
    files = game_files.game_files(decomp)
    for f in files:
        with open(os.path.join(decomp, "src", f["source"]), encoding="utf-8", errors="replace") as file:
            for inc in re.findall(r'#include "([\w/]+\.inc)"', file.read()):
                os.makedirs(os.path.dirname(os.path.join(empty, inc)), exist_ok=True)
                with open(os.path.join(empty, inc), "w") as e:
                    e.write("0\n")
    with ThreadPoolExecutor() as ex:
        made = list(ex.map(lambda f: for_gamecube(f, decomp, out, empty), files))
    lost = [(source, text) for source, path, text in made if not path]
    pairs = [(path, os.path.join(o.work, "objects", source.replace("/", "__") + ".o")) for source, path, _ in made if path]
    with ProcessPoolExecutor() as ex:
        results = list(ex.map(compare, pairs, chunksize=8))
    wrong = collections.defaultdict(list)
    for (source, path, _), (differences, _) in zip([m for m in made if m[1]], results):
        for name, why in differences.items():
            wrong[name, why].append(source)
    for (name, why), where in sorted(wrong.items()):
        print(f"{name}: {why}\n    in {', '.join(where[:4])}{' and others' if len(where) > 4 else ''}")
    for source, text in lost:
        print(f"not compared: {source}\n{text[:600]}")
    print(f"{sum(n for _, n in results)} structures in {len(pairs)} of {len(files)} files compared with the GameCube's, {len(wrong)} different")
    return 1 if wrong or lost or not results else 0


if __name__ == "__main__":
    sys.exit(main())
