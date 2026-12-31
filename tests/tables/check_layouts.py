#!/usr/bin/env python3
"""Compare every row in xd_table_list.h with the game's own structures.

    check_layouts.py OBJECT...

The objects are game files of a local decomp checkout, compiled for 32-bit with
debug information. For each table variable, every structure through which one of
the files looks at it is laid out byte by byte and held against our description.
A table that some file uses and our list does not describe is an error, and so
is one we call unread although a file names it.
"""
import collections, os, re, subprocess, sys
from concurrent.futures import ProcessPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dwarf_layout import Unit, short  # noqa: E402

LIST = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "platform", "n3ds", "tables", "xd_table_list.h")
# The game keeps these as plain bytes and only turns them into a structure where
# it reads them.
BY_HAND = {"pokemon_data": "PokemonData", "waza_data": "WazaData", "item_data_prime": "ItemDataBiosRef",
           "pokemon_seikaku_data": "PokemonSeikakuDataBios", "pokemon_seikaku_rate_data": "PokemonSeikakuRateBios",
           "floordata": "FloorData", "floor_tresure_list": "FloorTresure", "floor_door_list": "FloorDoor",
           "esabapokemondata_E1_top": "EsaTable", "esabapokemondata_E2_top": "EsaTable",
           "esabapokemondata_E3_top": "EsaTable", "esabapokemondata_EX_top": "EsaTable",
           "esabapokemondata_E1": "EsaEntry", "esabapokemondata_E2": "EsaEntry", "esabapokemondata_E3": "EsaEntry",
           "esabapokemondata_EX": "EsaEntry"}


def flat(row):
    """'2b 2(h w)' -> 'bbhhwwwwhhwwww', with n and a as what they are in C."""
    def part(s):
        out = ""
        while s and s[0] != ")":
            n, s = re.match(r"\s*(\d*)(.*)", s, re.S).groups()
            if s[0] == "(":
                inner, s = part(s[1:])
                s = s[1:]
            else:
                inner, s = {"b": "b", "h": "hh", "w": "wwww", "a": "wwww", "p": "pppp", "n": "pppp"}[s[0]], s[1:]
            out += inner * int(n or 1)
            s = s.lstrip()
        return out, s
    return part(row)[0]


def our_list():
    text = open(LIST).read()
    tables = {}
    for name, size, row in re.findall(r'^(?:TABLE|SINGLE)\((\w+), (\w+), "([^"]*)"\)', text, re.M):
        tables[name] = (int(size, 0), flat(row))
    return tables, set(re.findall(r"^NO_READER\((\w+)\)", text, re.M))


def look(path):
    u, seen = Unit(path), []
    wanted = set(our_list()[0])
    for name, t in u.variables(wanted):
        if t is None or t["tag"] != "pointer_type" or "type" not in t:
            continue
        row = u.bare(u.type_of(t))
        if row is not None and ("byte_size" in row or row["tag"] == "pointer_type"):
            seen.append((name, u.name(row) or row["tag"], u.layout(row)))
    for struct, t in u.structs(set(BY_HAND.values())):
        for name in [n for n, s in BY_HAND.items() if s == struct]:
            seen.append((name, struct, u.layout(t)))
    return path, seen


def names_used(path):
    return {l.split()[-1] for l in subprocess.run(["nm", path], capture_output=True, text=True).stdout.splitlines() if " U " in l}


def run(objects):
    tables, unread = our_list()
    bad, checked = [], collections.defaultdict(set)
    for name, (size, row) in tables.items():
        if size != len(row):
            bad.append(f"{name}: described with {len(row)} bytes, listed with {size}")
    with ProcessPoolExecutor() as ex:
        found = list(ex.map(look, objects))
    for path, seen in found:
        where = os.path.basename(path)[:-2].split("__")[-1]
        for name, struct, theirs in seen:
            size, ours = tables[name]
            if set(ours) == {"b"} and theirs == "b":
                checked[name].add(where)  # plain bytes on both sides
            if len(theirs) < size and set(theirs) == {"b"}:
                continue  # a pointer to plain bytes, or a stand-in of one byte
            if len(theirs) != size and len(theirs) > 2 * size:
                # A window over many rows, with one named field somewhere in it.
                same = all(t in ("b", o) for t, o in zip(theirs, ours * (len(theirs) // size + 1)))
            else:
                # Padding of ours is a plain byte. A file may leave a field it
                # does not use as bytes, but not the other way round.
                same = len(theirs) == size and all(t == o or t == "." and o == "b" or t == "b" for t, o in zip(theirs, ours))
            if not same:
                bad.append(f"{name}: {struct} in {where} is {short(theirs)}, ours is {short(ours)}")
            if theirs.replace(".", "b") == ours:
                checked[name].add(where)
    for name in sorted(set(tables) - set(checked)):
        bad.append(f"{name}: no file showed a structure for it")
    used = set().union(*map(names_used, objects))
    for name in sorted(unread & used):
        bad.append(f"{name}: called unread, but a file uses it")
    print(f"layouts: {len(checked)} of {len(tables)} rows are exactly what the game's files say "
          f"({sum(map(len, checked.values()))} comparisons), {len(unread)} tables have no reader")
    for b in bad:
        print("  " + b)
    return len(bad)


if __name__ == "__main__":
    sys.exit(1 if run(sys.argv[1:]) else 0)
