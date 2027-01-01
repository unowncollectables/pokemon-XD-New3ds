# Saves: the same file on a GameCube, in Dolphin and on the 3DS

**State:** XD's save converts in both directions, and the port's memory card now always holds a
GameCube save. Tested on a PC with made-up saves and with the game's own save code, built once as
on a 3DS and once as on a GameCube. No real save, GameCube, Dolphin or 3DS has been involved yet.
Only the American version is covered.

## How it works

The port keeps every part of the save where the GameCube has it. Only the numbers differ: the
GameCube stores a number's high byte first, the 3DS its low byte first. A plain swap of the file
does not work, because

- the 0x27FD0 bytes of each save slot are scrambled with a key stored in it, in steps of 16 bits,
- 16-bit, 32-bit and 64-bit numbers, single bytes and flag bits stand side by side, so each needs
  its own treatment, and
- some parts have the high byte first in the port too: the first 8 bytes of a Shadow Pokemon entry,
  and what the scripts, the people and the camera of the current room store.

So a slot is opened, checked, changed field by field, given new check sums and closed again. The
key stays, and so does everything the game does not use.

| File | What it does |
| --- | --- |
| `platform/n3ds/card/xd_save_map.c` | What every byte of a save is. The tables below are printed from it |
| `platform/n3ds/card/xd_save.c` | Opens, checks, converts and closes a slot, and the file's start with name and pictures |
| `platform/n3ds/card/xd_save_card.c` | Called by `card.c` when the game reads or writes its own file |
| `tools/xd_saveconv.c` | The same for files on a PC |

`card.c` sends only the file `PokemonXD` of game `GXXE`, maker `01`, 0x56000 bytes, through this.
The game sees its own order, and the card holds the GameCube's. A slot that an earlier build of
the port left in the 3DS's order is still read, and becomes a GameCube slot at the next save.

## Using a save

The port's card, `save/MemoryCardA.USA.raw`, is a memory card image that Dolphin can open as it
is. To move one save:

```sh
xd_saveconv info    SAVE                    # what is in it, and whether it is whole
xd_saveconv export  MemoryCardA.USA.raw XD.gci     # for Dolphin or a card tool
xd_saveconv import  XD.gci CARD.raw NEW.raw        # onto a card that has no XD save yet
xd_saveconv console OLD NEW                 # a .gci or .raw in the 3DS's order to the GameCube's
xd_saveconv port    OLD NEW                 # and the other way
xd_saveconv map                             # the tables below
```

It never writes to the file it reads, and never over a file that exists.

## What is refused

The tool then says why, writes nothing and leaves the file alone. In the port, a read or write
that cannot be converted stops the program with the reason before anything reaches the card.

- European and Japanese saves. Their files look alike but nobody has checked their layout here.
- A file that is cut off, is another game's, or is no `.gci` or card image.
- A save in which no slot has right check sums. With one good slot the other is kept as it is and
  reported; the game goes back to the good one, as it does on a GameCube.
- A slot with right sums whose sections have other sizes or places than the game writes, or whose
  saved room holds a part this code does not know.

**The memory card's serial number.** Each save holds the number of the card it was made on. As the
game's code reads, that does not get in the way of a moved save: loading doesn't look at it, and
before the game saves over a file it compares the number of the save it is playing with the one in
that file. Then it writes the number of the card that is in. The conversion leaves it alone.

## How it was tested

`tests/saves/run_tests.py`, all with made-up saves, 24,209 checks, built four ways (gcc and clang,
with and without optimisation, one with memory checkers):

- the field map covers every byte once,
- a save made in one order and the same save made separately in the other convert into each other
  byte for byte, and back,
- 300 damaged spots in each order, slots cut off after every block, wrong sums, wrong sizes and
  odd rooms are found and never pass as a whole save,
- the PC tool, 85 checks more: whole cards, a save in scattered pieces, damaged directories, full
  cards, all refusals.

`tests/system/test_card_save.c` does it through the card calls that the game uses, including the
two-step save of a trade and a power cut in the middle.

`tests/saves/game_source/run.py` needs `XD_DECOMP`, clang and ld.lld. It compiles 37 of the game's
own files twice, for a processor like the 3DS's and for a GameCube-like one with the high byte
first, which a small interpreter runs. Each side fills a save through 358 of the game's own
functions and saves it with the game's own card code, the saved room included. The PC tool
converts the file, and the other side loads it.

- All 41,199 values that the game then reads are the same, in both directions, for three sets of
  numbers.
- The 71,696 bytes the loaded save takes in memory are the same as from a save made there, not
  counting gaps.
- A GameCube save, loaded, saved again by the port and converted back gives the same values. Only
  the Pokemon check sums that the game makes while saving are left out of the comparison.
- To see whether the test would notice a mistake, each of the 106 entries of the field map was made
  wrong in turn, and each of 7 parts of the saved room. The game's code noticed 103 entries and
  all 7 parts. The other three are a number the game never reads back (`game` 0x20), a name no code uses
  (`player` 0x16) and a single byte (`Pokemon` 0xBC), which has no order.

The game's tests of the system layer pass with this in place as well.

## What only the real thing can show

1. **A real save.** Whether anything stands in the bytes marked NOT KNOWN, and whether a real room
   stores only the three parts known here (people 0x13, collision 0x14, camera 0x15). Run
   `xd_saveconv info` on one: it reports both. A new part would be refused, not guessed.
2. **Dolphin or a GameCube loading a converted save**, and the port loading one of theirs. The
   processor in the tests runs the game's code but is not a GameCube.
3. **The real card.** Moving a `.gci` with its no-copy and no-move marks onto a real memory card is
   up to the card tool.
4. **Time on a 3DS.** To find the newer slot the game reads 0x200 bytes of each; the port has to
   open the whole slot, 0x28000 bytes, each time. Not measured. The part takes 320 KB of memory
   while the game runs.
5. **The 3DS compiler.** The files compile for its processor with clang and with devkitARM. They have not run there.

## Differences from earlier notes

- "Nobody has done this" was wrong: the PC port converts saves too. Its code was read only after
  this was finished, to compare which bytes count as numbers. The two agree on every field that
  the game uses. The one difference is `player` 0x8E2, two bytes that no code touches: the PC port
  swaps them and this code leaves them and reports them.
- A saved person without a model takes 20 bytes when the game writes it and 16 when it reads it, so
  people after such a one are misread. That is the original game's own mistake and happens the
  same way on both machines. The conversion doesn't touch it.

## Not known

These bytes are read and written by no code found in the decomp. They are left as they are, and the tool
says so when they are not zero: `game` 0x04 and 0x42, `player` 0x8E2 and 0x95D, `Pokemon` 0x1B
and 0xBD, `PC` 0xBC10, `mail` 0x47, `Shadow Pokemon` 0x08, 0x12 and 0x41, `flags` 0x6B0. Four
reserved sections (0x3C00 bytes) are never written by the game either and stay as they are.
`game` 0x20 is a float by the way it is declared; what it is for is not known.

Facts came from the public decompilation of XD, which was read and not copied: its save, card,
Pokemon, script and floor code.

## Field map


### game, a section (0x88 bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 4 | bytes | version, generation, area and language |
| 0x4 | 4 | NOT KNOWN | never used |
| 0x8 | 1 | 64-bit | serial number of the memory card |
| 0x10 | 1 | 32-bit | how often saved |
| 0x14 | 1 | 32-bit | random number of the save |
| 0x18 | 1 | 32-bit | sum over part of the console's memory |
| 0x1C | 1 | 32-bit | room |
| 0x20 | 1 | 32-bit | float, purpose unknown |
| 0x24 | 1 | 32-bit | room before |
| 0x28 | 4 | bytes | entrance, vibration, sound, language settings |
| 0x2C | 4 | unused gap | gap |
| 0x30 | 1 | 64-bit | play time (double) |
| 0x38 | 1 | 32-bit | sum over the file's first 8 bytes |
| 0x3C | 4 | unused gap | gap |
| 0x40 | 1 | 16-bit | 16 flags |
| 0x42 | 70 | NOT KNOWN | never used |

### player, a section (0x978 bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 11 | 16-bit | name |
| 0x16 | 11 | 16-bit | second name, never used |
| 0x2C | 1 | 32-bit | trainer number |
| 0x30 | 6 | see its table | party |
| 0x4C8 | 60 | 16-bit | items |
| 0x540 | 86 | 16-bit | key items |
| 0x5EC | 32 | 16-bit | balls |
| 0x62C | 128 | 16-bit | TMs |
| 0x72C | 92 | 16-bit | berries |
| 0x7E4 | 6 | 16-bit | colognes |
| 0x7F0 | 120 | 16-bit | battle CDs |
| 0x8E0 | 2 | bytes | sex, home |
| 0x8E2 | 2 | NOT KNOWN | never used |
| 0x8E4 | 3 | 32-bit | money, coupons, coupons ever |
| 0x8F0 | 9 | bytes | eight badges, partner flag |
| 0x8F9 | 1 | unused gap | gap |
| 0x8FA | 20 | 16-bit | partner's items |
| 0x922 | 11 | 16-bit | partner's name |
| 0x938 | 2 | bytes | Shadow Pokemon met, follower |
| 0x93A | 1 | 16-bit | direction faced |
| 0x93C | 3 | 32-bit | position (three floats) |
| 0x948 | 4 | 32-bit | steps, follower's resource, group and object |
| 0x958 | 2 | bytes | follower's detail, player's style |
| 0x95A | 1 | 16-bit | room to return to after a battle |
| 0x95C | 1 | bytes | its entrance |
| 0x95D | 27 | NOT KNOWN | never used |

### Pokemon (0xC4 bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 1 | 16-bit | species |
| 0x2 | 1 | 16-bit | held item |
| 0x4 | 1 | 16-bit | current HP |
| 0x6 | 1 | 16-bit | friendship |
| 0x8 | 1 | 16-bit | place caught |
| 0xA | 1 | 16-bit | spare value 1 |
| 0xC | 1 | 16-bit | spare value 2 |
| 0xE | 13 | bytes | level and ball when caught, trainer's sex, level, fur, Pokerus, box marks, mail, condition and its counters, spare flag |
| 0x1B | 2 | NOT KNOWN | never used |
| 0x1D | 1 | bytes | egg, ability and bad-egg flags (bits) |
| 0x1E | 2 | unused gap | gap |
| 0x20 | 1 | 32-bit | experience |
| 0x24 | 1 | 32-bit | trainer's number |
| 0x28 | 1 | 32-bit | personality number |
| 0x2C | 1 | 32-bit | spare condition value |
| 0x30 | 1 | 32-bit | received at an event |
| 0x34 | 4 | bytes | version, generation, area and language of origin |
| 0x38 | 11 | 16-bit | trainer's name |
| 0x4E | 11 | 16-bit | nickname |
| 0x64 | 11 | 16-bit | original name |
| 0x7A | 2 | unused gap | gap |
| 0x7C | 1 | 32-bit | ribbons (bits of one 32-bit number) |
| 0x80 | 1 | 16-bit | move 1 |
| 0x82 | 2 | bytes | PP and PP Ups 1 |
| 0x84 | 1 | 16-bit | move 2 |
| 0x86 | 2 | bytes | PP and PP Ups 2 |
| 0x88 | 1 | 16-bit | move 3 |
| 0x8A | 2 | bytes | PP and PP Ups 3 |
| 0x8C | 1 | 16-bit | move 4 |
| 0x8E | 2 | bytes | PP and PP Ups 4 |
| 0x90 | 6 | 16-bit | six stats |
| 0x9C | 6 | 16-bit | six effort values |
| 0xA8 | 16 | bytes | six individual values, two sets of five contest values |
| 0xB8 | 1 | 16-bit | opponent's Pokemon entry |
| 0xBA | 1 | 16-bit | Shadow Pokemon entry |
| 0xBC | 1 | bytes | combo partner |
| 0xBD | 7 | NOT KNOWN | never used |

### PC, a section (0xBC50 bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 8 | see its table | boxes |
| 0xB860 | 470 | 16-bit | stored items |
| 0xBC0C | 1 | 32-bit | box last looked at |
| 0xBC10 | 64 | NOT KNOWN | never used |

### box (0x170C bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 9 | 16-bit | name |
| 0x12 | 2 | unused gap | gap |
| 0x14 | 30 | see its table | Pokemon |

### P*DA mail, a section (0x4A bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 32 | 16-bit | mails received |
| 0x40 | 1 | 16-bit | how many |
| 0x42 | 5 | bytes | read marks (bits, by byte), sorting |
| 0x47 | 1 | NOT KNOWN | never used |
| 0x48 | 1 | 16-bit | mails sent |

### day care, a section (0xCC bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 2 | bytes | in use, level when left |
| 0x2 | 1 | 16-bit | steps |
| 0x4 | 1 | 32-bit | Shadow value when left |
| 0x8 | 1 | see its table | Pokemon |

### strategy memo, a section (0x1774 bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 1 | 16-bit | how many |
| 0x2 | 2 | unused gap | gap |
| 0x4 | 500 | see its table | entries |

### memo entry (0xC bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 1 | 16-bit | species and new mark |
| 0x2 | 2 | unused gap | gap |
| 0x4 | 2 | 32-bit | trainer's and personality number |

### battle rules, a section (0x364 bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 6 | see its table | rules |
| 0x360 | 1 | bytes | battle in progress |
| 0x361 | 3 | unused gap | gap |

### battle rule (0x90 bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 4 | 16-bit | levels |
| 0x8 | 1 | 32-bit | level total |
| 0xC | 8 | bytes | clauses |
| 0x14 | 2 | 16-bit | time limits |
| 0x18 | 2 | bytes | clauses |
| 0x1A | 2 | 16-bit | settings |
| 0x1E | 21 | 16-bit | name |
| 0x48 | 2 | 32-bit | settings |
| 0x50 | 1 | 16-bit | validity mark |
| 0x52 | 60 | bytes | items allowed |
| 0x8E | 1 | 16-bit | setting |

### Shadow Pokemon list, a section (0x2400 bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 128 | see its table | entries |

### Shadow Pokemon (0x48 bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 8 | bytes | state, place, reverse mode, new moves, ball, stored experience (bits, kept high byte first) |
| 0x8 | 3 | NOT KNOWN | never used |
| 0xB | 6 | bytes | six individual values |
| 0x11 | 1 | bytes | box or slot |
| 0x12 | 1 | NOT KNOWN | never used |
| 0x13 | 1 | bytes | order met |
| 0x14 | 4 | 16-bit | trainer, room, stored friendship, species |
| 0x1C | 3 | 32-bit | personality number, time caught or fled, Shadow value |
| 0x28 | 11 | 16-bit | trainer's name |
| 0x3E | 1 | 16-bit | own number |
| 0x40 | 1 | bytes | reverse mode pattern |
| 0x41 | 3 | NOT KNOWN | never used |
| 0x44 | 1 | 32-bit | steps |

### flags, a section (0x6B4 bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 8 | 32-bit | story flags, set 1 |
| 0x20 | 32 | 32-bit | story flags, set 2 |
| 0xA0 | 384 | 32-bit | story flags, set 3 |
| 0x6A0 | 2 | 32-bit | battle CDs sold out |
| 0x6A8 | 2 | 32-bit | battle bingo: tried and won, bonus won |
| 0x6B0 | 4 | NOT KNOWN | never used |

### special ribbons, a section (0xB bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 11 | bytes | special ribbons |

### purify chamber, a section (0x2298 bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 9 | see its table | sets |

### purify chamber set (0x3D8 bytes)

| At | Count | Type | What |
| --- | --- | --- | --- |
| 0x0 | 5 | see its table | four around, one in the middle |
| 0x3D4 | 1 | bytes | just purified |
| 0x3D5 | 3 | unused gap | gap |
