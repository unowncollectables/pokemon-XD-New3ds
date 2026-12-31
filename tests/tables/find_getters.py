"""Find the game's own small functions that return one field of a table's row.

Reads a local decomp checkout and the debug information of its compiled files,
and writes a C list for the test: function, table, and which console bytes the
answer must come from. The list is made on the tester's machine and is not part
of the port.
"""
import os, re, sys
from concurrent.futures import ProcessPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_layouts import BY_HAND, our_list  # noqa: E402
from dwarf_layout import Unit  # noqa: E402

IDENT = r"[A-Za-z_]\w*"


def functions(text):
    """(name, parameters, body) of every plain function in a file."""
    for m in re.finditer(r"^(?:extern \"C\" )?(?:PCRET\(\w+\)|[A-Za-z_][^\n;{}()=#]*?)\s*\b(%s)\(([^()]*(?:\(\w+(?:, \w+)?\)[^()]*)*)\)\s*\{" % IDENT, text, re.M):
        depth, i = 1, m.end()
        while depth and i < len(text):
            depth += {"{": 1, "}": -1}.get(text[i], 0)
            i += 1
        yield m.group(1), [p.strip() for p in re.sub(r"PCARG\(\w+, (\w+)\)", r"\1", m.group(2)).split(",") if p.strip() not in ("", "void")], text[m.end():i - 1]


def fields(u, die):
    """name -> (offset, size, signed, float, bits, shift, elements) of a structure."""
    out = {}
    for m in die["in"]:
        if m["tag"] != "member":
            continue
        t, n = u.bare(u.type_of(m)), 1
        if t["tag"] == "array_type":
            n, t = u.size(t) // u.size(u.type_of(t)), u.bare(u.type_of(t))
        if t["tag"] not in ("base_type", "enumeration_type"):
            continue
        enc = t.get("encoding", "7")
        at, bits, shift = int(m.get("data_member_location", "0"), 0), 0, 0
        if "bit_size" in m:
            bits, first = int(m["bit_size"], 0), int(m.get("data_bit_offset", "-1"), 0)
            if first < 0:
                first = at * 8 + u.size(t) * 8 - int(m["bit_offset"], 0) - bits
            at, shift = first // 8, first % 8
            if shift + bits > 8:
                continue
        size = 1 if bits else u.size(t)
        out[u.name(m)] = (at, size, int(re.match(r"\s*(\d+)", enc).group(1) in ("5", "6")), int(enc.strip().startswith("4")), bits, shift, n)
    return out


def scan(args):
    path, source, tables = args
    u = Unit(path)
    text = open(source, encoding="utf-8", errors="replace").read()
    of_struct = {}
    rows = {}
    for name, t in u.variables(set(tables)):
        if t is not None and t["tag"] == "pointer_type" and "type" in t:
            r = u.bare(u.type_of(t))
            if r is not None and r["tag"] == "structure_type" and "byte_size" in r and u.size(r) == tables[name][0]:
                rows[name] = fields(u, r)
                of_struct.setdefault(u.name(r), name)
    for struct, t in u.structs(set(BY_HAND.values())):
        for name, s in BY_HAND.items():
            if s == struct and u.size(t) == tables[name][0]:
                rows[name] = fields(u, t)
                of_struct.setdefault(struct, name)
    real = {u.name(d): d for d in u.dies.values() if d["tag"] == "subprogram" and "external" in d and "low_pc" in d}
    out = []
    for name, params, body in functions(text):
        d = real.get(name)
        if d is None or not 1 <= len(params) <= 3 or "type" not in d:
            continue
        back = u.bare(u.type_of(d))
        if back["tag"] not in ("base_type", "enumeration_type", "pointer_type"):
            continue
        returns = re.findall(r"return ([^;]+);", body)
        if not returns:
            continue
        real_ones = [r.strip() for r in returns if not re.fullmatch(r"-?\d\w*|NULL|false|true|0\.0f?", r.strip())]
        if len(real_ones) != 1:
            continue  # none, or more than one real answer
        if any(re.fullmatch(r"[1-9]\d*", r.strip()) for r in returns):
            continue  # answers with a number of its own in some cases
        last = real_ones[0]
        truth = re.fullmatch(r"(.*?) (?:!= (?:0|NULL)|\? 1 : 0)", last)
        if truth:
            last = truth.group(1)
        cast = re.match(r"\(([us])(8|16|32)\)(?=\w)", last)
        if cast:
            last = last[cast.end():]
        times = re.match(r"([\d.]+f) \* ", last)
        if times:
            last = last[times.end():]
        if any(not re.search(IDENT + "$", p) for p in params):
            continue
        first, arg = params[0], re.search(r"(%s)$" % IDENT, params[0]).group(1)
        by_pointer = "*" in first
        others = {re.search(r"(%s)$" % IDENT, p).group(1) for p in params[1:] if "*" not in p}
        table = field = None
        m = re.fullmatch(r"(%s)->(%s)(?:\[(?:\(\w+\))?(%s)\])?" % (IDENT, IDENT, IDENT), last)
        k = re.fullmatch(r"(%s)\[(?:\(\w+\))?(%s)\]\.(%s)(?:\[(?:\(\w+\))?(%s)\])?" % (IDENT, IDENT, IDENT, IDENT), last)
        w = re.fullmatch(r"\*\((\w+)\*\)\(?&?(%s)(?:\[| \+ )(0x\w+)\]?\)?" % IDENT, last)
        b = re.fullmatch(r"(%s)\[(%s) \+ (0x\w+)\]" % (IDENT, IDENT), last)
        if m:
            declared = re.search(r"(%s)\s*\*\s*%s\b" % (IDENT, m.group(1)), ",".join(params) + ";" + body)
            struct = declared and declared.group(1)
            table = of_struct.get(struct)
            index = m.group(3)
            if table and m.group(2) in rows[table] and (index is None or index in others):
                if m.group(1) == arg or not by_pointer:
                    field = rows[table][m.group(2)]
        elif k and k.group(1) in rows and not by_pointer and k.group(2) == arg and k.group(3) in rows[k.group(1)]:
            table, index = k.group(1), k.group(4)
            if index is None or index in others:
                field = rows[table][k.group(3)]
        elif (w or b) and by_pointer and source.endswith(("wazaBios.cpp", "itemBios.cpp")):
            table = "waza_data" if source.endswith("wazaBios.cpp") else "item_data_prime"
            if table == "item_data_prime" and not name.startswith("itemData"):
                continue  # the item file has other structures, from main.dol
            if w and w.group(2) == arg:
                kind, index = w.group(1), None
                size = {"u8": 1, "s8": 1, "u16": 2, "s16": 2, "u32": 4, "s32": 4}.get(kind)
                if size:
                    field = (int(w.group(3), 0), size, int(kind[0] == "s"), 0, 0, 0, 1)
            elif b and b.group(1) == arg and b.group(2) in others:
                index, field = b.group(2), (int(b.group(3), 0), 1, 0, 0, 0, 0, 2)
        whole = back["tag"] == "pointer_type" and re.fullmatch(r"&(%s)\[(?:\(\w+\))?(%s)\]" % (IDENT, IDENT), last)
        if whole and whole.group(1) in tables and whole.group(2) == arg and not by_pointer and len(params) == 1:
            out.append(dict(fn=name, table=whole.group(1), pointer=0, at=0, index=0, size=0, signed=0, flt=0, bits=0, shift=0,
                            back=4, back_flt=0, back_signed=0, truth=0, times="1.0f",
                            symbol=re.sub(r"^\(indirect [^)]*\): ", "", d.get("linkage_name", name))))
            continue
        if not table or not field or back["tag"] == "pointer_type":
            continue
        row = tables[table][1]
        at, size, signed, flt, bits, shift, n = field
        if cast:
            if int(cast.group(2)) != size * 8 or bits:
                continue
            signed = int(cast.group(1) == "s")
        which = min(1, n - 1) if index else 0
        if row is None or len(params) - (1 if index else 0) != 1:
            continue
        out.append(dict(fn=name, table=table, pointer=int(by_pointer), at=at + which * size, index=which, size=size,
                        signed=signed, flt=flt, bits=bits, shift=shift,
                        back=u.size(back), back_flt=int(back.get("encoding", "").strip().startswith("4")),
                        back_signed=int(re.match(r"\s*(\d+)", back.get("encoding", "7")).group(1) in ("5", "6")),
                        truth=int(bool(truth)), times=times.group(1) if times else "1.0f",
                        symbol=re.sub(r"^\(indirect [^)]*\): ", "", d.get("linkage_name", name))))
    return out


def write(objects, source_root, out):
    tables = our_list()[0]
    jobs = []
    for o in objects:
        src = os.path.join(source_root, os.path.basename(o)[:-2].replace("__", "/"))
        if any(t in open(src, errors="replace").read() for t in list(tables) + list(BY_HAND.values())):
            jobs.append((o, src, tables))
    with ProcessPoolExecutor() as ex:
        found = {g["fn"]: g for part in ex.map(scan, jobs) for g in part}
    names = sorted(found)
    order = {t: i for i, t in enumerate(tables)}
    with open(out, "w") as f:
        f.write('/* Made by find_getters.py. */\n#include "getters.h"\n')
        for n in names:
            f.write(f'void {n}(void) __asm__("{found[n]["symbol"]}");\n')
        f.write("const Getter getters[] = {\n")
        for n in names:
            g = found[n]
            f.write('    {"%s", %s, "%s", %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %s},\n' % (
                n, n, g["table"], g["pointer"], g["at"], g["index"], g["size"], g["signed"], g["flt"], g["bits"], g["shift"],
                g["back"], g["back_flt"], g["back_signed"], g["truth"], g["times"]))
        f.write("    {0}};\n")
    print(f"getters: {len(names)} functions of the game that return a field, for {len({g['table'] for g in found.values()})} tables")
    return found


if __name__ == "__main__":
    f = write(sys.argv[3:], sys.argv[1], sys.argv[2])
    import collections
    print(collections.Counter(g["table"] for g in f.values()))
