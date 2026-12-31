/* The player's disc: a folder extracted by a disc tool, or an image file.
 *
 * Folder: sys/boot.bin, sys/fst.bin, sys/main.dol and files/..., the layout
 * Dolphin's "Extract Entire Disc" writes. Image: a plain .iso or .gcm, or a
 * .ciso. Both use the disc's own file table, so a file has the same number and
 * the same name rules either way. */
#include "../os/xd_internal.h"
#include <stdio.h>
#include <string.h>

#define OPEN_FILES 8
#define CISO_HEADER 0x8000u

static char s_dir[200];
static xd_file* s_image;
static u32 s_ciso_block;   /* 0 = plain image */
static u16* s_ciso_index;  /* disc block -> stored block, 0xFFFF = not stored */
static u32 s_ciso_blocks;

static u8 s_id[32];
static u8* s_fst;
static u32 s_fst_size, s_entries;
static const char* s_names;
static u32 s_dol; /* offset in the image */
static xd_file* s_dol_file;

/* ---- image --------------------------------------------------------------- */

static int image_read(u32 offset, void* dst, u32 size) {
    u8* out = dst;
    if (!s_ciso_block) return xd_host_read(s_image, offset, out, size) == (int32_t)size;
    while (size) {
        u32 block = offset / s_ciso_block, in = offset % s_ciso_block, n = s_ciso_block - in;
        if (n > size) n = size;
        if (block < s_ciso_blocks && s_ciso_index[block] != 0xFFFF) {
            int64_t at = CISO_HEADER + (int64_t)s_ciso_index[block] * s_ciso_block + in;
            int32_t got = xd_host_read(s_image, at, out, n);
            if (got != (int32_t)n) return 0;
        } else {
            memset(out, 0, n); /* a block the tool left out because it was unused */
        }
        out += n, offset += n, size -= n;
    }
    return 1;
}

static void open_image(const char* path) {
    s_image = xd_host_open(path, 0, 0);
    if (!s_image) xd_fatal("The game image %s could not be opened", path);
    u8 head[8];
    if (xd_host_read(s_image, 0, head, 8) != 8) xd_fatal("The game image %s is empty", path);
    if (!memcmp(head, "CISO", 4)) {
        u32 block = (u32)head[4] | (u32)head[5] << 8 | (u32)head[6] << 16 | (u32)head[7] << 24;
        if (block < 0x8000 || (block & (block - 1))) xd_fatal("The .ciso header of %s is damaged", path);
        s_ciso_blocks = CISO_HEADER - 8;
        u8* map = xd_host_alloc(s_ciso_blocks, 8, XD_MEM_NORMAL);
        s_ciso_index = xd_host_alloc(s_ciso_blocks * 2, 8, XD_MEM_NORMAL);
        if (!map || !s_ciso_index || xd_host_read(s_image, 8, map, s_ciso_blocks) != (int32_t)s_ciso_blocks)
            xd_fatal("The .ciso header of %s could not be read", path);
        u16 stored = 0;
        for (u32 i = 0; i < s_ciso_blocks; i++) s_ciso_index[i] = map[i] ? stored++ : 0xFFFF;
        xd_host_free(map, XD_MEM_NORMAL);
        s_ciso_block = block;
    } else if (!memcmp(head, "RVZ\1", 4) || !memcmp(head, "WIA\1", 4) || !memcmp(head, "\x01\xC0\x0B\xB1", 4)) {
        xd_fatal("%s is a compressed image. Convert it to .iso or extract it with Dolphin first", path);
    }
}

/* ---- file table ---------------------------------------------------------- */

static u8* entry_at(u32 i) { return s_fst + i * 12; }
static int entry_is_dir(u32 i) { return entry_at(i)[0] != 0; }
static u32 entry_a(u32 i) { return xd_be32(entry_at(i) + 4); } /* start on disc, or parent */
static u32 entry_b(u32 i) { return xd_be32(entry_at(i) + 8); } /* length, or first entry after */

static const char* entry_name(u32 i) { return s_names + (xd_be32(entry_at(i)) & 0xFFFFFF); }

static void check_table(void) {
    s_entries = s_fst_size >= 12 ? entry_b(0) : 0;
    if (!s_entries || !entry_is_dir(0) || s_entries > s_fst_size / 12) xd_fatal("The disc's file table is damaged");
    s_names = (const char*)entry_at(s_entries);
    u32 names = s_fst_size - s_entries * 12;
    if (names == 0 || s_names[names - 1] != 0) xd_fatal("The disc's file table is damaged (names)");
    for (u32 i = 1; i < s_entries; i++) {
        u32 at = xd_be32(entry_at(i)) & 0xFFFFFF;
        if (at >= names || (entry_is_dir(i) && (entry_a(i) >= i || entry_b(i) <= i || entry_b(i) > s_entries)))
            xd_fatal("The disc's file table is damaged (entry %u)", i);
    }
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

s32 xd_disc_find(const char* path) {
    u32 dir = 0;
    if (!s_fst) xd_fatal("A disc file was looked up before xd_system_init");
    while (*path == '/') path++;
    while (*path) {
        u32 n = 0;
        while (path[n] && path[n] != '/') n++;
        u32 end = entry_b(dir), i = dir + 1, hit = 0;
        while (i < end) {
            const char* name = entry_name(i);
            u32 k = 0;
            while (k < n && lower(name[k]) == lower(path[k])) k++;
            if (k == n && name[n] == 0) {
                hit = i;
                break;
            }
            i = entry_is_dir(i) ? entry_b(i) : i + 1;
        }
        if (!hit) return -1;
        path += n;
        while (*path == '/') path++;
        if (*path && !entry_is_dir(hit)) return -1;
        dir = hit;
    }
    return (s32)dir;
}

int xd_disc_entry(s32 entry, u32* start, u32* length) {
    if (entry <= 0 || (u32)entry >= s_entries || entry_is_dir((u32)entry)) return 0;
    *start = entry_a((u32)entry);
    *length = entry_b((u32)entry);
    return 1;
}

static u32 parent_of(u32 entry) {
    u32 best = 0;
    for (u32 i = 1; i < entry; i++)
        if (entry_is_dir(i) && entry < entry_b(i)) best = i;
    return best;
}

/* Append "/dir/name" to a path. */
static u32 append(char* out, u32 at, u32 max, u32 entry) {
    if (entry == 0) return at;
    at = append(out, at, max, parent_of(entry));
    int n = snprintf(out + at, max - at, "/%s", entry_name(entry));
    if (n < 0 || at + (u32)n >= max) xd_fatal("A disc file's path is too long");
    return at + (u32)n;
}

/* ---- reading, on the storage thread -------------------------------------- */

static struct {
    s32 entry;
    xd_file* file;
    u32 used;
} s_open[OPEN_FILES];
static u32 s_clock;

static xd_file* folder_file(s32 entry) {
    int old = 0;
    for (int i = 0; i < OPEN_FILES; i++) {
        if (s_open[i].file && s_open[i].entry == entry) {
            s_open[i].used = ++s_clock;
            return s_open[i].file;
        }
        if (s_open[i].used < s_open[old].used) old = i;
    }
    char path[512];
    u32 n = (u32)snprintf(path, sizeof path, "%s/files", s_dir);
    append(path, n, sizeof path, (u32)entry);
    xd_file* f = xd_host_open(path, 0, 0);
    if (!f) {
        xd_host_log("Missing disc file: ");
        xd_host_log(path);
        xd_host_log("\n");
        return NULL;
    }
    if (s_open[old].file) xd_host_close(s_open[old].file);
    s_open[old].entry = entry;
    s_open[old].file = f;
    s_open[old].used = ++s_clock;
    return f;
}

int xd_disc_read(s32 entry, u32 offset, void* dst, u32 size) {
    u32 start, length;
    if (!xd_disc_entry(entry, &start, &length)) return 0;
    /* The game rounds lengths up to 32 bytes. On a disc the rest is the filler
     * between files; it is zero here in both kinds of source. */
    u32 real = offset >= length ? 0 : length - offset < size ? length - offset : size;
    if (real < size) memset((u8*)dst + real, 0, size - real);
    if (real == 0) return 1;
    if (s_image) return image_read(start + offset, dst, real);
    xd_file* f = folder_file(entry);
    return f && xd_host_read(f, offset, dst, real) == (int32_t)real;
}

int32_t xd_disc_read_dol(u32 offset, void* dst, u32 size) {
    if (s_image) return image_read(s_dol + offset, dst, size) ? (int32_t)size : -1;
    return xd_host_read(s_dol_file, offset, dst, size);
}

const u8* xd_disc_id(void) { return s_id; }

/* ---- start --------------------------------------------------------------- */

static xd_file* open_sys(const char* name) {
    char path[256];
    snprintf(path, sizeof path, "%s/sys/%s", s_dir, name);
    xd_file* f = xd_host_open(path, 0, 0);
    if (!f) xd_fatal("%s is missing. The game folder needs the sys and files folders of an extracted disc", path);
    return f;
}

void xd_disc_init(const char* dir, const char* image) {
    u8 boot[0x440];
    if (image) {
        open_image(image);
        if (!image_read(0, boot, sizeof boot)) xd_fatal("The game image is too short");
        s_fst_size = xd_be32(boot + 0x428);
        s_dol = xd_be32(boot + 0x420);
        if (s_fst_size > 0x100000) xd_fatal("The game image's file table is damaged");
        s_fst = xd_host_alloc(s_fst_size + 4, 32, XD_MEM_NORMAL);
        if (!s_fst || !image_read(xd_be32(boot + 0x424), s_fst, s_fst_size))
            xd_fatal("The game image's file table could not be read");
    } else if (dir) {
        if (snprintf(s_dir, sizeof s_dir, "%s", dir) >= (int)sizeof s_dir) xd_fatal("The game folder's name is too long");
        xd_file* f = open_sys("boot.bin");
        if (xd_host_read(f, 0, boot, sizeof boot) != (int32_t)sizeof boot) xd_fatal("sys/boot.bin is too short");
        xd_host_close(f);
        f = open_sys("fst.bin");
        int64_t size = xd_host_size(f);
        if (size < 12 || size > 0x100000) xd_fatal("sys/fst.bin has an impossible size");
        s_fst_size = (u32)size;
        s_fst = xd_host_alloc(s_fst_size + 4, 32, XD_MEM_NORMAL);
        if (!s_fst || xd_host_read(f, 0, s_fst, s_fst_size) != (int32_t)s_fst_size)
            xd_fatal("sys/fst.bin could not be read");
        xd_host_close(f);
        s_dol_file = open_sys("main.dol");
    } else {
        xd_fatal("No game folder or image was given");
    }
    if (xd_be32(boot + 0x1C) != 0xC2339F3Du) xd_fatal("This is not a GameCube disc");
    if (memcmp(boot, "GXXE01", 6) != 0)
        xd_fatal("This disc is %.6s. The port needs the USA version of Pokemon XD (GXXE01)", (const char*)boot);
    memcpy(s_id, boot, sizeof s_id);
    check_table();
}
