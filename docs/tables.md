# The game's data tables

XD keeps its species, moves, items, battles, rooms, shops and sounds in tables that come from a
module on the disc, `common_rel`. They are written in the console's byte order. The game's
portable code reads 69 of them as if they were in the machine's own order, so on a 3DS every
number wider than a byte would come out wrong. This part turns exactly those tables round.

**State:** tested on a PC with made-up tables, and with the game's own functions reading them.
devkitARM builds it. In the emulator Azahar it converted the tables of the real modules 88 and 1, 61
tables with 11,827 rows, and every check held. What the game then reads from them has not been seen yet.

## How it works

On the 3DS the game's structures have the same sizes and gaps as on the console, so a table is
converted where it lies. Nothing moves, and pointers from one table into another stay right.

1. `os/os_rel.c` loads and links a module, and `os/os_prolog.c` carries out its start code. That code stores the
   place and the count of each table in variables of the main program.
2. Each store goes to `xd_tables_store()`. The variable says which table it is. That is why it
   makes no difference where in the module a table lies, or which module brings it.
3. When the module is done, `xd_tables_linked()` checks all of its tables, then swaps the bytes
   of each field by the row descriptions in `xd_table_list.h`. It logs how many tables and rows
   it converted.

| File | What it does |
| --- | --- |
| `platform/n3ds/tables/xd_table_list.h` | Each table and what a row looks like. No values. |
| `platform/n3ds/tables/xd_tables.c`, `.h` | The checks and the conversion |
| `tests/tables/` | The tests. `table_tests.py` runs them. |

Rooms' modules also store the addresses of their lists (people, lights, positions and so on).
The game reads those variables with its big-endian helpers, so they are stored that way round.
Before, the address list did not have them, and the first room would have stopped the game.

## When something is wrong

The program stops and says which module, table and row. It never goes on with a guess. `log.txt` gets a `problem:` line for
everything that is wrong with a module, not only the first thing. It checks:

- that every variable a module fills is a known one, and is filled once
- that a table comes with its count, and a count with its table
- that all rows lie inside the module, aligned, and that no two tables overlap
- that every address the module's link list puts into a table lands on an address field, and that
  every address field in use got its address from there
- that `esabadata` points at one of the wild Pokemon lists, and that those have rows and a count
- that pointers which are filled in only while the game runs are empty

A number that is wrong but possible, such as a species with a changed attack value, can't be told
from a right one.

## The tables

A row reads like `2b h 3(b b h)`: `b` is a byte (bit fields too), `h` 16 bits, `w` 32 bits or a
float, `a` an address kept as a number, `p` a pointer, `n` a pointer that is empty on the disc. The
number before it is the size of the row in bytes. "Read in" names the game's source files that use
the table. The last column says whether game code read a converted made-up table in the tests:
"functions" are those that return one field, each checked against the value that was put in.

Every row was also compared, byte by byte, with what the compiler makes of the game's structures.
All 69 match.

### Pokemon, moves, items

| Table | Holds | Row | Structure | Read in | Game code run on it |
| --- | --- | --- | --- | --- | --- |
| `pokemon_data` | Species: base stats, types, abilities, moves by level, evolutions, model | 292: `4b 5h 2b 3h 2b 6w 74b 2h 8h 12h 5(2b 2h) 20(2b h) 2(2b h w)` | `PokemonData` | pokemonBios, pokemonStatusPokemon | 22 functions |
| `waza_data` | Moves: power, accuracy, PP, type, effect, texts | 56: `24b 4h 5w 4b` | `WazaData` | wazaBios | 50 functions |
| `item_data_index` | Item number to row of the next table | 2: `h` |  | itemBios | own test |
| `item_data_prime` | Items: price, kind, texts, the two functions that use it | 40: `6b 5h 3w 2a 4b` | `ItemDataBiosRef` | itemBios | 4 functions and own test |
| `pokemon_seikaku_data` | Natures | 40: `20b w 16b` | `PokemonSeikakuDataBios` | pokemonBios | 5 functions |
| `pokemon_seikaku_rate_data` | Stat factors of natures | 2: `2b` | `PokemonSeikakuRateBios` | pokemonBios | 2 functions |
| `pokemon_dp_filter_data` | A signed step for each entry | 1: `b` |  | pokemonBios | own test |
| `legendPokemonData` | Species that count as legendary | 2: `h` |  | menuCB_Rule, pokemonStatusPokemon | own test |
| `zokusei_data` | Types: name, sprites, effect against each type | 48: `2b 2h 2b w 18h` | `ZokuseiData` | zokuseiBios | 5 functions |
| `wazaoshie_data` | Moves the tutor teaches, and when | 12: `2h 2w` | `WAZAOSHIE_DATA` | menuPokemon, menuScript, script | no |
| `mball_data` | Sprite of each ball | 2: `h` |  | mballBios | own test |
| `ribbon_data` | Ribbon texts | 8: `2w` | `RibbonData` | ribbon | 1 function |
| `poke_face` | Face pictures | 8: `4b w` | `MenuFaceData` | menuFaceBios | 2 functions |
| `pokemon_menu_animation` | Species with a pose of their own in menus | 4: `2b h` | `PokemonMenuAnim` | menuModel | own test |
| `pdapokemonsortdata` | Species in alphabetical order | 2: `h` |  | menuPdaMemoListXD | own test |

### Battles and trainers

| Table | Holds | Row | Structure | Read in | Game code run on it |
| --- | --- | --- | --- | --- | --- |
| `fight_encount_data` | Battles: place, kind, trainers, music | 60: `6b 2h 2b 12w` | `FightEncountData` | fightEncountBios | 11 functions |
| `fight_floor_data` | Battle places | 24: `2b h 4w 2h` | `FightFloorData` | fightFloorBios | 8 functions |
| `fight_kind_data` | What each kind of battle allows | 32: `28b w` | `FightKindData` | fightKind | 28 functions |
| `fight_side_data` | The two sides of a battle place | 20: `h 2b 4w` | `FightSideData` | fightSideBios | 3 functions |
| `fight_trainer_ai_value_addsub_data` | Bonuses in the trainers' thinking | 20: `5w` | `FightTrainerAiValueAddsubData` | fightTrainerBios | 1 function |
| `fight_trainer_kind_data` | Trainer classes: prize money, name, music | 12: `h 2b 2w` | `FightTrainerKindData` | fightTrainerBios | 4 functions |
| `fight_trainer_pokemon_part_data` | Roles of trainers' Pokemon | 24: `w 20b` | `FightTrainerPokemonPartData` | fightTrainerBios | 1 function |
| `fight_type_data` | Single and double battle | 8: `4b w` | `FightTypeData` | fightType | 2 functions |
| `deckdata_virtual` | Battle simulator set-ups | 60: `4b h 2b 6w 12b 4(2b h)` | `DeckDataVirtual` | deckDataVirtualBios | 10 functions |
| `tutorialdata` | Order of the simulator's list | 2: `h` |  | menuScript | no |
| `trainer_face_data` | Trainer pictures | 20: `h 2b 4w` | `ToolentryFaceData` | toolentry | no |
| `bingo_data` | Battle bingo cards | 184: `16b 10h 14(4b 3h) 8b` | `BINGO_DATA_dd_` | bingoBios | own test |

### Places, people, story

| Table | Holds | Row | Structure | Read in | Game code run on it |
| --- | --- | --- | --- | --- | --- |
| `floordata` | Rooms: map, lists, name, functions | 64: `2b h w 4p w 3a p 5w` | `FloorData` | camera, floorDataBios, pokecolo | 7 functions and own test |
| `floor_event_list` | Scripts that a place in a room starts | 28: `2b h 6w` | `FloorEventEntry` | floorEvent | own test |
| `floor_tresure_list` | Chests | 28: `2b 4h 2b 4w` | `FloorTresure` | floor, floorDataBios, floorEvent | own test |
| `floor_door_list` | Doors and lifts | 24: `10b 4h 2b w` | `FloorDoor` | floor, floorEvent, script | no |
| `floorsoundTbl` | Background sounds of rooms | 12: `2b 5h` | `floorsound_dd_` | floorsound | own test |
| `peopleInfoData` | People: model, walking speed, size | 52: `4b 9w 12b` | `PeopleInfo` | peopleInfoBios | 14 functions and own test |
| `char_name` | Names of people | 8: `h 2b w` | `CharName` | charNameBios | 2 functions |
| `flag_data` | Story flags: level and length | 6: `2b 2h` | `FlagData` | GSflag | own test |
| `flag_level` | Where each level of flags is kept | 8: `w p` | `FlagLevel` | GSflag | own test |
| `flag_etc` | Points in the story | 32: `2b 2h 2b 6w` | `FlagEtc` | dbgMenuFlag, esaba, menuColosseumBattle and 5 more | own test |
| `esabadata` | The wild Pokemon places | 28: `6w p` | `EsaData` | esaba, fightTrainer | own test |
| `esabapokemondata_E1_top` | Count and rows of the first list | 8: `2p` | `EsaTable` | through `esabadata` | own test |
| `esabapokemondata_E2_top` | Same, second | 8: `2p` | `EsaTable` | through `esabadata` | own test |
| `esabapokemondata_E3_top` | Same, third | 8: `2p` | `EsaTable` | through `esabadata` | own test |
| `esabapokemondata_EX_top` | Same, special | 8: `2p` | `EsaTable` | through `esabadata` | own test |
| `esabapokemondata_E1` | Wild Pokemon, first list | 12: `2b h 2w` | `EsaEntry` | through `esabadata` | own test |
| `esabapokemondata_E2` | Second list | 12: `2b h 2w` | `EsaEntry` | through `esabadata` | own test |
| `esabapokemondata_E3` | Third list | 12: `2b h 2w` | `EsaEntry` | through `esabadata` | own test |
| `esabapokemondata_EX` | Special ones | 12: `2b h 2w` | `EsaEntry` | esaba | own test |
| `esabaappdata` | Steps until one appears | 24: `6h 3w` | `EsaAppData` | esaba | no |
| `undertakerdata` | Where Miror B. can be | 108: `6h 10w 7(2h w)` | `UnderTakerData` | menuInterrupt, menuUseItem, undertaker and 1 more | own test |
| `relivehall_data` | Purification chamber | 74: `2b 2h 68b` | `ReliveHallData` | menuHologram, reliveHall | no |
| `mailData` | Mail on the PDA | 20: `5w` | `MailData` | mail | 5 functions |
| `worldmapXD_data` | Places on the world map | 36: `2h 8w` | `WorldMapData` | dbgMenuMenu, menuMoveDemo, menuPdaSearcher and 2 more | own test |
| `worldmapXD_msgdata` | World map texts by story point | 76: `19w` | `WorldMapMsgData` | menuWorldMapMX | own test |
| `worldmap_cameradata` | World map camera | 28: `7w` | `WorldMapCameraData` | menuWorldMapMX | own test |

### Shops

| Table | Holds | Row | Structure | Read in | Game code run on it |
| --- | --- | --- | --- | --- | --- |
| `shopData` | Shops | 4: `2b h` | `SHOP_DATA` | menuShop | no |
| `shopGoods` | Goods, each list ended by 0 | 2: `h` |  | menuShop | no |
| `shopExchanger` | Texts of coupon exchangers | 76: `4b 18w` | `SHOP_EXCHANGER` | menuShop | no |
| `shopSalesman` | Texts of clerks | 60: `4b 14w` | `SHOP_SALESMAN` | menuShop | no |

### Sound

| Table | Holds | Row | Structure | Read in | Game code run on it |
| --- | --- | --- | --- | --- | --- |
| `snd_data` | Sounds: volume, kind, file | 12: `4b 2h n` | `SndData` | GSsnd, sndStream, sound | 3 functions and own test |
| `snd_file` | Sound files | 12: `3w` | `SndFile` | GSsnd | no |
| `snd_wave_data` | Sound banks and their file name | 24: `2b h 4w a` | `SndWaveData` | GSsnd, sound | own test |
| `snd_rev_data` | Reverb settings | 24: `6w` | `SndRevData` | GSsnd | own test |
| `snd_test_bgm` | Sound test: music | 2: `h` |  | dbgMenuSoundTest | no |
| `snd_test_env` | Sound test: surroundings | 2: `h` |  | dbgMenuSoundTest | no |
| `snd_test_nakigoe` | Sound test: cries | 2: `h` |  | dbgMenuSoundTest | no |
| `snd_test_se` | Sound test: effects | 2: `h` |  | dbgMenuSoundTest | no |
| `menu_se` | Menu sounds | 12: `6h` | `MenuSe` | menuDataBios | 1 function |
| `message_se` | Sounds while someone talks | 4: `2h` | `MsgSE` | GSmsg | no |

### Text

| Table | Holds | Row | Structure | Read in | Game code run on it |
| --- | --- | --- | --- | --- | --- |
| `msg_palette` | Text colours | 4: `4b` |  | msgctrl | no |
| `table_res` | Font, texts and scripts that are always loaded | 4: `p` |  | tableResBios | own test |

52 of the 69 were read by game code in a test. The 17 with "no" were compared with the game's
structures and converted with made-up values, but no game code has read them yet.

## Tables without a reader

`contest_data`, `contest_type`, `deoxys_pokemon_data`, `fight_orre_data`, `flag_item`, `flag_party`,
`flag_pokemon`, `flag_value`, `kinomiData`, `mailDarkPokemonList`

The module has variables for these too, but no file of the game's code reads them, so their
layout isn't known. They are not converted. Their variables are left empty, so that a reader nobody
knows of stops at once instead of reading numbers the wrong way round.

## What is not covered

- **Everything else in the modules.** Scripts, texts, models and rooms' lists stay in the
  console's order, because the game reads those with its big-endian helpers.
- **The code in the modules.** It is PowerPC code and is never run. `floordata` and
  `item_data_prime` hold addresses of functions; they are converted as numbers, and finding the
  matching function is up to the game's portable code.
- **The developers' debug menu.** The start code of `common_rel` may store the addresses of its two
  functions. They are PowerPC code, so the two variables stay empty and the log says so. The game's
  own code then takes the menu as not there.
- **Three variables that nothing reads.** A pair beside `table_res` and one behind `pokemon_data` have
  no name in the decomp, and no file of the game uses them. They stay empty too, with a line in the log.
- **One past the end.** The game's own checks let the number equal to the count through for mail,
  battle kinds and battle types. It then reads what follows the table, as on the console.
  Only the counted rows are converted.
- **Unloading.** If a module's closing code clears variables on the console, that doesn't happen
  here, because that code isn't run.

## What only the player's disc can show

1. Modules 88 and 1 have loaded, with 60 tables and one. The other 8 tables have not come yet.
2. That no later module fills a variable this list doesn't have. The program would stop and name it.
3. That the address fields are the right ones. The place name in `floordata` is taken as a plain
   number. If the disc keeps an address there, the program stops at `floordata`.
4. Whether it fills the debug menu's variables and the three that nothing reads.
5. That `esabadata` points only at the four wild Pokemon lists.

## Tests

`tools/test.sh` runs all of it.

| Test | What it does |
| --- | --- |
| `tables` | 27 tests on made-up modules, with memory checks. Good ones are compared field by field, damaged ones must stop with the right message. |
| `tables_other_processors` | The same as a 32-bit program, and the converter compiled for the 3DS's processor |
| `tables_game_source` | With `XD_DECOMP`: compares the 69 layouts, then links the game's own files and lets them read converted tables (10 tests) |

23 mistakes were put into the converter and its list on purpose. The tests caught 22. The other
one is number 3 above.

## Sources

Written for this project. Read for facts, not copied: the public decompilation's structures, table
names and symbol list. No values from the game are in the code, the tests or these notes.
