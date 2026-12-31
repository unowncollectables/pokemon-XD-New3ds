#!/usr/bin/env python3
"""Let the game's own save code read converted saves.

    run.py --decomp DIR --work DIR [--full]

DIR after --decomp is a checkout of Pokemon-XD-Decomp outside this repository.
It is copied to the work folder, and tools/fix_32bit.py and fix_unaligned.py run
on the copy. The save code in it is compiled twice: for
32-bit x86, whose memory looks like the port's, and for big-endian PowerPC, whose
memory looks like a GameCube's and which ppc_run.c runs. Each side fills a save
through the game's own setters and saves it with the game's own card task. The
other side loads the converted file and both must list the same values.

--full also spoils one entry of the field map at a time and looks whether the
game notices. A few entries it cannot notice are listed below; any other one is
a failure.

Needs clang, ld.lld and gcc on 64-bit x86 Linux. Nothing of the game is written
into this repository, and no disc is needed.
"""
import argparse, glob, os, re, shutil, struct, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
TREE = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
LAYER = os.path.join(TREE, "platform", "n3ds")
APP = "src/game/pxdvs/app/"
GAME = [APP + f for f in (
    "memcard/memcard.cpp", "memcard/savedata.cpp", "memcard/savedataBios.cpp", "gamedata/gamedata.cpp",
    "gamedata/gamedataBios.cpp", "gamedata/gamedatasaveBios.cpp", "hero/hero.cpp", "hero/heroBios.cpp",
    "hero/heroMemberFunctions.cpp", "pcbox/pcbox.cpp", "sodateya/sodateya.cpp", "pokemon/darkPokemon.cpp",
    "pokemon/darkPokemonBios.cpp", "pokemon/pokemon.cpp", "pokemon/pokemonBios.cpp", "pokemon/pokemonDB.cpp",
    "pokemon/pokemonStatusPokemon.cpp", "reliveHall/reliveHall.cpp", "memo/memo.cpp", "mail/mail.cpp",
    "ribbon/exribbon.cpp", "item/item.cpp", "item/itemBios.cpp")] + [
    "src/game/menuCB_Bios.cpp", "src/game/pxdvs/GSAPI/GSflag/GSflag.cpp",
    "src/game/pxdvs/GSAPI/GSmsg/GSmsg.cpp", APP + "floor/floorModule.cpp", APP + "floor/floorStack.cpp",
    APP + "script/appScript.cpp"] + ["src/game/pxdvs/GSAPI/GSScript/" + f for f in ("tvariant.cpp", "chank.cpp", "defobj.cpp")]
# These include one more file of the game each.
PROBE = ["game_probe.cpp", "room_floor.cpp", "room_people.cpp", "room_camera.cpp", "room_colsys.cpp", "room_script.cpp"]
SIDES = {
    "low": ["--target=i686-linux-gnu", "-malign-double", "-msse2", "-mfpmath=sse"],
    "high": ["--target=powerpc-unknown-linux-gnu", "-DXD_HIGH_BYTE_FIRST"],
}
BIG_OBJECTS = {"_CB": 0x10000}  # what is used as a block of memory and not as a pointer

ap = argparse.ArgumentParser()
ap.add_argument("--decomp", required=True)
ap.add_argument("--work", required=True)
ap.add_argument("--full", action="store_true")
o = ap.parse_args()
work = os.path.abspath(o.work)
changed = os.path.join(work, "changed-source")
problems = 0
# Entries of the field map that nothing in the game's code can tell apart: a
# number with no getter, one that no code uses and a single byte.
CANNOT_SHOW = {("game", 0x20), ("hero", 0x16), ("pokemon", 0xBC)}


def must(cmd, **kw):
    r = subprocess.run(cmd, capture_output=True, text=True, **kw)
    if r.returncode:
        sys.exit(" ".join(cmd[:3]) + " ...\n" + r.stderr[:4000])
    return r.stdout


# ---- compiling ---------------------------------------------------------------------------

def flags():
    shim = os.path.join(work, "shim")
    os.makedirs(os.path.join(shim, "gnu"), exist_ok=True)
    for f in ("stubs-32.h", "stubs-hard.h", "stubs-soft.h"):
        open(os.path.join(shim, "gnu", f), "w").close()
    # The console's order of bit fields, for the side that is like the console.
    over = os.path.join(work, "over", "game")
    os.makedirs(over, exist_ok=True)
    text = open(os.path.join(changed, "include", "game", "bitfield.h")).read()
    ours = text.replace("#ifdef __MWERKS__", "#if defined(__MWERKS__) || defined(XD_HIGH_BYTE_FIRST)", 1)
    assert ours != text, "bitfield.h is not as expected"
    open(os.path.join(over, "bitfield.h"), "w").write(ours)
    res = must(["clang", "-print-resource-dir"]).strip()
    cxx = sorted(glob.glob("/usr/include/c++/*/cstddef"))[-1].rsplit("/", 1)[0]
    ver = cxx.rsplit("/", 1)[1]
    inc = [cxx, f"/usr/include/x86_64-linux-gnu/c++/{ver}", cxx + "/backward", res + "/include", shim,
           "/usr/include/x86_64-linux-gnu", "/usr/include"]
    return (["-nostdinc", "-nostdinc++"] + [x for i in inc for x in ("-isystem", i)] +
            ["-w", "-O1", "-fno-builtin", "-fms-extensions", "-fno-strict-aliasing", "-fwrapv",
             "-fsigned-char", "-ffp-contract=off", "-fno-pic", "-ffunction-sections", "-fdata-sections",
             "-DXD_PORT=1", "-DTARGET_PC=1", "-D_UINTPTR_T_DEFINED", "-I" + os.path.join(work, "over"),
             "-I" + os.path.join(LAYER, "include"), "-I" + os.path.join(changed, "include"),
             "-include", os.path.join(LAYER, "include", "xd_ptr32.h"),
             "-include", os.path.join(LAYER, "include", "xd_compat.h")])
GX = ["-include", os.path.join(LAYER, "include", "xd_gx.h")]  # only the game's own files draw


CXX = ["-std=gnu++20", "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics", "-Wno-c++11-narrowing",
       "-Wno-register", "-Wno-reserved-user-defined-literal"]


def compile_all(sources, extra=()):
    """The objects of each side, in the order of the sources."""
    base = flags()

    def one(job):
        side, src = job
        obj = os.path.join(work, side, os.path.basename(src) + ".o")
        must(["clang", *SIDES[side], *base, *(CXX + GX if src.startswith(changed) else CXX if src.endswith(".cpp") else []), *extra, "-c", src, "-o", obj])
        return obj
    for side in SIDES:
        os.makedirs(os.path.join(work, side), exist_ok=True)
    jobs = [(side, s) for side in SIDES for s in sources]
    with ThreadPoolExecutor() as ex:
        objs = list(ex.map(one, jobs))
    return {side: [x for (s, _), x in zip(jobs, objs) if s == side] for side in SIDES}


# ---- the game's setters and getters ----------------------------------------------------------

NUMBERS = {"u8", "s8", "u16", "s16", "u32", "s32", "u64", "bool", "f64", "uint", "int"}
WIDER = {"bool": "int", "u8": "u32", "s8": "s32", "u16": "u32", "s16": "s32"}  # include/game/pcret.h


def functions(symbols):
    """name -> (what it belongs to, returned type, argument types, linker's name)"""
    out = {}
    for path in GAME:
        text = open(os.path.join(changed, path)).read()
        for m in re.finditer(r"^(PCRET\((\w+)\)|\w+) (?:(\w+)::)?(\w+)\(([^;{}]*?)\) ?(const )?\{", text, re.M):
            ret = WIDER.get(m[2], m[2]) if m[2] else m[1]
            args = [re.sub(r"\s*\b\w+$", "", a.strip()) for a in m[5].split(",") if a.strip()]
            cls, name = m[3], m[4]
            if cls:
                found = [s for s, d in symbols.items() if d.split("(")[0] == f"{cls}::{name}" and d.count(",") + (not d.split("(")[1].startswith(")")) == len(args)]
                if len(found) == 1:
                    out[f"{cls}::{name}"] = (cls, ret, args, found[0])
            elif args and args[0].endswith("*") and name in symbols:
                out[name] = (args[0][:-1], ret, args[1:], name)
    return out


def members(path, name):
    """The members of a struct as the game declares it: (type, name, how many)."""
    text = open(os.path.join(changed, path)).read()
    body = re.search(r"^struct " + name + r" \{\n(.*?)^\};", text, re.M | re.S)[1]
    body = re.sub(r"struct \{ s32 a, b; \} (\w+);", r"s32 \1[2];", body)
    out = []
    for m in re.finditer(r"^\s*(\w+) ([^;]+);", body, re.M):
        for one in m[2].split(","):
            n = re.fullmatch(r"\s*(\w+)(?:\[(\w+)\])?\s*", one)
            out.append((m[1], n[1], int(n[2], 0) if n[2] else 0))
    return out


def generate(symbols):
    f = functions(symbols)
    out, count = [], 0
    groups = {"pokemon": ("Pokemon",), "shadow": ("DarkPokemon",), "hero": ("Hero",), "game": ("GamedataSave",),
              "attest": ("GamedataAttest",)}
    # Written elsewhere, or not a plain value.
    skip = {"heroCheckValid", "heroSetStatus", "pokemonSetStatus", "DarkPokemon::init"}
    values = {"DarkPokemon::setStatusRnd": 6, "DarkPokemon::getStatusRnd": 6, "Hero::setHeroStyle": 0}
    for group, owners in groups.items():
        sets, gets, decl = [], [], []
        for name, (owner, ret, args, label) in sorted(f.items()):
            if owner not in owners or name in skip or any(a not in NUMBERS for a in args):
                continue
            short = name.split("::")[-1]
            is_set = ret == "void" and re.search(r"Bios[Ss]et|^set|^fn_801577B4", short) and args
            is_get = ret in NUMBERS and re.search(r"Bios[Gg]et|^get|^is|^fn_801577C4", short) and len(args) < 2
            if not is_set and not is_get:
                continue
            c = f"game_{count}"
            count += 1
            decl.append(f'extern "C" {ret} {c}(void*{"".join(", " + a for a in args)}) __asm__("{label}");')
            n = values.get(name, 4)
            indexed = (len(args) == 2 and n) if is_set else len(args) == 1
            loop = f"for (int i = 0; i < {n}; i++) " if indexed else ""
            if is_set:
                given = ("i, any_value()" if indexed else ", ".join(["any_value()"] * len(args)))
                sets.append(f'    {loop}TRY({c}(p, {given}));')
            else:
                gets.append(f'    {loop}{{ line("{short}"{", i" if indexed else ""}); TRY(show({c}(p{", i" if indexed else ""}))); put(\'\\n\'); }}')
        out += decl + [f"static void set_{group}(void* p) {{"] + sets + ["}", f"static void list_{group}(void* p) {{"] + gets + ["}"]
    out.append("#pragma pack(push, 1)\nstruct ProbeRule {")
    rule = members("src/game/menuCB_Bios.cpp", "CBRule")
    out += [f"    {t} {n}{f'[{k}]' if k else ''};" for t, n, k in rule]
    out += ["};\n#pragma pack(pop)", 'static_assert(sizeof(ProbeRule) == 0x90);', "static void set_rule(void* v) {",
            "    ProbeRule* p = (ProbeRule*)v;"]
    out += [f"    for (int i = 0; i < {k}; i++) p->{n}[i] = any_value();" if k else f"    p->{n} = any_value();" for t, n, k in rule]
    out += ["}", "static void list_rule(void* v) {", "    ProbeRule* p = (ProbeRule*)v;"]
    out += [f"    for (int i = 0; i < {k}; i++) line(\"{n}\", i), show(p->{n}[i]), put('\\n');" if k else f"    line(\"{n}\"), show(p->{n}), put('\\n');" for t, n, k in rule]
    out.append("}")
    for macro, path, name in (("MAIL", APP + "mail/mail.cpp", "Mailbox"), ("DAYCARE", APP + "sodateya/sodateya.cpp", "Sodateya")):
        out.append(f"struct Probe{name} {{")
        out += [f"    {t} {n}{f'[{k}]' if k else ''};" for t, n, k in members(path, name)]
        out += ["};", f"#define DECLARED_{macro}(p) ((Probe{name}*)(p))"]
    out += ["struct ProbePc { u8 before[0xBC0C]; s32 lastViewBox; };", "#define DECLARED_PC(p) ((ProbePc*)(p))",
            "#define PROBE_FLAG_BITS(level, length) ((level) << 6 | (length))",
            "#define PROBE_FLAG_MASK(bits) (((bits) & 63) > 31 ? 0xFFFFFFFFu : (1u << ((bits) & 63)) - 1)"]
    open(os.path.join(work, "generated.h"), "w").write("\n".join(out) + "\n")
    return count


# ---- linking ---------------------------------------------------------------------------------

def names(files):
    """What the objects have, and what they want: name -> is it called?"""
    have, want = set(), {}
    for line in must(["nm", *files]).splitlines():
        t = line.split()
        if len(t) == 3 and t[1] in "TDBRWVCu":
            have.add(t[2])
        elif len(t) == 2 and t[0] in "Uwv":
            want.setdefault(t[1], False)
    for line in must(["llvm-readobj", "-r", *files]).splitlines():
        t = line.split()
        if len(t) >= 3 and t[1] in ("R_PPC_REL24", "R_PPC_PLTREL24", "R_386_PLT32", "R_386_PC32") and t[2] in want:
            want[t[2]] = True
    return have, {k: v for k, v in want.items() if k not in have}


def link(objs):
    have, want = names(objs["high"])
    for n, called in names(objs["low"])[1].items():  # a few of the compiler's own differ
        want[n] = want.get(n, False) or called
    want = {k: v for k, v in want.items() if not k.startswith("__init_array") and k not in ("sys3", "probe_mark", "probe_back")}
    helpers = {k for k in want if re.match(r"__(u?div|u?mod|fix|float|ash|lsh|cmp|ucmp|udivmod|divmod)\w*[dst]i\d?$", k)}
    for side in SIDES:
        code = ['.section .note.GNU-stack,"",@progbits', ".text"]
        data = [".data", ".balign 16"]
        for i, (n, called) in enumerate(sorted(want.items())):
            if n in helpers:
                continue
            if called:
                code.append(f'.globl "{n}"\n"{n}":')
                code.append(f" pushl $n{i}\n call missing" if side == "low" else f" lis 3, n{i}@ha\n addi 3, 3, n{i}@l\n b missing")
                data.append(f'n{i}: .asciz "{n}"')
            elif n not in BIG_OBJECTS:
                data.append(f'.balign 4\n.globl "{n}"\n"{n}": .fill 16, 4, nothing')
        code.append(".bss\n.balign 32\nnothing: .space 65536")
        code += [f'.globl "{n}"\n"{n}": .space {k}' for n, k in BIG_OBJECTS.items()]
        s = os.path.join(work, side, "missing.s")
        open(s, "w").write("\n".join(code + data).replace(".fill 16, 4, nothing", " ".join([".long nothing;"] * 16)) + "\n")
        must(["clang", *SIDES[side][:1], "-c", s, "-o", s + ".o"])
        start = os.path.join(HERE, f"start_{side}.S")
        must(["clang", *SIDES[side][:1], "-c", start, "-o", os.path.join(work, side, "start.o")])
        must(["ld.lld", "-static", "--gc-sections", "--image-base=0x100000", "-o", os.path.join(work, side, "probe"),
              os.path.join(work, side, "start.o"), *objs[side], s + ".o"])
    return sum(want.values()), helpers


# ---- running ------------------------------------------------------------------------------------

def probe(side, command, seed, save=b""):
    """The list, the save file and the game's memory for all that is saved."""
    exe = [os.path.join(work, side, "probe")]
    if side == "high":
        exe = [os.path.join(work, "ppc_run")] + exe
    with tempfile.TemporaryFile(dir=work) as three:
        def files():
            os.dup2(os.dup(three.fileno()), 3)
        p = subprocess.run(exe, input=command + struct.pack("<I", seed) + save, capture_output=True, preexec_fn=files,
                           close_fds=False, timeout=100)
        three.seek(0)
        file, out, err = three.read(), p.stdout, p.stderr
    if p.returncode or err:
        sys.exit(f"{side} {command}: code {p.returncode}\n{out[-1500:].decode('latin-1')}\n{err.decode('latin-1')[:2000]}")
    return out.decode("latin-1"), file[:0x56000], file[0x56000:]


def convert(tool, how, save):
    """A save file as the game wrote it, through the PC tool."""
    head = b"GXXE01\xff\x02PokemonXD".ljust(0x38, b"\0") + struct.pack(">H", 43) + bytes(6)
    with tempfile.TemporaryDirectory(dir=work) as d:
        a, b = os.path.join(d, "a.gci"), os.path.join(d, "b.gci")
        open(a, "wb").write(head + save)
        r = subprocess.run([tool, how, a, b], capture_output=True, text=True)
        if r.returncode:
            sys.exit("the tool refused a save of the game: " + r.stdout + r.stderr)
        return open(b, "rb").read()[64:], r.stdout


def compare(what, a, b, but=None):
    global problems
    x, y = ([l for l in t.splitlines() if ": " in l and "calls that" not in l and not (but and re.search(but, l))] for t in (a, b))
    wrong = [(p, q) for p, q in zip(x, y) if p != q]
    if len(x) != len(y) or wrong:
        problems += 1
        print(f"FAILED {what}: {len(wrong)} of {len(x)} values differ")
        for p, q in wrong[:12]:
            print("   ", p, "   |   ", q)
    else:
        print(f"{what}: {len(x)} values the same")


def build_tool(extra=(), name="xd_saveconv", card=None):
    out = os.path.join(work, name)
    card = card or os.path.join(LAYER, "card")
    must(["gcc", "-O2", "-w", "-I" + os.path.join(LAYER, "include"), "-I" + os.path.join(LAYER, "card"), "-I" + card, *extra,
          os.path.join(TREE, "tools", "xd_saveconv.c"), os.path.join(card, "xd_save.c"), os.path.join(card, "xd_save_map.c"),
          os.path.join(LAYER, "card", "card_fs.c"), "-o", out])
    return out


def the_map():
    """The field map's tables, read from its source: table -> [(at, count, kind, part, name)], and the sections."""
    text = open(os.path.join(LAYER, "card", "xd_save_map.c")).read()
    tables = {}
    for m in re.finditer(r"_field (\w+)_fields\[\] = \{(.*?)\};", text, re.S):
        tables[m[1]] = [(int(a, 0), eval(c), k, p, "".join(re.findall('"([^"]*)"', n)))
                        for n, a, c, k, p in re.findall(r'\{((?:"[^"]*"\s*)+), (\w+), ([^,{}]+), XD_(\w+),\s*&?(\w+)\}', m[2])]
    sizes = {n: int(s, 0) for n, s in re.findall(r'^PART\((\w+), "[^"]*", (\w+)\);', text, re.M)}
    return tables, sizes


# Where the game keeps each section in memory: savedataBios.cpp.
IN_MEMORY = {"game": 0xA0, "hero": 0x140, "pc": 0xAD0, "mail": 0xC730, "daycare": 0xC790, "memo": 0xC870, "rules": 0xE000,
             "shadows": 0xE380, "flags": 0x10790, "ribbons": 0x10E60, "chambers": 0x1D690}


def memory_kinds():
    """What each byte of the game's memory for saves is: address -> (kind, name)."""
    tables, sizes = the_map()
    kinds = {}

    def walk(table, base):
        for at, count, kind, part, name in tables[table]:
            if part != "0":
                for i in range(count):
                    walk(part, base + at + i * sizes[part])
            else:
                for i in range(count * {"NUM16": 2, "NUM32": 4, "NUM64": 8}.get(kind, 1)):
                    kinds[base + at + i] = (kind, f"{table} 0x{at:X} {name}")
    for t, at in IN_MEMORY.items():
        walk(t, at)
    return kinds


def compare_memory(what, a, b):
    """Byte for byte, but for the gaps in the game's structs: those hold what was in memory before."""
    global problems
    kinds = memory_kinds()
    wrong = [kinds[i][1] for i in kinds if kinds[i][0] != "GAP" and a[i] != b[i]]
    same = sum(kinds[i][0] != "GAP" for i in kinds) - len(wrong)
    zero = {}
    for i, (kind, name) in kinds.items():
        if kind != "GAP":
            zero[name] = zero.get(name, True) and a[i] == 0
    if wrong or len(a) != 0x27FD0 or len(b) != len(a):
        problems += 1
        print(f"FAILED {what}: {len(wrong)} bytes of memory differ:", ", ".join(sorted(set(wrong))[:20]))
    else:
        print(f"{what}: {same} bytes of memory the same")
    return [n for n, z in zero.items() if z]


def with_wrong(folder, file, source, save):
    """What the game says after a conversion in which one of our files is another text."""
    card, d = os.path.join(LAYER, "card"), os.path.join(work, "spoiled-" + folder)
    os.makedirs(d, exist_ok=True)
    for f in ("xd_save.c", "xd_save.h", "xd_save_map.c", "xd_save_map.h"):
        open(os.path.join(d, f), "w").write(source if f == file else open(os.path.join(card, f)).read())
    tool = build_tool(name=os.path.join(d, "tool"), card=d)
    try:
        told, _, now = probe("low", b"l", 1, convert(tool, "port", save)[0])
    except SystemExit:  # the game stops
        told = now = None
    return told, now


def spoil_the_room(save, right):
    """The same for the saved room, whose order is written out in xd_save.c."""
    global problems
    text = open(os.path.join(LAYER, "card", "xd_save.c")).read()
    collision, part = "xd_save_swap_numbers(data, 0x42, 2);", "xd_save_swap_numbers(at, 2, 4);\n        at += size;"
    wrong = {"collision": (collision, ""), "part headers": (part, "at += size;"),
             "sizes": ("xd_save_swap_numbers(p + 4, 5, 4);", ""), "room number": ("xd_save_swap_numbers(p + 0x18, 1, 2);", ""),
             "script": (part, part + " xd_save_swap_numbers(p + 0x20, script / 4, 4); script = 0;"),
             "people": ("            break;\n        case 0x14:", "            xd_save_swap_numbers(data, (size - 8) / 4, 4); break;\n        case 0x14:"),
             "camera": ("            break;\n        default:", "            xd_save_swap_numbers(data, 13, 4); break;\n        default:")}

    def one(item):
        what, (was, now) = item
        assert text.count(was) == 1, what
        return what, with_wrong("room-" + what.replace(" ", "-"), "xd_save.c", text.replace(was, now), save)[0] != right
    with ThreadPoolExecutor() as ex:
        done = list(ex.map(one, wrong.items()))
    print(f"saved room: {len(done)} parts spoiled one at a time, {sum(s for _, s in done)} noticed by the game")
    missed = [w for w, seen in done if not seen]
    if missed:
        problems += 1
        print("FAILED: not noticed:", ", ".join(missed))


def spoil_the_map(save, right, memory):
    """Which entries of the field map does the game notice? One is wrong at a time."""
    global problems
    text = open(os.path.join(LAYER, "card", "xd_save_map.c")).read()
    entry = re.compile(r'\{((?:"[^"]*"\s*)+), (0x\w+), ([^,{}]+), XD_(BYTES|NUM16|NUM32|NUM64), 0\}|_field (\w+)_fields\[\]', re.S)
    jobs, table = [], ""
    for m in entry.finditer(text):
        if m[5]:
            table = m[5]
            continue
        name, at, count, kind = "".join(re.findall(r'"([^"]*)"', m[1])), int(m[2], 0), eval(m[3]), m[4]
        if kind == "BYTES":  # as if two bytes were one number
            wrong = [f'{{"x", {at & ~1}, {(count + (at & 1) + 1) // 2}, XD_NUM16, 0}}']
        elif kind == "NUM16":
            wrong = [f'{{"x", {at}, {count * 2}, XD_BYTES, 0}}']
        else:
            wrong = [f'{{"x", {at}, {count * (2 if kind == "NUM32" else 4)}, XD_NUM16, 0}}',
                     f'{{"x", {at}, {count * (4 if kind == "NUM32" else 8)}, XD_BYTES, 0}}']
        jobs += [(table, name, at, k, text[:m.start()] + w + text[m.end():]) for k, w in enumerate(wrong)]

    def one(job):
        table, name, at, k, source = job
        told, now = with_wrong(f"{table}-{at:x}-{k}", "xd_save_map.c", source, save)
        gaps = memory_kinds()
        stored = now is None or any(now[i] != memory[i] for i, (kind, _) in gaps.items() if kind != "GAP")
        return table, name, at, told != right, stored
    with ThreadPoolExecutor() as ex:
        done = list(ex.map(one, jobs))
    entries = {(t, at, n) for t, n, at, _, _ in done}
    unread = {(t, at, n) for t, n, at, read, _ in done if not read}
    neither = {(t, at, n) for t, n, at, read, stored in done if not read and not stored}
    print(f"field map: {len(entries)} entries, spoiled one at a time. {len(entries - unread)} change what the game's getters return; "
          f"{len(unread - neither)} more differ from what its setters store.")
    print("not noticed:", ", ".join(f"{t} 0x{at:X} {n}" for t, at, n in sorted(neither)))
    if {(t, at) for t, at, _ in neither} != CANNOT_SHOW:
        problems += 1
        print("FAILED: these are not the entries that no code can tell apart")


def main():
    shutil.rmtree(work, ignore_errors=True)
    for part in ("src", "include"):
        shutil.copytree(os.path.join(o.decomp, part), os.path.join(changed, part))
    shutil.copy(os.path.join(o.decomp, "configure.py"), changed)
    for fix in ("fix_32bit.py", "fix_unaligned.py"):
        must([sys.executable, os.path.join(TREE, "tools", fix), changed])
    must(["gcc", "-O2", os.path.join(HERE, "ppc_run.c"), "-lm", "-o", os.path.join(work, "ppc_run")])
    objs = compile_all([os.path.join(changed, f) for f in GAME])
    mangled = [l.split()[2] for l in must(["nm", *objs["high"]]).splitlines() if len(l.split()) == 3 and l.split()[1] in "TW"]
    symbols = dict(zip(mangled, must(["c++filt", *mangled]).splitlines()))
    n = generate(symbols)
    ours = compile_all([os.path.join(HERE, f) for f in PROBE], ["-I" + work, "-I" + HERE, "-I" + os.path.join(changed, "src")])
    objs = {s: ours[s] + objs[s] for s in SIDES}
    left_out, helpers = link(objs)
    print(f"{len(GAME) + len(PROBE) - 1} files of the game, {n} of its setters and getters; {left_out} functions of other parts are missing")
    if helpers:
        print("wanted from the compiler's library:", ", ".join(sorted(helpers)))
    tool = build_tool()
    for seed in (1, 2, 3):
        filled = {}
        for here, there, how in (("low", "high", "console"), ("high", "low", "port")):
            told, save, _ = probe(here, b"f", seed)
            again, _, memory = probe(here, b"l", seed, save)
            filled[here] = save
            # The sums are only made in the copy that is saved. For moves that a
            # Shadow Pokemon hides, the game shows a place of its own that the
            # setters have written to.
            compare(f"seed {seed}, {here} byte first, filled and loaded", told, again, "PokemonWaza|Checksum")
            moved, _ = convert(tool, how, save)
            other, _, _ = probe(there, b"l", seed, moved)
            compare(f"seed {seed}, {here} to {there}", again, other)
        # The same numbers were given to both. So the console's save, converted and
        # loaded, has to leave the port's memory as the port's own save does.
        own = probe("low", b"l", seed, filled["low"])[2]
        empty = compare_memory(f"seed {seed}, high to low", own, probe("low", b"l", seed, convert(tool, "port", filled["high"])[0])[2])
        own = probe("high", b"l", seed, filled["high"])[2]
        compare_memory(f"seed {seed}, low to high", own, probe("high", b"l", seed, convert(tool, "console", filled["low"])[0])[2])
        # A console save, played on and saved again on the port, and back.
        told, save, _ = probe("low", b"r", seed, convert(tool, "port", filled["high"])[0])
        compare(f"seed {seed}, high to low, saved there, and back", told, probe("high", b"l", seed, convert(tool, "console", save)[0])[0], "Checksum")
    print("nothing was put into:", ", ".join(empty))
    if o.full:
        _, save, _ = probe("high", b"f", 1)
        right, _, memory = probe("low", b"l", 1, convert(tool, "port", save)[0])
        spoil_the_room(save, right)
        spoil_the_map(save, right, memory)
    print("all good" if not problems else f"{problems} problem(s)")
    return 1 if problems else 0


sys.exit(main())
