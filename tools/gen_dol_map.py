#!/usr/bin/env python3
"""Make the two lists that tie the player's main.dol to our build.

    tools/gen_dol_map.py --symbols SYMBOLS --source DIR --nm FILE --out dol_map.s

  --symbols  the decomp's config/GXXE01/symbols.txt (config.yml beside it is read too)
  --source   the decomp's src folder, searched for the names the game asks for
  --nm       output of `nm` over the game's compiled files or the linked program
  --out      assembler source for the build (devkitARM's or any other)

xd_dol_symbols: names the game looks up in main.dol, with their address there.
xd_dol_map: original address -> our own variable or function, for the battle
scripts in main.dol and the modules on the disc, which point at them.

Names the C++ compiler has changed (methods, overloaded functions) do not match
the console's spelling and are left out; reaching one stops the game with the
address. The output is made on the builder's own machine and is not part of the
port's source.
"""
import argparse, os, re, sys

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
for a in ("--symbols", "--source", "--nm", "--out"):
    ap.add_argument(a, required=True)
o = ap.parse_args()

LINE = re.compile(r"(\S+) = \.?(\w+):0x([0-9A-Fa-f]{8}); // (.*)")
symbols, twice = {}, set()
for line in open(o.symbols, encoding="utf-8"):
    m = LINE.match(line)
    if not m:
        continue
    name, section, address, rest = m.groups()
    size = re.search(r"size:0x([0-9A-Fa-f]+)", rest)
    name = re.sub(r"\$\d+$", "", name)  # a local of a function has a number behind its name
    if name in symbols:
        twice.add(name)  # local names can repeat; those cannot be told apart
    symbols[name] = (int(address, 16), int(size.group(1), 16) if size else 0, section)

# A few tables have only an address for a name there; the extraction list next
# to it (config.yml) knows them by file name.
config = os.path.join(os.path.dirname(o.symbols), "config.yml")
if os.path.exists(config):
    for symbol, name in re.findall(r"- symbol: (\S+)\n\s+binary: \S*?(\w+)\.bin", open(config, encoding="utf-8").read()):
        if name not in symbols and symbol in symbols:
            symbols[name] = symbols[symbol]

# The variables that each room's module fills are one unnamed stretch there. The
# decomp keeps them as an array under this name.
start, end = symbols["floordata"][0] + 4, symbols["pokemon_data_number"][0]
symbols["relglobal_unk270"] = (start, end - start, "sbss")
# Two more without a name, which no file of the game reads: a pair beside
# table_res, and a word behind pokemon_data.
symbols["relglobal_unk48"] = (symbols["table_res_number"][0] - 8, 8, "sbss")
symbols["relglobal_unk1E74"] = (symbols["pokemon_data"][0] + 4, 4, "sbss")

asked = set()
for root, _, names in os.walk(o.source):
    for n in names:
        if n.endswith((".c", ".cpp", ".h", ".hpp")):
            asked |= set(re.findall(r'(?:PortXD_GetDolTable|_portGetDolTableLang)\("(\w+)"\)', open(os.path.join(root, n), encoding="utf-8", errors="ignore").read()))
lost = sorted(n for n in asked if n not in symbols or n in twice)
if lost or not asked:
    sys.exit("not in the symbol list, or there twice: " + ", ".join(lost or ["(no names found in the source)"]))

ours = {}
for line in open(o.nm, encoding="utf-8"):
    t = line.split()
    if len(t) == 3 and len(t[1]) == 1 and t[1] in "TDBRCVW":
        ours[t[2]] = t[1]
pairs = sorted((symbols[n][0], n) for n in ours if n in symbols and n not in twice)
functions = sum(symbols[n][2] == "text" for _, n in pairs)

with open(o.out, "w", encoding="utf-8", newline="\n") as f:
    w = f.write
    w('/* Made by tools/gen_dol_map.py. Do not edit, do not publish. */\n')
    w('.section .rodata\n.balign 4\n.globl xd_dol_symbols\nxd_dol_symbols:\n')
    for i, n in enumerate(sorted(asked)):
        w(f"    .4byte .Lname{i}, 0x{symbols[n][0]:08X}, 0x{symbols[n][1]:X} /* {n} */\n")
    w(f".globl xd_dol_symbol_count\nxd_dol_symbol_count: .4byte {len(asked)}\n")
    w(f".globl xd_dol_map_count\nxd_dol_map_count: .4byte {len(pairs)}\n")
    for i, n in enumerate(sorted(asked)):
        w(f'.Lname{i}: .asciz "{n}"\n')
    w('.section .data.rel.ro,"aw",%progbits\n.balign 4\n.globl xd_dol_map\nxd_dol_map:\n')
    for a, n in pairs:
        w(f'    .4byte 0x{a:08X}, 0x{0 if symbols[n][2] == "text" else symbols[n][1]:X}, "{n}"\n')
print(f"{len(asked)} names looked up; {len(pairs)} addresses mapped "
      f"({functions} functions, {len(pairs) - functions} variables and tables)")
