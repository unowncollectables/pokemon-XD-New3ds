/* Memory card. */
#ifndef XD_DOLPHIN_CARD_H
#define XD_DOLPHIN_CARD_H
#include <dolphin/types.h>
#ifdef __cplusplus
extern "C" {
#endif
#define CARD_FILENAME_MAX 32
#define CARD_MAX_FILE 127
#define CARD_ICON_MAX 8
#define CARD_WORKAREA_SIZE (5 * 8 * 1024)

#define CARD_RESULT_READY 0
#define CARD_RESULT_BUSY (-1)
#define CARD_RESULT_WRONGDEVICE (-2)
#define CARD_RESULT_NOCARD (-3)
#define CARD_RESULT_NOFILE (-4)
#define CARD_RESULT_IOERROR (-5)
#define CARD_RESULT_BROKEN (-6)
#define CARD_RESULT_EXIST (-7)
#define CARD_RESULT_NOENT (-8)
#define CARD_RESULT_INSSPACE (-9)
#define CARD_RESULT_NOPERM (-10)
#define CARD_RESULT_LIMIT (-11)
#define CARD_RESULT_NAMETOOLONG (-12)
#define CARD_RESULT_ENCODING (-13)
#define CARD_RESULT_CANCELED (-14)
#define CARD_RESULT_FATAL_ERROR (-128)

typedef void (*CARDCallback)(s32 chan, s32 result);

typedef struct CARDFileInfo {
    s32 chan;
    s32 fileNo;
    s32 offset;
    s32 length;
    u16 iBlock;
} CARDFileInfo;

typedef struct CARDStat {
    char fileName[CARD_FILENAME_MAX];
    u32 length;
    u32 time;
    u8 gameName[4];
    u8 company[2];
    u8 bannerFormat;
    u32 iconAddr;
    u16 iconFormat;
    u16 iconSpeed;
    u32 commentAddr;
    u32 offsetBanner;
    u32 offsetBannerTlut;
    u32 offsetIcon[CARD_ICON_MAX];
    u32 offsetIconTlut;
    u32 offsetData;
} CARDStat;

void CARDInit(void);
s32 CARDProbeEx(s32 chan, s32* memSize, s32* sectorSize);
s32 CARDMountAsync(s32 chan, void* workArea, CARDCallback detach, CARDCallback attach);
s32 CARDUnmount(s32 chan);
s32 CARDCheckAsync(s32 chan, CARDCallback callback);
s32 CARDFormatAsync(s32 chan, CARDCallback callback);
s32 CARDFreeBlocks(s32 chan, s32* byteNotUsed, s32* filesNotUsed);
s32 CARDGetSerialNo(s32 chan, u64* serialNo);
s32 CARDGetResultCode(s32 chan);
s32 CARDGetXferredBytes(s32 chan);
s32 CARDFastOpen(s32 chan, s32 fileNo, CARDFileInfo* fileInfo);
s32 CARDOpen(s32 chan, const char* fileName, CARDFileInfo* fileInfo);
s32 CARDClose(CARDFileInfo* fileInfo);
s32 CARDCreateAsync(s32 chan, const char* fileName, u32 size, CARDFileInfo* fileInfo, CARDCallback callback);
s32 CARDDeleteAsync(s32 chan, const char* fileName, CARDCallback callback);
s32 CARDReadAsync(CARDFileInfo* fileInfo, void* addr, s32 length, s32 offset, CARDCallback callback);
s32 CARDWriteAsync(CARDFileInfo* fileInfo, const void* addr, s32 length, s32 offset, CARDCallback callback);
s32 CARDCancel(CARDFileInfo* fileInfo);
s32 CARDGetStatus(s32 chan, s32 fileNo, CARDStat* stat);
s32 CARDSetStatusAsync(s32 chan, s32 fileNo, CARDStat* stat, CARDCallback callback);
s32 CARDGetAttributes(s32 chan, s32 fileNo, u8* attr);
s32 CARDSetAttributesAsync(s32 chan, s32 fileNo, u8 attr, CARDCallback callback);
#ifdef __cplusplus
}
#endif
#endif
