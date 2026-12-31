/* What a row of each table looks like. No values from the game are in here.
 *
 *   TABLE(variable, bytes in a row, row)    count is in variable_number
 *   SINGLE(variable, bytes, row)            one record, the game keeps no count
 *   NO_READER(variable)                     nothing in the game's code reads it
 *
 * A row is a list of fields with repeat counts, "2b h 3(b b h)":
 *   b  one byte, bit fields included    h  16-bit number
 *   w  32-bit number or float           a  address the game keeps as a number
 *   p  pointer                          n  pointer that is set while running,
 *                                          empty on the disc
 *
 * The rows follow the structures of the decomp. tests/tables/check_layouts.py
 * compares each one, byte by byte, with what the compiler makes of those. */

/* Pokemon, moves, items */
TABLE(pokemon_data, 0x124, "4b 5h 2b 3h 2b 6w 74b 2h 8h 12h 5(2b 2h) 20(2b h) 2(2b h w)")
TABLE(waza_data, 0x38, "24b 4h 5w 4b")
TABLE(item_data_index, 2, "h")
TABLE(item_data_prime, 0x28, "6b 5h 3w 2a 4b")
TABLE(pokemon_seikaku_data, 0x28, "20b w 16b")
TABLE(pokemon_seikaku_rate_data, 2, "2b")
TABLE(pokemon_dp_filter_data, 1, "b")
TABLE(legendPokemonData, 2, "h")
TABLE(zokusei_data, 0x30, "2b 2h 2b w 18h")
TABLE(wazaoshie_data, 0x0C, "2h 2w")
TABLE(mball_data, 2, "h")
TABLE(ribbon_data, 8, "2w")
TABLE(poke_face, 8, "4b w")
TABLE(pokemon_menu_animation, 4, "2b h")
TABLE(pdapokemonsortdata, 2, "h")

/* Battles and trainers */
TABLE(fight_encount_data, 0x3C, "6b 2h 2b 12w")
TABLE(fight_floor_data, 0x18, "2b h 4w 2h")
TABLE(fight_kind_data, 0x20, "28b w")
TABLE(fight_side_data, 0x14, "h 2b 4w")
TABLE(fight_trainer_ai_value_addsub_data, 0x14, "5w")
TABLE(fight_trainer_kind_data, 0x0C, "h 2b 2w")
TABLE(fight_trainer_pokemon_part_data, 0x18, "w 20b")
TABLE(fight_type_data, 8, "4b w")
TABLE(deckdata_virtual, 0x3C, "4b h 2b 6w 12b 4(2b h)")
TABLE(tutorialdata, 2, "h")
TABLE(trainer_face_data, 0x14, "h 2b 4w")
TABLE(bingo_data, 0xB8, "16b 10h 14(4b 3h) 8b")

/* Places, people, story */
TABLE(floordata, 0x40, "2b h w 4p w 3a p 5w")
TABLE(floor_event_list, 0x1C, "2b h 6w")
TABLE(floor_tresure_list, 0x1C, "2b 4h 2b 4w")
TABLE(floor_door_list, 0x18, "10b 4h 2b w")
TABLE(floorsoundTbl, 0x0C, "2b 5h")
TABLE(peopleInfoData, 0x34, "4b 9w 12b")
TABLE(char_name, 8, "h 2b w")
TABLE(flag_data, 6, "2b 2h")
TABLE(flag_level, 8, "w p")
TABLE(flag_etc, 0x20, "2b 2h 2b 6w")
TABLE(esabadata, 0x1C, "6w p")
SINGLE(esabapokemondata_E1_top, 8, "2p")
SINGLE(esabapokemondata_E2_top, 8, "2p")
SINGLE(esabapokemondata_E3_top, 8, "2p")
SINGLE(esabapokemondata_EX_top, 8, "2p")
TABLE(esabapokemondata_E1, 0x0C, "2b h 2w")
TABLE(esabapokemondata_E2, 0x0C, "2b h 2w")
TABLE(esabapokemondata_E3, 0x0C, "2b h 2w")
TABLE(esabapokemondata_EX, 0x0C, "2b h 2w")
TABLE(esabaappdata, 0x18, "6h 3w")
TABLE(undertakerdata, 0x6C, "6h 10w 7(2h w)")
TABLE(relivehall_data, 0x4A, "2b 2h 68b")
TABLE(mailData, 0x14, "5w")
TABLE(worldmapXD_data, 0x24, "2h 8w")
TABLE(worldmapXD_msgdata, 0x4C, "19w")
TABLE(worldmap_cameradata, 0x1C, "7w")

/* Shops */
TABLE(shopData, 4, "2b h")
TABLE(shopGoods, 2, "h")
TABLE(shopExchanger, 0x4C, "4b 18w")
TABLE(shopSalesman, 0x3C, "4b 14w")

/* Sound */
TABLE(snd_data, 0x0C, "4b 2h n")
TABLE(snd_file, 0x0C, "3w")
TABLE(snd_wave_data, 0x18, "2b h 4w a")
TABLE(snd_rev_data, 0x18, "6w")
TABLE(snd_test_bgm, 2, "h")
TABLE(snd_test_env, 2, "h")
TABLE(snd_test_nakigoe, 2, "h")
TABLE(snd_test_se, 2, "h")
TABLE(menu_se, 0x0C, "6h")
TABLE(message_se, 4, "2h")

/* Text */
TABLE(msg_palette, 4, "4b")
TABLE(table_res, 4, "p")

/* No structure is known for these, and nothing asks for them. */
NO_READER(contest_data)
NO_READER(contest_type)
NO_READER(deoxys_pokemon_data)
NO_READER(fight_orre_data)
NO_READER(flag_item)
NO_READER(flag_party)
NO_READER(flag_pokemon)
NO_READER(flag_value)
NO_READER(kinomiData)
NO_READER(mailDarkPokemonList)
