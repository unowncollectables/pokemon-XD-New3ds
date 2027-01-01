/* The disc calls, over xd_disc.c.
 *
 * What XD's file system relies on, and gets here:
 * - an asynchronous read returns before its callback runs, even for data that
 *   is there at once;
 * - the callback runs with interrupts off and usually starts the next read;
 * - one command is under way at a time, the rest wait by priority, then order;
 * - the result is the number of bytes asked for, rounded length included.
 * Reads take as long as the SD card takes; the drive's seek times are not
 * imitated. */
#include "../os/xd_internal.h"
#include <dolphin/dvd.h>
#include <string.h>

enum { CMD_NONE, CMD_READ, CMD_SEEK };

static DVDFileInfo* s_wait[4];
static DVDFileInfo* s_active;
static int s_fatal;
static int s_cancel; /* the active command is to end as cancelled */
static OSThreadQueue s_done;

/* The active command as the storage thread sees it. The game may reuse its
 * DVDFileInfo as soon as the callback runs, so the job has its own copy. */
static struct {
    xd_job job;
    xd_irq irq;
    s32 entry;
    u32 offset, length;
    void* addr;
    int read, ok;
} s_op;

static void start_next(void);

static void op_run(xd_job* job) {
    (void)job;
    s_op.ok = s_op.read ? xd_disc_read(s_op.entry, s_op.offset, s_op.addr, s_op.length) : 1;
    xd_irq_post(&s_op.irq);
}

static void complete(DVDFileInfo* fi, s32 state, s32 result) {
    fi->state = state;
    fi->command = CMD_NONE;
    if (fi->callback) fi->callback(result, fi);
    OSWakeupThread(&s_done);
}

static void op_done(xd_irq* irq) {
    (void)irq;
    DVDFileInfo* fi = s_active;
    s_active = NULL;
    if (s_op.read && xd_memory_written) xd_memory_written(s_op.addr, s_op.length);
    if (s_cancel) {
        s_cancel = 0;
        complete(fi, DVD_STATE_CANCELED, DVD_RESULT_CANCELED);
    } else if (s_op.ok) {
        fi->transferred = s_op.length;
        complete(fi, DVD_STATE_END, (s32)s_op.length);
    } else {
        s_fatal = 1; /* stays set, as after a drive failure; XD shows its message */
        complete(fi, DVD_STATE_FATAL_ERROR, DVD_RESULT_FATAL_ERROR);
    }
    start_next();
}

static void start_next(void) {
    if (s_active) return;
    for (int p = 0; p < 4; p++) {
        DVDFileInfo* fi = s_wait[p];
        if (!fi) continue;
        s_wait[p] = fi->next;
        fi->next = NULL;
        s_active = fi;
        fi->state = DVD_STATE_BUSY;
        s_op.entry = fi->entry;
        s_op.offset = fi->offset;
        s_op.length = fi->reqLength;
        s_op.addr = fi->addr;
        s_op.read = fi->command == CMD_READ;
        s_op.job.run = op_run;
        s_op.irq.run = op_done;
        xd_host_submit(&s_op.job);
        return;
    }
}

static BOOL queue_command(DVDFileInfo* fi, u32 command, void* addr, u32 length, u32 offset, DVDCallback cb, s32 prio) {
    if (prio < 0 || prio > 3) xd_fatal("Disc command with priority %d", (int)prio);
    BOOL level = OSDisableInterrupts();
    if (fi->state == DVD_STATE_BUSY || fi->state == DVD_STATE_WAITING)
        xd_fatal("A disc command was given for a file that is still busy (entry %d)", (int)fi->entry);
    fi->command = command;
    fi->addr = addr;
    fi->reqLength = length;
    fi->offset = offset;
    fi->transferred = 0;
    fi->callback = cb;
    fi->prio = prio;
    fi->state = DVD_STATE_WAITING;
    fi->next = NULL;
    DVDFileInfo** p = &s_wait[prio];
    while (*p) p = &(*p)->next;
    *p = fi;
    start_next();
    OSRestoreInterrupts(level);
    return TRUE;
}

void DVDInit(void) {}

s32 DVDConvertPathToEntrynum(const char* path) {
    s32 entry = xd_disc_find(path);
    xd_progress_file(path, entry >= 0);
    return entry;
}

BOOL DVDFastOpen(s32 entry, DVDFileInfo* fi) {
    u32 start, length;
    if (!xd_disc_entry(entry, &start, &length)) return FALSE;
    memset(fi, 0, sizeof *fi);
    fi->entry = entry;
    fi->startAddr = start;
    fi->length = length;
    return TRUE;
}

BOOL DVDOpen(const char* name, DVDFileInfo* fi) { return DVDFastOpen(DVDConvertPathToEntrynum(name), fi); }

/* The console's own library stops on the second of these; the first is only
 * checked in its debug version, but the drive cannot do such a read. */
static void check_range(const DVDFileInfo* fi, void* addr, s32 length, s32 offset) {
    if (((uintptr_t)addr & 31) || (length & 31) || (offset & 3))
        xd_fatal("Disc read with a wrong alignment: address %p, length %X, offset %X", addr, (unsigned)length,
                 (unsigned)offset);
    if (offset < 0 || length < 0 || (u32)offset > fi->length || (u32)offset + (u32)length >= fi->length + 32)
        xd_fatal("Disc read outside its file: entry %d, offset %X, length %X of %X", (int)fi->entry, (unsigned)offset,
                 (unsigned)length, (unsigned)fi->length);
}

BOOL DVDReadAsyncPrio(DVDFileInfo* fi, void* addr, s32 length, s32 offset, DVDCallback cb, s32 prio) {
    check_range(fi, addr, length, offset);
    return queue_command(fi, CMD_READ, addr, (u32)length, (u32)offset, cb, prio);
}

int DVDSeekAsyncPrio(DVDFileInfo* fi, s32 offset, DVDCallback cb, s32 prio) {
    if (offset < 0 || (u32)offset >= fi->length || (offset & 3)) xd_fatal("Disc seek outside its file");
    return queue_command(fi, CMD_SEEK, NULL, 0, (u32)offset, cb, prio);
}

s32 DVDReadPrio(DVDFileInfo* fi, void* addr, s32 length, s32 offset, s32 prio) {
    BOOL level = OSDisableInterrupts();
    DVDReadAsyncPrio(fi, addr, length, offset, NULL, prio);
    while (fi->state == DVD_STATE_BUSY || fi->state == DVD_STATE_WAITING) OSSleepThread(&s_done);
    s32 result = fi->state == DVD_STATE_END        ? (s32)fi->transferred
                 : fi->state == DVD_STATE_CANCELED ? DVD_RESULT_CANCELED
                                                   : DVD_RESULT_FATAL_ERROR;
    OSRestoreInterrupts(level);
    return result;
}

/* A waiting command is dropped. One the storage thread has begun is waited for,
 * since it is writing to the game's memory, but it too reports CANCELED: the
 * game's callback would start the next piece after a good result. */
s32 DVDCancel(DVDFileInfo* fi) {
    BOOL level = OSDisableInterrupts();
    if (fi->state == DVD_STATE_WAITING) {
        DVDFileInfo** p = &s_wait[fi->prio];
        while (*p != fi) p = &(*p)->next;
        *p = fi->next;
        fi->next = NULL;
        complete(fi, DVD_STATE_CANCELED, DVD_RESULT_CANCELED);
    } else if (fi == s_active) {
        s_cancel = 1;
        while (s_cancel) OSSleepThread(&s_done);
    }
    OSRestoreInterrupts(level);
    return 0;
}

BOOL DVDClose(DVDFileInfo* fi) {
    DVDCancel(fi);
    return TRUE;
}

s32 DVDGetCommandBlockStatus(const DVDFileInfo* fi) {
    xd_irq_poll();
    return fi->state;
}
/* No lid, no disc to change: the drive is ready, reading, or broken. */
s32 DVDGetDriveStatus(void) {
    xd_irq_poll();
    return s_fatal ? DVD_STATE_FATAL_ERROR : s_active ? DVD_STATE_BUSY : DVD_STATE_END;
}
s32 DVDGetTransferredSize(DVDFileInfo* fi) { return (s32)fi->transferred; }
DVDDiskID* DVDGetCurrentDiskID(void) { return xd_gc_ptr(0x80000000u); }
int DVDSetAutoFatalMessaging(BOOL enable) { return (void)enable, FALSE; }
