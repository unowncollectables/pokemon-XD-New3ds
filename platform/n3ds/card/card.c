/* The memory card calls, over one card image file.
 *
 * The file is a raw GameCube card (2 MB, "251 blocks"), the same kind Dolphin
 * uses, in slot A. Slot B is empty. XD starts one operation, then asks for the
 * result once per frame, so every operation here runs on the storage thread and
 * reports BUSY until it is done.
 *
 * Order of writing matters for a save that is cut short. File data goes first,
 * then the block map, then the directory (the other way round for a delete),
 * each flushed before the next. */
#include "../os/xd_internal.h"
#include "card_fs.h"
#include "xd_save_card.h"
#include <stdio.h>
#include <string.h>

#define NEW_CARD_MEGABITS 16
#define GAME "GXXE"
#define COMPANY "01"

enum { STEP_NONE, STEP_DIR, STEP_MAP };

static xd_file* s_file;
static u16 s_megabits;
static xd_card_fs s_fs;
static int s_attached, s_result = CARD_RESULT_NOCARD;
static CARDCallback s_callback;
static OSThreadQueue s_wait;

/* What the storage thread is doing. The game cannot touch the card's state
 * meanwhile: every call answers BUSY. */
static struct {
    xd_job job;
    xd_irq irq;
    int load;          /* read the system blocks (mount) */
    u8* data;          /* file data to move, or NULL */
    u32 length, offset;
    u16 block;
    int write;
    int steps[2];      /* STEP_*, in writing order */
    int all;           /* write all five system blocks (format) */
    u32 blocks[2];     /* where the steps go */
    volatile int cancel;
    u32 moved;
    s32 result;
    void (*after)(void);
} s_op;

/* ---- storage thread ----------------------------------------------------------- */

static int put_block(u32 block, const u8* src) {
    return xd_host_write(s_file, (int64_t)block * XD_CARD_BLOCK, src, XD_CARD_BLOCK) == (int32_t)XD_CARD_BLOCK;
}

static s32 move_data(void) {
    u32 left = s_op.length, at = s_op.offset;
    u16 b = s_op.block;
    u8* p = s_op.data;
    while (left) {
        if (s_op.cancel) return CARD_RESULT_CANCELED;
        u32 n = XD_CARD_BLOCK - at;
        if (n > left) n = left;
        if (b == XD_CARD_NONE) return CARD_RESULT_BROKEN;
        int64_t pos = (int64_t)b * XD_CARD_BLOCK + at;
        int32_t got = s_op.write ? xd_host_write(s_file, pos, p, n) : xd_host_read(s_file, pos, p, n);
        if (got != (int32_t)n) return CARD_RESULT_IOERROR;
        p += n, left -= n, at = 0;
        __atomic_add_fetch(&s_op.moved, n, __ATOMIC_RELAXED);
        if (left) b = xd_card_next(&s_fs, b);
    }
    return s_op.write && xd_host_flush(s_file) ? CARD_RESULT_IOERROR : CARD_RESULT_READY;
}

static s32 run(void) {
    if (s_op.load) {
        u32 n = XD_CARD_SYSTEM * XD_CARD_BLOCK;
        return xd_host_read(s_file, 0, s_fs.sys, n) == (int32_t)n ? CARD_RESULT_READY : CARD_RESULT_IOERROR;
    }
    if (s_op.data) {
        s32 r = move_data();
        if (r < 0) return r;
    }
    if (s_op.all) {
        /* Identity last: a card cut off in the middle stays unformatted. */
        for (u32 b = XD_CARD_SYSTEM; b-- > 0;)
            if (!put_block(b, s_fs.sys + b * XD_CARD_BLOCK) || xd_host_flush(s_file)) return CARD_RESULT_IOERROR;
    }
    for (int i = 0; i < 2; i++) {
        if (!s_op.steps[i]) continue;
        u32 b = s_op.blocks[i];
        if (!put_block(b, s_fs.sys + b * XD_CARD_BLOCK) || xd_host_flush(s_file)) return CARD_RESULT_IOERROR;
        __atomic_add_fetch(&s_op.moved, XD_CARD_BLOCK, __ATOMIC_RELAXED);
    }
    return CARD_RESULT_READY;
}

static void op_run(xd_job* job) {
    (void)job;
    s_op.result = run();
    xd_irq_post(&s_op.irq);
}

/* ---- game thread ----------------------------------------------------------------- */

static s32 finish(s32 result) {
    s_result = result;
    CARDCallback cb = s_callback;
    s_callback = NULL;
    OSWakeupThread(&s_wait);
    if (cb) cb(0, result);
    return result;
}

static void op_done(xd_irq* irq) {
    (void)irq;
    if (s_op.result >= 0) {
        for (int i = 0; i < 2; i++) {
            if (s_op.steps[i] == STEP_DIR) xd_card_dir_done(&s_fs);
            if (s_op.steps[i] == STEP_MAP) xd_card_map_done(&s_fs);
        }
        if (s_op.after) s_op.after();
    }
    finish(s_op.result);
}

static void begin(void) {
    memset(&s_op, 0, sizeof s_op);
    s_op.job.run = op_run;
    s_op.irq.run = op_done;
}

static s32 submit(int first, int second, CARDCallback cb) {
    int steps[2] = {first, second};
    for (int i = 0; i < 2; i++) {
        s_op.steps[i] = steps[i];
        if (steps[i] == STEP_DIR) s_op.blocks[i] = xd_card_seal_dir(&s_fs);
        if (steps[i] == STEP_MAP) s_op.blocks[i] = xd_card_seal_map(&s_fs);
    }
    s_callback = cb;
    s_result = CARD_RESULT_BUSY;
    xd_host_submit(&s_op.job);
    return CARD_RESULT_READY;
}

/* May the game use the card now? need_fs: also its files. */
static s32 enter(s32 chan, int need_fs) {
    if (chan < 0 || chan > 1) return CARD_RESULT_FATAL_ERROR;
    if (chan == 1 || !s_attached) return CARD_RESULT_NOCARD;
    if (s_result == CARD_RESULT_BUSY) {
        xd_irq_poll();
        if (s_result == CARD_RESULT_BUSY) return CARD_RESULT_BUSY;
    }
    if (need_fs && (s_fs.dir < 0 || s_fs.map < 0)) return CARD_RESULT_BROKEN;
    return CARD_RESULT_READY;
}
static s32 leave(s32 result) { return s_result = result; }

static int is_ours(const xd_card_entry* e) { return !memcmp(e->game, GAME, 4) && !memcmp(e->company, COMPANY, 2); }

/* Another game's file can be read if it is marked public, never changed. */
static s32 look_up(s32 file, int to_write, xd_card_entry* e) {
    if (file < 0 || file >= CARD_MAX_FILE) return CARD_RESULT_FATAL_ERROR;
    if (!xd_card_used(&s_fs, file)) return CARD_RESULT_NOFILE;
    xd_card_get(&s_fs, file, e);
    if (is_ours(e) || (!to_write && (e->permission & 4))) return CARD_RESULT_READY;
    return CARD_RESULT_NOPERM;
}

static s32 find(const char* name, xd_card_entry* e) {
    for (s32 f = 0; f < CARD_MAX_FILE; f++) {
        if (!xd_card_used(&s_fs, f)) continue;
        xd_card_get(&s_fs, f, e);
        if (is_ours(e) && !strncmp(e->name, name, CARD_FILENAME_MAX)) return f;
    }
    return CARD_RESULT_NOFILE;
}

static u32 now_seconds(void) { return (u32)(OSGetTime() / XD_TICKS_PER_SEC); }

/* ---- the card itself ---------------------------------------------------------------- */

void CARDInit(void) {}

s32 CARDProbeEx(s32 chan, s32* memSize, s32* sectorSize) {
    if (chan < 0 || chan > 1) return CARD_RESULT_FATAL_ERROR;
    if (chan == 1) return CARD_RESULT_NOCARD;
    if (memSize) *memSize = s_megabits;
    if (sectorSize) *sectorSize = XD_CARD_BLOCK;
    return CARD_RESULT_READY;
}

static void loaded(void) { s_op.result = xd_card_verify(&s_fs, s_megabits); }

s32 CARDMountAsync(s32 chan, void* workArea, CARDCallback detach, CARDCallback attach) {
    (void)detach; /* the card cannot be pulled out */
    if (chan < 0 || chan > 1 || !workArea) return CARD_RESULT_FATAL_ERROR;
    if (chan == 1) return CARD_RESULT_NOCARD;
    if (s_attached && s_result == CARD_RESULT_BUSY) return CARD_RESULT_BUSY;
    s_fs.sys = workArea;
    s_fs.blocks = (u32)s_megabits * 0x20000u / XD_CARD_BLOCK;
    s_fs.dir = s_fs.map = -1;
    s_attached = 1;
    begin();
    s_op.load = 1;
    s_op.after = loaded;
    return submit(STEP_NONE, STEP_NONE, attach);
}

s32 CARDUnmount(s32 chan) {
    if (chan < 0 || chan > 1) return CARD_RESULT_FATAL_ERROR;
    if (chan == 1 || !s_attached) return CARD_RESULT_NOCARD;
    BOOL level = OSDisableInterrupts();
    while (s_result == CARD_RESULT_BUSY) OSSleepThread(&s_wait);
    s_attached = 0;
    s_result = CARD_RESULT_NOCARD;
    OSRestoreInterrupts(level);
    return CARD_RESULT_READY;
}

s32 CARDCheckAsync(s32 chan, CARDCallback cb) {
    s32 r = enter(chan, 0);
    if (r < 0) return r;
    int dirty;
    r = xd_card_check(&s_fs, s_megabits, &dirty);
    if (r < 0) return leave(r);
    begin();
    return submit(dirty & 1 ? STEP_DIR : STEP_NONE, dirty & 2 ? STEP_MAP : STEP_NONE, cb);
}

/* Twelve bytes that differ from card to card. */
static void new_flash_id(u8 out[12]) {
    u64 x = (u64)xd_host_start_date() * 0x9E3779B97F4A7C15ull ^ (u64)xd_host_ticks();
    for (int i = 0; i < 12; i++) {
        x ^= x << 13, x ^= x >> 7, x ^= x << 17;
        out[i] = (u8)(x >> 32);
    }
}

static void formatted(void) {
    s_op.result = xd_card_verify(&s_fs, s_megabits);
}

s32 CARDFormatAsync(s32 chan, CARDCallback cb) {
    s32 r = enter(chan, 0);
    if (r < 0) return r;
    u8 flash[12];
    new_flash_id(flash);
    xd_card_format(&s_fs, s_megabits, (u64)OSGetTime(), flash, 0);
    begin();
    s_op.all = 1;
    s_op.after = formatted;
    return submit(STEP_NONE, STEP_NONE, cb);
}

s32 CARDFreeBlocks(s32 chan, s32* bytes, s32* files) {
    s32 r = enter(chan, 1);
    if (r < 0) return r;
    s32 n = 0;
    for (s32 f = 0; f < CARD_MAX_FILE; f++) n += !xd_card_used(&s_fs, f);
    if (files) *files = n;
    if (bytes) *bytes = (s32)(xd_card_free_blocks(&s_fs) * XD_CARD_BLOCK);
    return leave(CARD_RESULT_READY);
}

s32 CARDGetSerialNo(s32 chan, u64* serial) {
    s32 r = enter(chan, 0);
    if (r < 0) return r;
    *serial = xd_card_serial(&s_fs);
    return CARD_RESULT_READY;
}

s32 CARDGetResultCode(s32 chan) {
    if (chan < 0 || chan > 1) return CARD_RESULT_FATAL_ERROR;
    if (chan == 1) return CARD_RESULT_NOCARD;
    if (s_result == CARD_RESULT_BUSY) xd_irq_poll();
    return s_result;
}

s32 CARDGetXferredBytes(s32 chan) { return chan == 0 ? (s32)__atomic_load_n(&s_op.moved, __ATOMIC_RELAXED) : 0; }

/* ---- files ------------------------------------------------------------------------------ */

static void fill_info(CARDFileInfo* info, s32 file, const xd_card_entry* e) {
    info->chan = 0;
    info->fileNo = file;
    info->offset = 0;
    info->length = (s32)(e->length * XD_CARD_BLOCK);
    info->iBlock = e->first;
}

s32 CARDFastOpen(s32 chan, s32 file, CARDFileInfo* info) {
    s32 r = enter(chan, 1);
    if (r < 0) return r;
    xd_card_entry e;
    info->chan = -1;
    r = look_up(file, 0, &e);
    if (r >= 0) fill_info(info, file, &e);
    return leave(r);
}

s32 CARDOpen(s32 chan, const char* name, CARDFileInfo* info) {
    s32 r = enter(chan, 1);
    if (r < 0) return r;
    xd_card_entry e;
    info->chan = -1;
    s32 file = find(name, &e);
    if (file < 0) return leave(file);
    fill_info(info, file, &e);
    return leave(CARD_RESULT_READY);
}

s32 CARDClose(CARDFileInfo* info) {
    if (info->chan < 0) return CARD_RESULT_FATAL_ERROR;
    s32 r = enter(info->chan, 0);
    if (r < 0) return r;
    info->chan = -1;
    return leave(CARD_RESULT_READY);
}

s32 CARDCreateAsync(s32 chan, const char* name, u32 size, CARDFileInfo* info, CARDCallback cb) {
    if (strlen(name) > CARD_FILENAME_MAX) return CARD_RESULT_NAMETOOLONG;
    if (size == 0 || size % XD_CARD_BLOCK) return CARD_RESULT_FATAL_ERROR;
    s32 r = enter(chan, 1);
    if (r < 0) return r;
    xd_card_entry e;
    if (find(name, &e) >= 0) return leave(CARD_RESULT_EXIST);
    s32 file = 0;
    while (file < CARD_MAX_FILE && xd_card_used(&s_fs, file)) file++;
    if (file == CARD_MAX_FILE) return leave(CARD_RESULT_NOENT);
    u32 blocks = size / XD_CARD_BLOCK;
    if (xd_card_free_blocks(&s_fs) < blocks) return leave(CARD_RESULT_INSSPACE);
    u16 first = xd_card_alloc(&s_fs, blocks);
    if (first == XD_CARD_NONE) return leave(CARD_RESULT_BROKEN);
    memset(&e, 0, sizeof e);
    memcpy(e.game, GAME, 4);
    memcpy(e.company, COMPANY, 2);
    memcpy(e.name, name, strlen(name)); /* 32 characters need no end mark */
    e.time = now_seconds();
    e.icon_addr = 0xFFFFFFFFu;
    e.icon_speed = 1;
    e.permission = 4;
    e.first = first;
    e.length = (u16)blocks;
    e.comment = 0xFFFFFFFFu;
    xd_card_put(&s_fs, file, &e);
    fill_info(info, file, &e);
    begin();
    return submit(STEP_MAP, STEP_DIR, cb);
}

s32 CARDDeleteAsync(s32 chan, const char* name, CARDCallback cb) {
    s32 r = enter(chan, 1);
    if (r < 0) return r;
    xd_card_entry e;
    s32 file = find(name, &e);
    if (file < 0) return leave(file);
    r = xd_card_release(&s_fs, e.first);
    if (r < 0) return leave(r);
    xd_card_clear(&s_fs, file);
    begin();
    return submit(STEP_DIR, STEP_MAP, cb);
}

/* XD's own file changes byte order on its way, see xd_save_card.h. A save that
 * cannot be converted stops the program before anything is written to it. */
static struct {
    void* addr;
    u32 length, offset;
} s_save_read;

static void save_read_done(void) {
    char why[256];
    if (!xd_save_card_read_done(s_save_read.addr, s_save_read.length, s_save_read.offset, why)) xd_fatal("%s", why);
}

static s32 transfer(CARDFileInfo* info, void* addr, s32 length, s32 offset, int write, CARDCallback cb) {
    s32 unit = write ? (s32)XD_CARD_BLOCK : 512;
    if (info->chan < 0 || length <= 0 || offset < 0 || length % unit || offset % unit) return CARD_RESULT_FATAL_ERROR;
    s32 r = enter(info->chan, 1);
    if (r < 0) return r;
    xd_card_entry e;
    r = look_up(info->fileNo, write, &e);
    if (r < 0) return leave(r);
    if ((u32)offset + (u32)length > e.length * XD_CARD_BLOCK) return leave(CARD_RESULT_LIMIT);
    begin();
    xd_save_card_step step = {addr, (u32)length, (u32)offset};
    if (xd_save_card_is_ours(e.game, e.company, e.name, e.length * XD_CARD_BLOCK)) {
        char why[256];
        if (!write) {
            s_save_read.addr = addr, s_save_read.length = (u32)length, s_save_read.offset = (u32)offset;
            xd_save_card_read(addr, (u32)length, (u32)offset, &step);
            s_op.after = save_read_done;
        } else if (!xd_save_card_write(addr, (u32)length, (u32)offset, &step, why)) {
            xd_fatal("%s", why);
        }
        if (!step.data) step.data = addr;
    }
    s_op.data = step.data;
    s_op.length = step.length;
    s_op.write = write;
    s_op.offset = step.offset % XD_CARD_BLOCK;
    s_op.block = e.first;
    for (u32 i = step.offset / XD_CARD_BLOCK; i; i--) s_op.block = xd_card_next(&s_fs, s_op.block);
    if (s_op.block == XD_CARD_NONE) return leave(CARD_RESULT_BROKEN);
    info->offset = offset;
    if (!write) return submit(STEP_NONE, STEP_NONE, cb);
    e.time = now_seconds();
    xd_card_put(&s_fs, info->fileNo, &e);
    return submit(STEP_DIR, STEP_NONE, cb);
}

s32 CARDReadAsync(CARDFileInfo* info, void* addr, s32 length, s32 offset, CARDCallback cb) {
    return transfer(info, addr, length, offset, 0, cb);
}
s32 CARDWriteAsync(CARDFileInfo* info, const void* addr, s32 length, s32 offset, CARDCallback cb) {
    return transfer(info, (void*)addr, length, offset, 1, cb);
}

/* Stops a transfer at the next block. The result code turns to CANCELED when it
 * has stopped, or to the ordinary result if it was already past that. */
s32 CARDCancel(CARDFileInfo* info) {
    (void)info;
    if (s_result != CARD_RESULT_BUSY || !s_op.data) return CARD_RESULT_READY;
    s_op.cancel = 1;
    return CARD_RESULT_READY;
}

/* Bytes in a picture: one a pixel when it has a table of 256 colours, two when it
 * has none, nothing for the other two format numbers. */
enum { NO_PICTURE = 0xFFFFFFFFu, WITH_COLOURS = 1, COLOUR_TABLE = 256 * 2 };
static u32 picture_bytes(u32 format, u32 pixels) {
    static const u8 per_pixel[4] = {0, 1, 2, 0};
    return per_pixel[format & 3] * pixels;
}
/* Gives out the next piece of the picture area; an empty piece has no place. */
static u32 place(u32* end, u32 bytes) {
    u32 at = *end;
    *end += bytes;
    return bytes ? at : NO_PICTURE;
}

/* Where the banner and icon pictures lie inside the file: banner, its colours,
 * the icon's frames, then one table of colours that the frames share. */
static void picture_offsets(CARDStat* st) {
    if (st->iconAddr == NO_PICTURE) st->bannerFormat = 0, st->iconFormat = 0, st->iconSpeed = 0;
    u32 end = st->iconAddr == NO_PICTURE ? 0 : st->iconAddr;
    int banner = st->bannerFormat & 3, share = 0;
    st->offsetBanner = place(&end, picture_bytes(banner, 96 * 32));
    st->offsetBannerTlut = place(&end, banner == WITH_COLOURS ? COLOUR_TABLE : 0);
    for (u32 i = 0, formats = st->iconFormat; i < CARD_ICON_MAX; i++, formats >>= 2) {
        st->offsetIcon[i] = place(&end, picture_bytes(formats, 32 * 32));
        share |= (formats & 3) == WITH_COLOURS;
    }
    st->offsetIconTlut = place(&end, share ? COLOUR_TABLE : 0);
    st->offsetData = end;
}

s32 CARDGetStatus(s32 chan, s32 file, CARDStat* st) {
    s32 r = enter(chan, 1);
    if (r < 0) return r;
    xd_card_entry e;
    r = look_up(file, 0, &e);
    if (r < 0) return leave(r);
    memset(st, 0, sizeof *st);
    memcpy(st->fileName, e.name, CARD_FILENAME_MAX);
    st->length = e.length * XD_CARD_BLOCK;
    st->time = e.time;
    memcpy(st->gameName, e.game, 4);
    memcpy(st->company, e.company, 2);
    st->bannerFormat = e.banner;
    st->iconAddr = e.icon_addr;
    st->iconFormat = e.icon_format;
    st->iconSpeed = e.icon_speed;
    st->commentAddr = e.comment;
    picture_offsets(st);
    return leave(CARD_RESULT_READY);
}

s32 CARDSetStatusAsync(s32 chan, s32 file, CARDStat* st, CARDCallback cb) {
    if ((st->iconAddr != 0xFFFFFFFFu && st->iconAddr >= 512) ||
        (st->commentAddr != 0xFFFFFFFFu && st->commentAddr % XD_CARD_BLOCK > XD_CARD_BLOCK - 64))
        return CARD_RESULT_FATAL_ERROR;
    s32 r = enter(chan, 1);
    if (r < 0) return r;
    xd_card_entry e;
    r = look_up(file, 1, &e);
    if (r < 0) return leave(r);
    e.banner = st->bannerFormat;
    e.icon_addr = st->iconAddr;
    e.icon_format = st->iconFormat;
    e.icon_speed = st->iconSpeed;
    e.comment = st->commentAddr;
    if (e.icon_addr == 0xFFFFFFFFu) e.icon_speed = (u16)((e.icon_speed & ~3) | 1);
    e.time = now_seconds();
    xd_card_put(&s_fs, file, &e);
    begin();
    return submit(STEP_DIR, STEP_NONE, cb);
}

s32 CARDGetAttributes(s32 chan, s32 file, u8* attr) {
    s32 r = enter(chan, 1);
    if (r < 0) return r;
    xd_card_entry e;
    r = look_up(file, 0, &e);
    if (r >= 0) *attr = e.permission;
    return leave(r);
}

s32 CARDSetAttributesAsync(s32 chan, s32 file, u8 attr, CARDCallback cb) {
    if (attr & ~0x1C) return CARD_RESULT_NOPERM; /* public, no copy, no move */
    s32 r = enter(chan, 1);
    if (r < 0) return r;
    xd_card_entry e;
    r = look_up(file, 1, &e);
    if (r < 0) return leave(r);
    e.permission = attr;
    e.time = now_seconds();
    xd_card_put(&s_fs, file, &e);
    begin();
    return submit(STEP_DIR, STEP_NONE, cb);
}

/* ---- the file on the SD card --------------------------------------------------------------- */

static void make_card(const char* path) {
    s_file = xd_host_open(path, 1, 1);
    if (!s_file) xd_fatal("The memory card file %s could not be created. Is the SD card full or locked?", path);
    u8* sys = xd_host_alloc(XD_CARD_SYSTEM * XD_CARD_BLOCK, 32, XD_MEM_NORMAL);
    if (!sys) xd_fatal("Out of memory while creating the memory card");
    s_megabits = NEW_CARD_MEGABITS;
    u32 blocks = (u32)s_megabits * 0x20000u / XD_CARD_BLOCK;
    memset(sys, 0xFF, XD_CARD_BLOCK); /* erased flash */
    for (u32 b = blocks; b-- > XD_CARD_SYSTEM;)
        if (!put_block(b, sys)) xd_fatal("The memory card file could not be written. Is the SD card full?");
    /* A fresh card would only make the game ask whether to format it. */
    xd_card_fs fs = {sys, blocks, -1, -1};
    u8 flash[12];
    new_flash_id(flash);
    xd_card_format(&fs, s_megabits, (u64)(xd_host_start_date() + xd_host_ticks()), flash, 0);
    for (u32 b = XD_CARD_SYSTEM; b-- > 0;)
        if (!put_block(b, sys + b * XD_CARD_BLOCK)) xd_fatal("The memory card file could not be written");
    if (xd_host_flush(s_file)) xd_fatal("The memory card file could not be saved");
    xd_host_free(sys, XD_MEM_NORMAL);
}

/* Nothing but unwritten or erased bytes where the identity should be: creation
 * was cut short and there is nothing to lose. */
static int never_finished(void) {
    u8 head[64];
    if (xd_host_read(s_file, 0, head, sizeof head) != (int32_t)sizeof head) return 1;
    for (u32 i = 1; i < sizeof head; i++)
        if (head[i] != head[0]) return 0;
    return head[0] == 0 || head[0] == 0xFF;
}

void xd_card_init(const char* save_dir) {
    char path[256];
    int n = snprintf(path, sizeof path, "%s/MemoryCardA.USA.raw", save_dir);
    if (n < 0 || n >= (int)sizeof path) xd_fatal("The save folder's name is too long");
    s_file = xd_host_open(path, 1, 0);
    if (s_file && never_finished()) {
        xd_host_close(s_file);
        s_file = NULL;
    }
    if (!s_file) {
        make_card(path);
        return;
    }
    int64_t size = xd_host_size(s_file);
    int64_t megabits = size / 0x20000;
    if (size % 0x20000 || megabits < 4 || megabits > 128 || (megabits & (megabits - 1)))
        xd_fatal("%s has a size no memory card has. Move it away to start a new card", path);
    s_megabits = (u16)megabits;
}
