/* Disc file calls. */
#ifndef XD_DOLPHIN_DVD_H
#define XD_DOLPHIN_DVD_H
#include <dolphin/types.h>
#ifdef __cplusplus
extern "C" {
#endif
#define DVD_RESULT_GOOD 0
#define DVD_RESULT_FATAL_ERROR (-1)
#define DVD_RESULT_IGNORED (-2)
#define DVD_RESULT_CANCELED (-3)

#define DVD_STATE_FATAL_ERROR (-1)
#define DVD_STATE_END 0
#define DVD_STATE_BUSY 1
#define DVD_STATE_WAITING 2
#define DVD_STATE_CANCELED 10

typedef struct DVDDiskID {
    char gameName[4];
    char company[2];
    u8 diskNumber;
    u8 gameVersion;
    u8 streaming;
    u8 streamingBufSize;
    u8 padding[22];
} DVDDiskID;

typedef struct DVDFileInfo DVDFileInfo;
typedef void (*DVDCallback)(s32 result, DVDFileInfo* fileInfo);
struct DVDFileInfo {
    DVDFileInfo* next; /* waiting list */
    u32 command;
    volatile s32 state;
    s32 prio;
    u32 offset;        /* of the current command, inside the file */
    u32 reqLength;
    void* addr;
    u32 transferred;
    s32 entry;         /* file table entry number */
    u32 startAddr;     /* offset on the disc */
    u32 length;        /* of the file, in bytes */
    DVDCallback callback;
};

void DVDInit(void);
s32 DVDConvertPathToEntrynum(const char* path);
BOOL DVDFastOpen(s32 entrynum, DVDFileInfo* fileInfo);
BOOL DVDOpen(const char* fileName, DVDFileInfo* fileInfo);
BOOL DVDClose(DVDFileInfo* fileInfo);
BOOL DVDReadAsyncPrio(DVDFileInfo* fileInfo, void* addr, s32 length, s32 offset, DVDCallback callback, s32 prio);
s32 DVDReadPrio(DVDFileInfo* fileInfo, void* addr, s32 length, s32 offset, s32 prio);
int DVDSeekAsyncPrio(DVDFileInfo* fileInfo, s32 offset, DVDCallback callback, s32 prio);
s32 DVDCancel(DVDFileInfo* fileInfo);
s32 DVDGetCommandBlockStatus(const DVDFileInfo* fileInfo);
#define DVDGetFileInfoStatus(fi) DVDGetCommandBlockStatus(fi)
s32 DVDGetDriveStatus(void);
s32 DVDGetTransferredSize(DVDFileInfo* fileInfo);
DVDDiskID* DVDGetCurrentDiskID(void);
int DVDSetAutoFatalMessaging(BOOL enable);
#ifdef __cplusplus
}
#endif
#endif
