#!/usr/bin/env python3
"""Make a local checkout of the decomp tell how far it starts.

    tools/fix_startup.py DECOMP            change the files in place
    tools/fix_startup.py DECOMP --check    only say whether every spot is found

Two things, both for log.txt and the lower screen of the 3DS:

* In the functions the game starts with, a line in the log before every step that
  isn't repeated: the name of the function that is about to be called, and the time.
* Where the game calls a function through a table that was filled at the start, the
  address is looked at first. A bad one stops with a message that says which table
  it was, instead of a jump to nowhere.

What the game does stays the same. The functions called here are in
platform/n3ds/os/xd_progress.c. Running it twice does no harm; a spot that is no
longer there is an error.
"""
import os
import re
import sys

GS = "src/game/pxdvs/GSAPI/"
BASE = "src/game/maximum/GSAPI/baselib/"
# (file, function, at least this many steps)
STEPS = [
    ("src/game/main.cpp", "main", 15),
    ("src/game/pokecolo.cpp", "pokecoloMain", 50),
    ("src/game/pokecolo.cpp", "_pokecoloInit", 25),
    ("src/game/menuLogoDemo.cpp", "_NintendoInit", 8),
]
# (file, the table's entry as it stands before its bracket, what the message calls it, how often)
TABLES = [
    (BASE + "memory.cpp", "__mem_cb.alloc", "function that gives out memory", 1),
    (BASE + "memory.cpp", "__mem_cb.free", "function that takes back memory", 1),
    (BASE + "memory.cpp", "__mem_cb.check_own", "function that checks memory", 1),
    (BASE + "class.cpp", "info->alloc", "function that makes an object", 1),
    (BASE + "class.cpp", "info->init", "function that sets up an object", 1),
    (BASE + "class.cpp", "info->destroy", "function that removes an object", 1),
    (GS + "GSgapp/GSgapp.cpp", "gapp->func", "job for every picture", 1),
    (GS + "GSgfxM/renderModule.cpp", "module->init", "set-up of a part of the picture", 1),
    (GS + "GSgfxM/render.cpp", "cur->callback", "function at the end of a picture", 1),
    (GS + "GSgfxM/token.cpp", "reg->callback", "function at a mark in the picture", 1),
]
CALL = re.compile(r"^(\s*)((?:[\w.\[\]]+ = )?(?:\([^()]*\))*(\w+)\()", re.S)
NOT_STEPS = {"if", "for", "while", "switch", "return", "sizeof"}


def body(text, name):
    """Where the function's body begins and ends."""
    m = re.search(r"^[\w \t*]*\b" + name + r"\([^;{}]*\)\s*\{", text, re.M)
    if not m:
        return None
    depth, at = 1, m.end()
    while depth:
        c = text[at]
        depth += (c == "{") - (c == "}")
        at += 1
    return m.end(), at - 1


def add_steps(text, name):
    """The text with a log call before every step of the function, and how many there are."""
    place = body(text, name)
    if not place:
        return text, 0
    out, count, blocks, begins = [], 0, [], True  # for each open block, whether it is a loop's
    for line in text[place[0]:place[1]].split("\n"):
        code = re.sub(r"//.*", "", line).strip()
        m = CALL.match(line)
        if begins and m and m[3] == "xd_stage":
            count += 1
        elif begins and m and m[3] not in NOT_STEPS and not any(blocks):
            count += 1
            line = f'{m[1]}xd_stage("{m[3]}"); {line[len(m[1]):]}'
        for c in re.findall(r"[{}]", code):
            if c == "{":
                blocks.append(bool(re.match(r"(\}\s*)?(for|while|do)\b", code)))
            elif blocks:
                blocks.pop()
        if code:
            begins = code[-1] in ";{}:" or code[0] == "#"
        out.append(line)
    return text[:place[0]] + "\n".join(out) + text[place[1]:], count


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    root, check = sys.argv[1], "--check" in sys.argv
    files, lost, spots = {}, [], 0

    def load(name):
        if name not in files:
            with open(os.path.join(root, name), encoding="utf-8", newline="") as f:
                files[name] = f.read()
        return files[name]

    for name, function, least in STEPS:
        files[name], count = add_steps(load(name), function)
        spots += count
        if count < least:
            lost.append(f"{name}: {function} has {count} steps, not {least}")
    for name, entry, what, often in TABLES:
        text = load(name)
        checked = f'XD_CALLBACK({entry}, "{what}")('
        count = text.count(checked)
        if not count:
            text, count = re.subn(r"(?<![\w.>])" + re.escape(entry) + r"\(", lambda m: checked, text)
            files[name] = text
        spots += count
        if count != often:
            lost.append(f"{name}: {entry} is called {count} times, not {often}")
    if lost:
        print("\n".join(lost))
        return 1
    if not check:
        for name, text in files.items():
            with open(os.path.join(root, name), "w", encoding="utf-8", newline="") as f:
                f.write(text)
    print(f"{spots} spots in {len(files)} files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
