/* The tables. Where each field was found is in docs/saves.md. */
#include "xd_save_map.h"

#define COUNT(a) (sizeof(a) / sizeof(a)[0])
#define PART(id, title, bytes) static const xd_save_part id = {title, bytes, id##_fields, COUNT(id##_fields)}

static const xd_save_field pokemon_fields[] = {
    {"species", 0x00, 1, XD_NUM16, 0},
    {"held item", 0x02, 1, XD_NUM16, 0},
    {"current HP", 0x04, 1, XD_NUM16, 0},
    {"friendship", 0x06, 1, XD_NUM16, 0},
    {"place caught", 0x08, 1, XD_NUM16, 0},
    {"spare value 1", 0x0A, 1, XD_NUM16, 0},
    {"spare value 2", 0x0C, 1, XD_NUM16, 0},
    {"level and ball when caught, trainer's sex, level, fur, Pokerus, box marks, mail, condition and its counters, "
     "spare flag",
     0x0E, 13, XD_BYTES, 0},
    {"never used", 0x1B, 2, XD_UNKNOWN, 0},
    {"egg, ability and bad-egg flags (bits)", 0x1D, 1, XD_BYTES, 0},
    {"gap", 0x1E, 2, XD_GAP, 0},
    {"experience", 0x20, 1, XD_NUM32, 0},
    {"trainer's number", 0x24, 1, XD_NUM32, 0},
    {"personality number", 0x28, 1, XD_NUM32, 0},
    {"spare condition value", 0x2C, 1, XD_NUM32, 0},
    {"received at an event", 0x30, 1, XD_NUM32, 0},
    {"version, generation, area and language of origin", 0x34, 4, XD_BYTES, 0},
    {"trainer's name", 0x38, 11, XD_NUM16, 0},
    {"nickname", 0x4E, 11, XD_NUM16, 0},
    {"original name", 0x64, 11, XD_NUM16, 0},
    {"gap", 0x7A, 2, XD_GAP, 0},
    {"ribbons (bits of one 32-bit number)", 0x7C, 1, XD_NUM32, 0},
    {"move 1", 0x80, 1, XD_NUM16, 0},
    {"PP and PP Ups 1", 0x82, 2, XD_BYTES, 0},
    {"move 2", 0x84, 1, XD_NUM16, 0},
    {"PP and PP Ups 2", 0x86, 2, XD_BYTES, 0},
    {"move 3", 0x88, 1, XD_NUM16, 0},
    {"PP and PP Ups 3", 0x8A, 2, XD_BYTES, 0},
    {"move 4", 0x8C, 1, XD_NUM16, 0},
    {"PP and PP Ups 4", 0x8E, 2, XD_BYTES, 0},
    {"six stats", 0x90, 6, XD_NUM16, 0},
    {"six effort values", 0x9C, 6, XD_NUM16, 0},
    {"six individual values, two sets of five contest values", 0xA8, 16, XD_BYTES, 0},
    {"opponent's Pokemon entry", 0xB8, 1, XD_NUM16, 0},
    {"Shadow Pokemon entry", 0xBA, 1, XD_NUM16, 0},
    {"combo partner", 0xBC, 1, XD_BYTES, 0},
    {"never used", 0xBD, 7, XD_UNKNOWN, 0},
};
PART(pokemon, "Pokemon", 0xC4);

static const xd_save_field game_fields[] = {
    {"version, generation, area and language", 0x00, 4, XD_BYTES, 0},
    {"never used", 0x04, 4, XD_UNKNOWN, 0},
    {"serial number of the memory card", 0x08, 1, XD_NUM64, 0},
    {"how often saved", 0x10, 1, XD_NUM32, 0},
    {"random number of the save", 0x14, 1, XD_NUM32, 0},
    {"sum over part of the console's memory", 0x18, 1, XD_NUM32, 0},
    {"room", 0x1C, 1, XD_NUM32, 0},
    {"float, purpose unknown", 0x20, 1, XD_NUM32, 0},
    {"room before", 0x24, 1, XD_NUM32, 0},
    {"entrance, vibration, sound, language settings", 0x28, 4, XD_BYTES, 0},
    {"gap", 0x2C, 4, XD_GAP, 0},
    {"play time (double)", 0x30, 1, XD_NUM64, 0},
    {"sum over the file's first 8 bytes", 0x38, 1, XD_NUM32, 0},
    {"gap", 0x3C, 4, XD_GAP, 0},
    {"16 flags", 0x40, 1, XD_NUM16, 0},
    {"never used", 0x42, 0x46, XD_UNKNOWN, 0},
};
PART(game, "game", 0x88);

static const xd_save_field hero_fields[] = {
    {"name", 0x000, 11, XD_NUM16, 0},
    {"second name, never used", 0x016, 11, XD_NUM16, 0},
    {"trainer number", 0x02C, 1, XD_NUM32, 0},
    {"party", 0x030, 6, XD_PART, &pokemon},
    {"items", 0x4C8, 30 * 2, XD_NUM16, 0},
    {"key items", 0x540, 43 * 2, XD_NUM16, 0},
    {"balls", 0x5EC, 16 * 2, XD_NUM16, 0},
    {"TMs", 0x62C, 64 * 2, XD_NUM16, 0},
    {"berries", 0x72C, 46 * 2, XD_NUM16, 0},
    {"colognes", 0x7E4, 3 * 2, XD_NUM16, 0},
    {"battle CDs", 0x7F0, 60 * 2, XD_NUM16, 0},
    {"sex, home", 0x8E0, 2, XD_BYTES, 0},
    {"never used", 0x8E2, 2, XD_UNKNOWN, 0},
    {"money, coupons, coupons ever", 0x8E4, 3, XD_NUM32, 0},
    {"eight badges, partner flag", 0x8F0, 9, XD_BYTES, 0},
    {"gap", 0x8F9, 1, XD_GAP, 0},
    {"partner's items", 0x8FA, 10 * 2, XD_NUM16, 0},
    {"partner's name", 0x922, 11, XD_NUM16, 0},
    {"Shadow Pokemon met, follower", 0x938, 2, XD_BYTES, 0},
    {"direction faced", 0x93A, 1, XD_NUM16, 0},
    {"position (three floats)", 0x93C, 3, XD_NUM32, 0},
    {"steps, follower's resource, group and object", 0x948, 4, XD_NUM32, 0},
    {"follower's detail, player's style", 0x958, 2, XD_BYTES, 0},
    {"room to return to after a battle", 0x95A, 1, XD_NUM16, 0},
    {"its entrance", 0x95C, 1, XD_BYTES, 0},
    {"never used", 0x95D, 0x1B, XD_UNKNOWN, 0},
};
PART(hero, "player", 0x978);

static const xd_save_field box_fields[] = {
    {"name", 0x000, 9, XD_NUM16, 0},
    {"gap", 0x012, 2, XD_GAP, 0},
    {"Pokemon", 0x014, 30, XD_PART, &pokemon},
};
PART(box, "box", 0x170C);
static const xd_save_field pc_fields[] = {
    {"boxes", 0x0000, 8, XD_PART, &box},
    {"stored items", 0xB860, 235 * 2, XD_NUM16, 0},
    {"box last looked at", 0xBC0C, 1, XD_NUM32, 0},
    {"never used", 0xBC10, 0x40, XD_UNKNOWN, 0},
};
PART(pc, "PC", 0xBC50);

static const xd_save_field mail_fields[] = {
    {"mails received", 0x00, 32, XD_NUM16, 0},
    {"how many", 0x40, 1, XD_NUM16, 0},
    {"read marks (bits, by byte), sorting", 0x42, 5, XD_BYTES, 0},
    {"never used", 0x47, 1, XD_UNKNOWN, 0},
    {"mails sent", 0x48, 1, XD_NUM16, 0},
};
PART(mail, "P*DA mail", 0x4A);

static const xd_save_field daycare_fields[] = {
    {"in use, level when left", 0x00, 2, XD_BYTES, 0},
    {"steps", 0x02, 1, XD_NUM16, 0},
    {"Shadow value when left", 0x04, 1, XD_NUM32, 0},
    {"Pokemon", 0x08, 1, XD_PART, &pokemon},
};
PART(daycare, "day care", 0xCC);

static const xd_save_field memo_entry_fields[] = {
    {"species and new mark", 0x0, 1, XD_NUM16, 0},
    {"gap", 0x2, 2, XD_GAP, 0},
    {"trainer's and personality number", 0x4, 2, XD_NUM32, 0},
};
PART(memo_entry, "memo entry", 0xC);
static const xd_save_field memo_fields[] = {
    {"how many", 0x0, 1, XD_NUM16, 0},
    {"gap", 0x2, 2, XD_GAP, 0},
    {"entries", 0x4, 500, XD_PART, &memo_entry},
};
PART(memo, "strategy memo", 0x1774);

static const xd_save_field rule_fields[] = {
    {"levels", 0x00, 4, XD_NUM16, 0},
    {"level total", 0x08, 1, XD_NUM32, 0},
    {"clauses", 0x0C, 8, XD_BYTES, 0},
    {"time limits", 0x14, 2, XD_NUM16, 0},
    {"clauses", 0x18, 2, XD_BYTES, 0},
    {"settings", 0x1A, 2, XD_NUM16, 0},
    {"name", 0x1E, 21, XD_NUM16, 0},
    {"settings", 0x48, 2, XD_NUM32, 0},
    {"validity mark", 0x50, 1, XD_NUM16, 0},
    {"items allowed", 0x52, 0x3C, XD_BYTES, 0},
    {"setting", 0x8E, 1, XD_NUM16, 0},
};
PART(rule, "battle rule", 0x90);
static const xd_save_field rules_fields[] = {
    {"rules", 0x000, 6, XD_PART, &rule},
    {"battle in progress", 0x360, 1, XD_BYTES, 0},
    {"gap", 0x361, 3, XD_GAP, 0},
};
PART(rules, "battle rules", 0x364);

/* The first eight bytes hold two 32-bit bit fields that cross byte borders. The
 * decomp's portable code reads and writes them byte by byte, high byte first,
 * so they are the same in memory on both machines. */
static const xd_save_field shadow_fields[] = {
    {"state, place, reverse mode, new moves, ball, stored experience (bits, kept high byte first)", 0x00, 8, XD_BYTES,
     0},
    {"never used", 0x08, 3, XD_UNKNOWN, 0},
    {"six individual values", 0x0B, 6, XD_BYTES, 0},
    {"box or slot", 0x11, 1, XD_BYTES, 0},
    {"never used", 0x12, 1, XD_UNKNOWN, 0},
    {"order met", 0x13, 1, XD_BYTES, 0},
    {"trainer, room, stored friendship, species", 0x14, 4, XD_NUM16, 0},
    {"personality number, time caught or fled, Shadow value", 0x1C, 3, XD_NUM32, 0},
    {"trainer's name", 0x28, 11, XD_NUM16, 0},
    {"own number", 0x3E, 1, XD_NUM16, 0},
    {"reverse mode pattern", 0x40, 1, XD_BYTES, 0},
    {"never used", 0x41, 3, XD_UNKNOWN, 0},
    {"steps", 0x44, 1, XD_NUM32, 0},
};
PART(shadow, "Shadow Pokemon", 0x48);
static const xd_save_field shadows_fields[] = {{"entries", 0, 128, XD_PART, &shadow}};
PART(shadows, "Shadow Pokemon list", 0x2400);

static const xd_save_field flags_fields[] = {
    {"story flags, set 1", 0x000, 8, XD_NUM32, 0},
    {"story flags, set 2", 0x020, 32, XD_NUM32, 0},
    {"story flags, set 3", 0x0A0, 384, XD_NUM32, 0},
    {"battle CDs sold out", 0x6A0, 2, XD_NUM32, 0},
    {"battle bingo: tried and won, bonus won", 0x6A8, 2, XD_NUM32, 0},
    {"never used", 0x6B0, 4, XD_UNKNOWN, 0},
};
PART(flags, "flags", 0x6B4);

static const xd_save_field ribbons_fields[] = {{"special ribbons", 0, 11, XD_BYTES, 0}};
PART(ribbons, "special ribbons", 0xB);

static const xd_save_field chamber_fields[] = {
    {"four around, one in the middle", 0x000, 5, XD_PART, &pokemon},
    {"just purified", 0x3D4, 1, XD_BYTES, 0},
    {"gap", 0x3D5, 3, XD_GAP, 0},
};
PART(chamber, "purify chamber set", 0x3D8);
static const xd_save_field chambers_fields[] = {{"sets", 0, 9, XD_PART, &chamber}};
PART(chambers, "purify chamber", 0x2298);

const xd_save_section xd_save_sections[XD_SAVE_SECTIONS] = {
    {&game, "game", 0x18, 0x38, 0x88, 0xA0},
    {&hero, "player", 0x1A, 0x3C, 0x978, 0x990},
    {&pc, "PC", 0x1C, 0x40, 0xBC50, 0xBC60},
    {&mail, "mail", 0x1E, 0x44, 0x4A, 0x60},
    {&daycare, "day care", 0x20, 0x48, 0xCC, 0xE0},
    {&memo, "strategy memo", 0x22, 0x4C, 0x1774, 0x1790},
    {&rules, "battle rules", 0x24, 0x50, 0x364, 0x380},
    {&shadows, "Shadow Pokemon", 0x26, 0x54, 0x2400, 0x2410},
    {&flags, "flags", 0x28, 0x58, 0x6B4, 0x6D0},
    {&ribbons, "special ribbons", 0x2A, 0x5C, 0xB, 0x20},
    {0, "reserve 1", 0x2C, 0x60, 0x400, 0x410},
    {0, "reserve 2", 0x2E, 0x64, 0x800, 0x810},
    {0, "reserve 3", 0x30, 0x68, 0x1000, 0x1010},
    {0, "reserve 4", 0x32, 0x6C, 0x2000, 0x2010},
    {&chambers, "purify chamber", 0x34, 0x70, 0x2298, 0x22B0},
    {0, "room", 0x36, 0x74, 0xC800, 0xC810}, /* has a layout of its own, see xd_save.c */
};

uint32_t xd_save_field_size(const xd_save_field* f) {
    static const uint8_t width[] = {1, 2, 4, 8, 0, 1, 1};
    return f->count * (f->kind == XD_PART ? f->part->size : width[f->kind]);
}

void xd_save_swap_numbers(uint8_t* p, uint32_t count, uint32_t width) {
    for (; count; count--, p += width)
        for (uint32_t a = 0, b = width - 1; a < b; a++, b--) {
            uint8_t t = p[a];
            p[a] = p[b], p[b] = t;
        }
}

uint32_t xd_save_swap(const xd_save_part* part, uint8_t* data) {
    uint32_t odd = 0;
    for (uint32_t i = 0; i < part->count; i++) {
        const xd_save_field* f = &part->fields[i];
        uint8_t* p = data + f->at;
        switch (f->kind) {
        case XD_NUM16: xd_save_swap_numbers(p, f->count, 2); break;
        case XD_NUM32: xd_save_swap_numbers(p, f->count, 4); break;
        case XD_NUM64: xd_save_swap_numbers(p, f->count, 8); break;
        case XD_PART:
            for (uint32_t k = 0; k < f->count; k++) odd += xd_save_swap(f->part, p + k * f->part->size);
            break;
        case XD_UNKNOWN:
            for (uint32_t k = 0; k < f->count; k++) odd += p[k] != 0;
            break;
        default: break;
        }
    }
    return odd;
}
