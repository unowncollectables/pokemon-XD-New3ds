/* Auxiliary RAM (16 MB sound and cache memory) and its request queue. */
#ifndef XD_DOLPHIN_AR_H
#define XD_DOLPHIN_AR_H
#include <dolphin/types.h>
#ifdef __cplusplus
extern "C" {
#endif
#define ARAM_DIR_MRAM_TO_ARAM 0
#define ARAM_DIR_ARAM_TO_MRAM 1
#define ARQ_TYPE_MRAM_TO_ARAM 0
#define ARQ_TYPE_ARAM_TO_MRAM 1
#define ARQ_PRIORITY_LOW 0
#define ARQ_PRIORITY_HIGH 1
#define ARQ_CHUNK_SIZE_DEFAULT 4096

u32 ARInit(u32* stack_index_addr, u32 num_entries);
u32 ARGetBaseAddress(void);
u32 ARGetSize(void);
u32 ARGetInternalSize(void);
u32 ARGetDMAStatus(void);

typedef void (*ARQCallback)(uintptr_t request);
typedef struct ARQRequest ARQRequest;
struct ARQRequest {
    ARQRequest* next;
    u32 owner;
    u32 type;
    u32 priority;
    uintptr_t source;
    uintptr_t dest;
    u32 length;
    ARQCallback callback;
};
void ARQInit(void);
void ARQPostRequest(ARQRequest* task, u32 owner, u32 type, u32 priority, uintptr_t source, uintptr_t dest,
                    u32 length, ARQCallback callback);
void ARQSetChunkSize(u32 size);
u32 ARQGetChunkSize(void);
#ifdef __cplusplus
}
#endif
#endif
