/* What every byte of an XD save is, so that it can change byte order.
 *
 * A GameCube stores a number's high byte first, the 3DS its low byte first. The
 * port keeps the console's layout in memory, so a save differs only inside each
 * number: a 2-byte number has 2 bytes to swap, a 4-byte one 4, and single bytes
 * stay. The tables say which is which. They cover every byte of every part once
 * and in order; the tests check that. */
#ifndef XD_SAVE_MAP_H
#define XD_SAVE_MAP_H
#include <stddef.h>
#include <stdint.h>

typedef enum xd_save_kind {
    XD_BYTES,   /* single bytes, or numbers the port also keeps high byte first */
    XD_NUM16,
    XD_NUM32,   /* whole numbers, floats and 32-bit flag words alike */
    XD_NUM64,
    XD_PART,    /* a table of its own */
    XD_GAP,     /* room between two fields that nothing uses; bytes stay */
    XD_UNKNOWN, /* no code reads or writes it: bytes stay, and it is reported
                 * when it is not zero */
} xd_save_kind;

typedef struct xd_save_part xd_save_part;
typedef struct xd_save_field {
    const char* name;
    uint16_t at;    /* from the start of the part */
    uint16_t count; /* how many bytes, numbers or parts */
    uint8_t kind;
    const xd_save_part* part;
} xd_save_field;
struct xd_save_part {
    const char* name;
    uint32_t size;
    const xd_save_field* fields;
    uint32_t count;
};

/* The sections of a save. They stand in the file in an order drawn by lot at
 * each save, except the first. */
typedef struct xd_save_section {
    const xd_save_part* part; /* NULL: reserved, never written by the game */
    const char* name;
    uint8_t size_at;   /* where the file's header has its size */
    uint8_t offset_at; /* and its place */
    uint32_t size;
    uint32_t room; /* what it takes up in the file */
} xd_save_section;
enum { XD_SAVE_SECTIONS = 16, XD_SAVE_ROOM = 15 }; /* the room section comes last */
extern const xd_save_section xd_save_sections[XD_SAVE_SECTIONS];

/* Swaps the numbers of one part, in either direction. Returns how many bytes
 * of unknown fields were not zero. */
uint32_t xd_save_swap(const xd_save_part* part, uint8_t* data);
void xd_save_swap_numbers(uint8_t* data, uint32_t count, uint32_t width);
uint32_t xd_save_field_size(const xd_save_field* f);
#endif
