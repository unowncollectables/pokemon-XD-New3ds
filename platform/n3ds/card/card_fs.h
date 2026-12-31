/* The GameCube memory card's file system, as bytes. No files, no threads.
 *
 * A card is a run of 8 KB blocks. Block 0 is the card's identity, 1 and 2 hold
 * two copies of the directory, 3 and 4 two copies of the block map, files start
 * at 5. Each change is written to the older copy with a higher counter, so
 * that a card pulled out in the middle still has one good copy. All numbers are
 * big-endian; this code works on bytes and needs no alignment. */
#ifndef XD_CARD_FS_H
#define XD_CARD_FS_H
#include <dolphin/card.h>

#define XD_CARD_BLOCK 0x2000u
#define XD_CARD_SYSTEM 5u /* blocks before the first file */
#define XD_CARD_NONE 0xFFFFu

typedef struct xd_card_fs {
    u8* sys;    /* the five system blocks */
    u32 blocks; /* on the whole card */
    int dir;    /* directory copy in use (and written next), or -1 */
    int map;    /* block map copy in use, or -1 */
} xd_card_fs;

typedef struct xd_card_entry { /* one directory slot, decoded */
    u8 game[4];
    u8 company[2];
    u8 banner;
    char name[CARD_FILENAME_MAX];
    u32 time;
    u32 icon_addr;
    u16 icon_format;
    u16 icon_speed;
    u8 permission;
    u8 copies;
    u16 first;
    u16 length; /* blocks */
    u32 comment;
} xd_card_entry;

/* Fill the system blocks of an empty card. flash: 12 bytes that differ from card
 * to card; the game ties a save to the card through them. */
void xd_card_format(xd_card_fs* fs, u16 megabits, u64 time, const u8 flash[12], u16 encoding);
u64 xd_card_serial(const xd_card_fs* fs);
int xd_card_id_ok(const xd_card_fs* fs, u16 megabits);

/* Look at both copies of everything and pick the ones to use. READY, or BROKEN
 * when any copy is bad (the console refuses such a card until it is checked). */
s32 xd_card_verify(xd_card_fs* fs, u16 megabits);
/* Repair what one good copy allows. *dirty: bit 0 directory, bit 1 map changed
 * and must be written. */
s32 xd_card_check(xd_card_fs* fs, u16 megabits, int* dirty);

int xd_card_used(const xd_card_fs* fs, s32 file);
void xd_card_get(const xd_card_fs* fs, s32 file, xd_card_entry* e);
void xd_card_put(xd_card_fs* fs, s32 file, const xd_card_entry* e);
void xd_card_clear(xd_card_fs* fs, s32 file);

u16 xd_card_next(const xd_card_fs* fs, u16 block);
u32 xd_card_free_blocks(const xd_card_fs* fs);
u16 xd_card_alloc(xd_card_fs* fs, u32 count); /* first block, or NONE */
s32 xd_card_release(xd_card_fs* fs, u16 first);

/* Raise the counter and checksum of the copy in use. Returns the block number
 * it belongs in. After that block is safely stored, call the matching _done:
 * it makes the other copy the one in use. */
u32 xd_card_seal_dir(xd_card_fs* fs);
void xd_card_dir_done(xd_card_fs* fs);
u32 xd_card_seal_map(xd_card_fs* fs);
void xd_card_map_done(xd_card_fs* fs);
#endif
