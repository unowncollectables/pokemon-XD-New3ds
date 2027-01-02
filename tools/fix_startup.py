#!/usr/bin/env python3
"""Make a local checkout of the decomp tell how far it starts.

    tools/fix_startup.py DECOMP            change the files in place
    tools/fix_startup.py DECOMP --check    only say whether every spot is found

Three things, all for log.txt and the lower screen of the 3DS:

* In the functions the game starts with, a line in the log before every step that
  isn't repeated: the name of the function that is about to be called, and the time.
* Where the game calls a function through a table that was filled at the start, the
  address is looked at first. A bad one stops with a message that says which table
  it was, instead of a jump to nowhere.

* A line for each menu and what was chosen in it, each message, room, script, battle and
  movie, and what the game's own log says, which the finished game throws away.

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
# (file, a piece of text that stands there once, what comes right behind it)
APP = "src/game/pxdvs/app/"
NOTES = [
    (APP + "menu/menu.cpp", "    window = windowOpen(cursor_out, menu_id, parent_id, close_flags, open_param, args);\n",
     '    xd_note("menu", "%X opens", (unsigned)menu_id);\n'),
    (APP + "menu/menu.cpp", "        value = windowGetValue(menu_id);\n",
     '        xd_note("menu", "%X gives %d", (unsigned)menu_id, (int)value);\n'),
    ("src/game/menuSub.cpp", "    windowCheckCursor(menuID, 1);\n    result = windowGetValue(menuID);\n",
     '    xd_note("menu", "%X answers %s", (unsigned)menuID, result == 0 ? "yes" : result == 1 ? "no" : "nothing");\n'),
    ("src/game/menuTitle.cpp", "        if (FlashSystemGetNowFrame(0x1FE03000) >= temp_r31) {\n",
     '            xd_note("title", "is ready");\n'),
    ("src/game/menuTitle.cpp", "        if ((s32) (windowGetKeyInfo()->trg & 0x810) != 0) {\n",
     '            xd_note("title", "takes the button");\n'),
    ("src/game/menuLogoDemo.cpp", "            GSmovieStop(0x7dc);\n", '            xd_note("movie", "a button ends it");\n'),
    (APP + "hero/heroMove.cpp", "    if (HeroMove.autoEvent[0] != 0) {\n        return 0;\n    }\n",
     "    { Vec3 here; heroMoveGetHeroPos((GSvec*)&here); xd_hero(here.x, here.z); }\n"),
    (GS + "GSinput/GSinput.cpp", "    memcpy(&d->cur, &d->raw, sizeof(PADStatus));\n", "    if (pad == 1) xd_pad_seen();\n"),
    (GS + "GSmsg/GSmsg.cpp", "s32 GSmsgExec(u32 key, u8 layer, u8 talkSE)\n{\n",
     '    xd_note("text", "%X", (unsigned)key);\n'),
    (APP + "floor/floorManager.cpp", "    m_modules->executeAll(floorDataBiosGetFloorID(floor), FLOOR_STATE_1, FLOOR_MODULE_TYPE_0, mode, -1);\n",
     "    xd_room(floorDataBiosGetFloorID(floor), floorDataBiosGetFloorKind(floor), fsys);\n"),
    (APP + "floor/floorManager.cpp", "    } else {\n        stack->setUpdateState(FLOOR_STATE_4);\n    }\n    floorExecFadeIn();\n",
     "    xd_room(stack->getFloorID(), 0, 0);\n"),
    (GS + "GSScript/tiga.cpp", "    TPCCode* code = getIdToCodeAdress(id);\n",
     '    if (id < funcCount) xd_note("script", "%s", (const char*)funcs[id].name);\n'),
    (GS + "GSmovie/GSmovie.cpp", "void GSmoviePlay(u32 id, s8 onMemory, s8 loop, struct GStexture* tex) {\n",
     '    xd_note("movie", "%u", (unsigned)id);\n'),
    (APP + "fight/fightEncount.cpp", "        PortXD_OnBattleStart(id);\n    }\n#endif\n",
     '    xd_note("battle", "%u begins", (unsigned)id);\n'),
    (APP + "fight/fightEncount.cpp", "    floorSetPrevFloorID(floorId);\n    GSfsysFree(0x842);\n",
     '    xd_note("battle", "%u is over, result %u", (unsigned)id, (unsigned)fightGetFightResultId());\n'),
    (GS + "GSlogM/GSlog.cpp", "void GSlogWrite(const char* fmt, ...) {",
     " va_list args; va_start(args, fmt); xd_game_says(fmt, args); va_end(args); "),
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
    for name, before, note in NOTES:
        text = load(name)
        if text.count(before) != 1:
            lost.append(f"{name}: {before.strip().splitlines()[0]} is there {text.count(before)} times, not once")
        elif before + note not in text:
            files[name] = text.replace(before, before + note)
        spots += 1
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
