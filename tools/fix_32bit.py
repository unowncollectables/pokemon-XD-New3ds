#!/usr/bin/env python3
"""Make a local checkout of the decomp use the right sizes on a 32-bit machine.

    tools/fix_32bit.py DECOMP            change the files in place
    tools/fix_32bit.py DECOMP --check    only say whether every spot is found

The decomp's portable code was written on 64-bit PCs. Where the game describes
one structure in two ways, the portable half counts with 8-byte pointers. On the
3DS a pointer has 4 bytes, as on the GameCube, so these spots must use the
GameCube's numbers. Some of them stop the compiler. The ones marked "quiet" do
not: without this they read and write the wrong places while the game runs.

Only conditions and numbers are changed. Running it twice does no harm, and a
spot that is no longer there is an error, not a skip.
"""
import os, re, sys

COND = "#if defined(__MWERKS__) || __SIZEOF_POINTER__ == 4 /* xd n3ds */"
NCOND = "#if !defined(__MWERKS__) && __SIZEOF_POINTER__ != 4 /* xd n3ds */"
FIGHT = "src/game/pxdvs/app/fight/"
GS = "src/game/pxdvs/GSAPI/"
PART = "src/game/maximum/GSAPI/particle/"
BASE = "src/game/maximum/GSAPI/baselib/"

# (file, text on the first lines of the block, quiet): take the GameCube half.
SWITCH = [
    ("include/game/fightfloor.h", "FIGHT_TRAINER_FIGHT_POKEMON  ", 0),
    ("include/game/fightfloor.h", "FIGHT_FLOOR_SIZE", 0),
    ("include/game/fightrecords.h", "FIGHT_OUT_POKEMON_SIZE", 0),
    ("include/game/gsgfxfifo.h", "pad[0x4C - 0x22]", 0),
    ("include/game/gsmemcell.h", "GSMEM_CELL_SIZE", 0),
    ("include/game/pecontainer.h", "PE_DL_SIZE", 1),
    ("include/game/menuCBWork.h", "u32 bgmCounter", 0),
    ("include/game/menuCBWork.h", "MenuCBCheckTrainerOrg", 0),
    ("include/game/menuCBWork.h", "MenuCBCheckDancer", 0),
    (PART + "psappsrt.cpp", "unk0[0x90]", 1),
    # Made 16 bytes too small, their set-up cleared the allocator's functions behind them.
    (BASE + "list.cpp", "unk0[0x2C]", 1),
    (BASE + "id.cpp", "unk0[0x2C]", 1),
    (GS + "GSmaterial/GSmaterial.cpp", "struct HSD_TObj {", 1),
    (GS + "GSpart/GSpart.cpp", "struct _HSD_MObj {", 1),
    (GS + "GSpart/GSpart.cpp", "struct _HSD_TObj {", 1),
    (GS + "GSparticle/peModel.cpp", "struct HSD_JObj {", 1),
    (GS + "GSparticle/peShape.cpp", "pad0[0x38]", 1),
    (GS + "GSlight/GSlight.cpp", "GSLIGHT_LOBJ_NEXT", 1),
    ("src/game/menuCB_externDB.cpp", "pad9C7C[0x1358]", 1),
    ("src/game/menuPcBoxNew.cpp", "pad0C[0x150]", 1),
    ("src/game/menuReliveHallTutorial.cpp", "reserved[0x30]", 1),
    (FIGHT + "fightMain.cpp", "struct FightActionWork {", 1),
    (FIGHT + "fightSeq/fightSeqWSWaza.cpp", "data[0x38]", 1),
    ("src/game/pxdvs/app/wazaSequence/wazaSequenceEntry.cpp", "_draft[0x28]", 1),
    ("src/game/pxdvs/app/wazaSequence/wazaSequenceEntry.cpp", "_draft[0x60]", 1),
]
# Blocks written the other way round.
SWITCH_NOT = [
    ("include/game/menuCBWork.h", "u32 bgmCounter"),
    # Four bytes that only a PC's bigger pointers need, in front of everything else
    (GS + "GScamera/GScamera.cpp", "u32 pcPad"),
    (BASE + "fog.cpp", "u32 pcPad"),
]

FFD = "include/game/pxdvs/app/fight/fightFloorData.h"
PEOPLE = "src/game/pxdvs/app/people/"
# (file, pattern with the 64-bit number as its group, number with 4-byte pointers)
NUMBER = [
    (FFD, r"FIGHT_FLOOR, attackPokemon\) == (0x\w+)", "FIGHT_FLOOR_SIDES_END"),
    (FFD, r"FIGHT_FLOOR, attackMsgId\) == (0x\w+)", "FIGHT_FLOOR_SIDES_END + 0x34"),
    (FFD, r"FIGHT_FLOOR, fightPokemonEntryCnt\) == (0x\w+)", "FIGHT_FLOOR_SIDES_END + 0x4C"),
    (FFD, r"FIGHT_FLOOR, fightOutPokemon\) == (0x\w+)", "FIGHT_FLOOR_SIDES_END + 0x50"),
    (FFD, r"FIGHT_FLOOR, firstAttackRnd\) == (0x\w+)", "FIGHT_FLOOR_SIDES_END + 0x70"),
    (FFD, r"FIGHT_FLOOR, stock\) == (0x\w+)", "FIGHT_FLOOR_SIDES_END + 0x74"),
    ("include/game/gstexture.h", r"define GSTEXTURE_PC_TLUTDATA (0x70)", "0x48"),
    ("include/game/gstexture.h", r"define GSTEXTURE_PC_TEXOBJ (0x80)", "0x54"),
    # The texture objects are the console's own; the bigger ones belong to a PC's graphics library.
    ("include/game/gstexture.h", r"define GSTEXTURE_PC_TEXOBJ_SIZE (0x40)", "0x20"),
    ("include/game/gstexture.h", r"define GSTEXTURE_PC_TLUTOBJ_SIZE (0x28)", "0x0C"),
    ("include/game/gstexture.h", r"define GSTEXTURE_PC_TLUTOBJ (0xC0)", "0x54 + GSTEXTURE_PC_TEXOBJ_SIZE"),
    ("include/game/gstexture.h", r"define GSTEXTURE_PC_SIZE (0xF0)", "GSTEXTURE_PC_TLUTOBJ + GSTEXTURE_PC_TLUTOBJ_SIZE + 4"),
    ("include/game/gstexture.h", r"pad60\[0x80 - (0x60)\]", "0x5C"),
    (GS + "GSgfxM/layerState.cpp", r"GSTEXTURE_PC_TEXOBJ - GSTEXTURE_PC_TLUTDATA - (8)\]", "4"),
    ("src/game/menuDataBios.cpp", r"sizeof\(MenuData\) == (0x\w+)", "0x1C"),
    ("src/game/menuDataBios.cpp", r"sizeof\(MenuItem\) == (0x\w+)", "0x1C"),
    (FIGHT + "fightGSfloor.cpp", r"sizeof\(battleGrid\) == (0x\w+)", "0x44"),
    ("src/game/pxdvs/app/wazaSequence/billboard.cpp", r"sizeof\(billboardEffect\) == (0x\w+)", "0x28"),
    ("src/game/pxdvs/app/wazaSequence/leaffx.cpp", r"sizeof\(leafEffect\) == (0x\w+)", "0x60"),
    (PEOPLE + "people.cpp", r"tagPeopleWork, moveType\) == (0x\w+)", "0x54"),
    (PEOPLE + "people.cpp", r"tagPeopleWork, pointCount\) == (0x\w+)", "0x74"),
    (PEOPLE + "people.cpp", r"tagPeopleWork, points\) == (0x\w+)", "0x78"),
    (PEOPLE + "people.cpp", r"tagPeopleWork, f7C\) == (0x\w+)", "0x7C"),
    (PEOPLE + "peopleWalkList.cpp", r"People, moveMode\) == (0x\w+)", "0x54"),
    (PEOPLE + "peopleWalkList.cpp", r"People, walkListMax\) == (0x\w+)", "0x74"),
    (PEOPLE + "peopleWalkList.cpp", r"People, walkList\) == (0x\w+)", "0x78"),
    (PEOPLE + "peopleWalkList.cpp", r"People, walkListStrict\) == (0x\w+)", "0x7C"),
    # The particle's description in the headers is two fields longer than XD's own.
    (PART + "pslist.cpp", r"pad1E\[(0xB8) - 0x1E\]", "0x9C"),
    (PART + "psdisp.cpp", r"sizeof\(HSD_Particle\) == (0x\w+)", "0x9C"),
    (PART + "psdisp.cpp", r"HSD_Generator, pos\) == (0x\w+)", "0x20"),
    (PART + "psdisp.cpp", r"HSD_Generator, camera\) == (0x\w+)", "0x88"),
    (PART + "psdisp.cpp", r"HSD_Generator, flags\) == (0x\w+)", "0x8C"),
    (PART + "psdisp.cpp", r"HSD_Generator, jobj\) == (0x\w+)", "0xA8"),
]

# Functions declared both `static` and not. clang lets it pass, GCC (and so
# devkitARM) does not.
STATIC = [
    (PART + "psdisp.cpp", ["setVtxDesc"]),
    ("src/game/maximum/GSAPI/baselib/lobj.cpp", ["LObjUpdateFunc"]),
    ("src/game/maximum/GSAPI/baselib/texp.cpp", ["HSD_TExpSetReg"]),
    ("src/game/maximum/GSAPI/baselib/texpdag.cpp", ["assign_reg", "order_dag", "CalcDistance", "make_full_dependancy_mtx"]),
    ("src/game/maximum/GSAPI/baselib/texpopt.cpp", ["SimplifySrc", "SimplifyThis", "SimplifyByMerge"]),
    (FIGHT + "fightSeq/fightSeq.cpp", ["xg_motoPokemon", "xg_rel_80B9ADF8", "xg_rel_80B9A05C",
                                       "xg_fightSeqFightOutPokemonTokuseiCheckWazaHitBefore"]),
]


def find_block(text, marker, cond):
    """The #if line whose block mentions the marker within its first two lines."""
    for m in re.finditer(r"^[ \t]*(" + cond + r"|" + re.escape(COND if "n" not in cond[:8] else NCOND) + r")[ \t]*\n((?:.*\n){2})", text, re.M):
        if marker in m.group(2):
            return m
    return None


def main():
    root, check = sys.argv[1], "--check" in sys.argv
    files, lost = {}, []

    def load(name):
        if name not in files:
            files[name] = open(os.path.join(root, name), encoding="utf-8", newline="").read()
        return files[name]

    for name, marker, _ in SWITCH:
        t = load(name)
        m = find_block(t, marker, "#ifdef __MWERKS__")
        if not m:
            lost.append((name, marker))
        else:
            files[name] = t[: m.start(1)] + COND + t[m.end(1):]
    for name, marker in SWITCH_NOT:
        t = load(name)
        m = find_block(t, marker, "#ifndef __MWERKS__")
        if not m:
            lost.append((name, marker))
        else:
            files[name] = t[: m.start(1)] + NCOND + t[m.end(1):]
    for name, pattern, small in NUMBER:
        t = load(name)
        group = re.search(r"(?<!\\)\(.*?(?<!\\)\)", pattern).group(0)
        done = pattern.replace(group, re.escape("(__SIZEOF_POINTER__ == 4 ? %s : " % small) + group + r"\)")
        if re.search(done, t):
            continue
        m = re.search(pattern, t)
        if not m:
            lost.append((name, pattern))
            continue
        files[name] = t[: m.start(1)] + "(__SIZEOF_POINTER__ == 4 ? %s : %s)" % (small, m.group(1)) + t[m.end(1):]
    for name, functions in STATIC:
        for f in functions:
            t = load(name)
            line = r"^((?:extern \"C\" )?)static (?:inline )?(?=[^;{}()=\n]*\b%s\()" % f
            if re.search(line, t, re.M):
                files[name] = re.sub(line, r"\1/* xd n3ds */ ", t, flags=re.M)
            elif not re.search(r"xd n3ds \*/ [^;{}()=\n]*\b%s\(" % f, t):
                lost.append((name, f))
    if lost:
        for l in lost:
            print("not found: %s: %s" % l)
        return 1
    if not check:
        for name, t in files.items():
            open(os.path.join(root, name), "w", encoding="utf-8", newline="").write(t)
    print("%d spots in %d files" % (len(SWITCH) + len(SWITCH_NOT) + len(NUMBER) + sum(len(f) for _, f in STATIC), len(files)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
