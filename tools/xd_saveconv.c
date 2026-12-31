/* Looks at and converts XD saves on a PC. See docs/saves.md.
 *
 *   xd_saveconv info FILE                 what is in it, and is it whole
 *   xd_saveconv console IN OUT            for a GameCube or Dolphin
 *   xd_saveconv port IN OUT               in the port's own byte order
 *   xd_saveconv export CARD.raw OUT.gci   the save alone, from a card
 *   xd_saveconv import IN.gci CARD.raw OUT.raw   a copy of the card with the save
 *   xd_saveconv map                       the table of all fields
 *
 * FILE and IN are a .gci file or a whole memory card (.raw), told apart by
 * their contents. IN is only read. OUT must not exist yet. */
#include "card_fs.h"
#include "xd_save.h"
#include "xd_save_map.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { GCI_HEAD = 0x40, GCI = GCI_HEAD + XD_SAVE_FILE, SAVE_BLOCKS = XD_SAVE_FILE / XD_CARD_BLOCK };

static void die(const char* what, const char* file) {
    fprintf(stderr, "xd_saveconv: %s: %s\nNothing was written.\n", file, what);
    exit(1);
}

typedef struct file {
    const char* name;
    uint8_t* data;
    uint32_t size;
    xd_card_fs card; /* .sys is NULL for a .gci */
    s32 entry;       /* the save's place in the card's directory, or -1 */
    uint8_t save[XD_SAVE_FILE];
    uint8_t system[XD_CARD_SYSTEM * XD_CARD_BLOCK]; /* the card's own blocks as they were; checking repairs them */
} file;

static void to_and_from_card(file* f, uint8_t* save, int write) {
    xd_card_entry e;
    xd_card_get(&f->card, f->entry, &e);
    u16 b = e.first;
    for (uint32_t i = 0; i < SAVE_BLOCKS; i++, b = xd_card_next(&f->card, b)) {
        if (b < XD_CARD_SYSTEM || b >= f->card.blocks) die("the card's list of blocks is broken", f->name);
        uint8_t *there = f->data + b * XD_CARD_BLOCK, *here = save + i * XD_CARD_BLOCK;
        memcpy(write ? there : here, write ? here : there, XD_CARD_BLOCK);
    }
}

/* The 64 bytes in the card's directory are also what a .gci file starts with. */
static uint8_t* directory_entry(file* f) {
    return f->data + (1 + f->card.dir) * XD_CARD_BLOCK + f->entry * GCI_HEAD;
}

static int is_xd(const xd_card_entry* e) { return !memcmp(e->company, "01", 2) && !strncmp(e->name, "PokemonXD", 32); }

static void load(file* f, const char* name, int need_save) {
    memset(f, 0, sizeof *f);
    f->name = name, f->entry = -1;
    FILE* in = fopen(name, "rb");
    if (!in) die(strerror(errno), name);
    enum { MOST = 16 * 1024 * 1024 };
    f->data = malloc(MOST + 1);
    if (!f->data) die("out of memory", name);
    f->size = (uint32_t)fread(f->data, 1, MOST + 1, in);
    if (ferror(in)) die("it could not be read", name);
    fclose(in);

    if (f->size == GCI || (f->size > GCI_HEAD && f->size < 0x80000 && !memcmp(f->data, "GXX", 3))) {
        const uint8_t* h = f->data;
        if (memcmp(h, "GXX", 3) || memcmp(h + 4, "01", 2) || strncmp((const char*)h + 8, "PokemonXD", 32))
            die("this is not a save of Pokemon XD", name);
        if (h[3] != 'E') die("this save is from the European or Japanese game; only the American one is supported", name);
        if (f->size != GCI || (h[0x38] << 8 | h[0x39]) != SAVE_BLOCKS) die("the file is cut off or too long", name);
        memcpy(f->save, f->data + GCI_HEAD, XD_SAVE_FILE);
        f->entry = 0;
        return;
    }
    uint32_t megabits = f->size / 0x20000;
    if (f->size % 0x20000 || megabits < 4 || megabits > 128 || (megabits & (megabits - 1)))
        die("this is neither a .gci file nor a whole memory card", name);
    f->card = (xd_card_fs){f->data, f->size / XD_CARD_BLOCK, -1, -1};
    memcpy(f->system, f->data, sizeof f->system);
    int dirty = 0;
    if (xd_card_verify(&f->card, (u16)megabits) < 0 &&
        (!xd_card_id_ok(&f->card, (u16)megabits) || xd_card_check(&f->card, (u16)megabits, &dirty) < 0))
        die("this memory card is damaged or was never formatted", name);
    int other = 0;
    for (s32 i = 0; i < CARD_MAX_FILE; i++) {
        xd_card_entry e;
        if (!xd_card_used(&f->card, i)) continue;
        xd_card_get(&f->card, i, &e);
        if (!is_xd(&e) || memcmp(e.game, "GXX", 3)) continue;
        if (e.game[3] != 'E') other = 1;
        else if (e.length != SAVE_BLOCKS) die("the save on this card has the wrong length", name);
        else f->entry = i;
    }
    if (f->entry >= 0) to_and_from_card(f, f->save, 0);
    else if (need_save)
        die(other ? "only the American game's saves are supported, and this card has another one"
                  : "there is no save of Pokemon XD on this card", name);
}

static void store(const char* name, const uint8_t* a, uint32_t an, const uint8_t* b, uint32_t bn) {
    FILE* out = fopen(name, "wbx");
    if (!out) die(errno == EEXIST ? "this file exists already" : strerror(errno), name);
    int bad = fwrite(a, 1, an, out) != an || (bn && fwrite(b, 1, bn, out) != bn);
    if (fclose(out) || bad) {
        remove(name);
        die("it could not be written; is the disk full?", name);
    }
}

static const char* order_name(int o) {
    return o == XD_CONSOLE_ORDER ? "GameCube byte order" : o == XD_PORT_ORDER ? "the port's byte order" : "";
}
static void tell(const xd_save_note n[2]) {
    for (int i = 0; i < 2; i++) {
        printf("slot %d: ", i + 1);
        switch (n[i].result) {
        case XD_SAVE_EMPTY: printf("empty\n"); break;
        case XD_SAVE_DAMAGED: printf("damaged. %s\n", n[i].text); break;
        case XD_SAVE_REFUSED: printf("save number %u cannot be converted. %s\n", (unsigned)n[i].count, n[i].text); break;
        default: printf("save number %u, whole, %s. %s\n", (unsigned)n[i].count, order_name(n[i].from), n[i].text);
        }
    }
}

static uint8_t s_out[XD_SAVE_FILE];
static void convert(file* f, xd_order to) {
    xd_save_note n[2];
    int ok = xd_save_file(f->save, s_out, to, n);
    tell(n);
    if (!ok) die("this save cannot be converted safely", f->name);
}

static void info(file* f) {
    static uint8_t plain[XD_SAVE_SLOT];
    xd_save_note n[2];
    xd_save_file(f->save, s_out, XD_PORT_ORDER, n);
    tell(n);
    /* The same slot with the higher number the game would take. */
    int best = -1;
    for (int i = 0; i < 2; i++)
        if (n[i].from >= 0 && n[i].result != XD_SAVE_DAMAGED && (best < 0 || n[i].count > n[best].count)) best = i;
    if (best < 0 || xd_save_open(s_out + XD_SAVE_SLOT_AT((uint32_t)best), plain) != XD_PORT_ORDER) return;
    const uint8_t *body = plain + 8, *hero = body + 0xA0 + (body[0x3C] | body[0x3D] << 8 | body[0x3E] << 16);
    printf("the game would load slot %d: player \"", best + 1);
    for (int i = 0; i < 10; i++) {
        unsigned c = hero[2 * i] | hero[2 * i + 1] << 8;
        if (!c) break;
        putchar(c >= 0x20 && c < 0x7F ? (int)c : '?');
    }
    printf("\", %u in money, saved %u times\n",
           (unsigned)(hero[0x8E4] | hero[0x8E5] << 8 | hero[0x8E6] << 16 | (unsigned)hero[0x8E7] << 24),
           (unsigned)(body[0xB0] | body[0xB1] << 8 | body[0xB2] << 16 | (unsigned)body[0xB3] << 24));
}

static const xd_save_part* s_shown[32];
static void show(const xd_save_part* p, const char* where) {
    static const char* kinds[] = {"bytes", "16-bit", "32-bit", "64-bit", "see its table", "unused gap", "NOT KNOWN"};
    for (int i = 0; i < 32; i++) {
        if (s_shown[i] == p) return;
        if (!s_shown[i]) { s_shown[i] = p; break; }
    }
    printf("\n### %s%s (0x%X bytes)\n\n| At | Count | Type | What |\n| --- | --- | --- | --- |\n", p->name, where, (unsigned)p->size);
    for (uint32_t i = 0; i < p->count; i++)
        printf("| 0x%X | %u | %s | %s |\n", p->fields[i].at, p->fields[i].count, kinds[p->fields[i].kind], p->fields[i].name);
    for (uint32_t i = 0; i < p->count; i++)
        if (p->fields[i].part) show(p->fields[i].part, "");
}
static void map(void) {
    for (int i = 0; i < XD_SAVE_SECTIONS; i++)
        if (xd_save_sections[i].part) show(xd_save_sections[i].part, ", a section");
}

int main(int argc, char** argv) {
    static file a, b;
    const char* cmd = argc > 1 ? argv[1] : "";
    if (!strcmp(cmd, "info") && argc == 3) {
        load(&a, argv[2], 1);
        info(&a);
    } else if ((!strcmp(cmd, "console") || !strcmp(cmd, "port")) && argc == 4) {
        load(&a, argv[2], 1);
        convert(&a, cmd[0] == 'c' ? XD_CONSOLE_ORDER : XD_PORT_ORDER);
        if (a.card.sys) {
            to_and_from_card(&a, s_out, 1);
            memcpy(a.data, a.system, sizeof a.system);
            store(argv[3], a.data, a.size, 0, 0);
        } else {
            store(argv[3], a.data, GCI_HEAD, s_out, XD_SAVE_FILE);
        }
    } else if (!strcmp(cmd, "export") && argc == 4) {
        load(&a, argv[2], 1);
        if (!a.card.sys) die("this is not a whole memory card", a.name);
        convert(&a, XD_CONSOLE_ORDER);
        store(argv[3], directory_entry(&a), GCI_HEAD, s_out, XD_SAVE_FILE);
    } else if (!strcmp(cmd, "import") && argc == 5) {
        load(&a, argv[2], 1);
        load(&b, argv[3], 0);
        if (a.card.sys) die("this is not a .gci file", a.name);
        if (!b.card.sys) die("this is not a whole memory card", b.name);
        if (b.entry >= 0) die("this card has a save of Pokemon XD already", b.name);
        convert(&a, XD_CONSOLE_ORDER);
        for (b.entry = 0; b.entry < CARD_MAX_FILE && xd_card_used(&b.card, b.entry);) b.entry++;
        if (b.entry == CARD_MAX_FILE || xd_card_free_blocks(&b.card) < SAVE_BLOCKS) die("this card is full", b.name);
        u16 first = xd_card_alloc(&b.card, SAVE_BLOCKS);
        if (first == XD_CARD_NONE) die("this card is damaged", b.name);
        memcpy(directory_entry(&b), a.data, GCI_HEAD);
        directory_entry(&b)[0x36] = (uint8_t)(first >> 8), directory_entry(&b)[0x37] = (uint8_t)first;
        to_and_from_card(&b, s_out, 1);
        /* Twice, so that both copies of the directory and the block map agree. */
        for (int i = 0; i < 2; i++) {
            xd_card_seal_dir(&b.card), xd_card_dir_done(&b.card);
            xd_card_seal_map(&b.card), xd_card_map_done(&b.card);
        }
        store(argv[4], b.data, b.size, 0, 0);
    } else if (!strcmp(cmd, "map") && argc == 2) {
        map();
    } else {
        fputs("xd_saveconv info FILE | console IN OUT | port IN OUT | export CARD.raw OUT.gci |\n"
              "            import IN.gci CARD.raw OUT.raw | map\n", stderr);
        return 2;
    }
    return 0;
}
