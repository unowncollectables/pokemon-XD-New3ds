/* Auxiliary RAM and its request queue.
 *
 * XD keeps unpacked file blocks and all sound samples there and moves them with
 * ARQPostRequest. A request is copied when the queue reaches it and its callback
 * runs as an interrupt, never inside ARQPostRequest: the game links the request
 * into its own lists after posting it.
 *
 * Low-priority requests move one chunk at a time so that urgent ones (sound)
 * can go in between, which is also why the game can set the chunk size. */
#include "../os/xd_internal.h"
#include <dolphin/ar.h>
#include <string.h>

#define BASE 0x4000u /* the first 16 KB belong to the console's own software */

static ARQRequest *s_high, *s_low;
static u32 s_low_done; /* bytes of the first low request already moved */
static u32 s_chunk = ARQ_CHUNK_SIZE_DEFAULT;
static int s_ready;
static xd_irq s_irq;

u32 ARInit(u32* stack_index_addr, u32 num_entries) {
    (void)stack_index_addr, (void)num_entries;
    xd_aram();
    return BASE;
}
u32 ARGetBaseAddress(void) { return BASE; }
u32 ARGetSize(void) { return XD_ARAM_SIZE; }
u32 ARGetInternalSize(void) { return XD_ARAM_SIZE; }

u32 ARGetDMAStatus(void) {
    xd_irq_poll();
    return s_high || s_low;
}

static void copy(const ARQRequest* r, u32 at, u32 n) {
    uintptr_t aram = r->type == ARQ_TYPE_MRAM_TO_ARAM ? r->dest : r->source;
    if (aram + at + n > XD_ARAM_SIZE) xd_fatal("Sound memory request outside its 16 MB: %08X + %X", (u32)aram, r->length);
    u8* a = xd_aram() + aram + at;
    if (r->type == ARQ_TYPE_MRAM_TO_ARAM) memcpy(a, (const u8*)r->source + at, n);
    else {
        memcpy((u8*)r->dest + at, a, n);
        if (xd_memory_written) xd_memory_written((u8*)r->dest + at, n);
    }
}

static void step(xd_irq* irq) {
    ARQRequest* r = s_high;
    if (r) {
        s_high = r->next;
        copy(r, 0, r->length);
    } else if ((r = s_low)) {
        u32 n = r->length - s_low_done;
        if (n > s_chunk) n = s_chunk;
        copy(r, s_low_done, n);
        s_low_done += n;
        if (s_low_done < r->length) {
            xd_irq_post(irq);
            return;
        }
        s_low = r->next;
        s_low_done = 0;
    } else {
        return;
    }
    if (s_high || s_low) xd_irq_post(irq);
    r->next = NULL;
    if (r->callback) r->callback((uintptr_t)r);
}

void ARQInit(void) {
    s_irq.run = step;
    s_ready = 1;
}
void ARQSetChunkSize(u32 size) { s_chunk = (size + 31) & ~31u; }
u32 ARQGetChunkSize(void) { return s_chunk; }

void ARQPostRequest(ARQRequest* r, u32 owner, u32 type, u32 priority, uintptr_t source, uintptr_t dest, u32 length,
                    ARQCallback callback) {
    if (!s_ready) xd_fatal("ARQPostRequest before ARQInit");
    BOOL level = OSDisableInterrupts();
    r->owner = owner;
    r->type = type;
    r->priority = priority;
    r->source = source;
    r->dest = dest;
    r->length = length;
    r->callback = callback;
    r->next = NULL;
    ARQRequest** p = priority == ARQ_PRIORITY_HIGH ? &s_high : &s_low;
    while (*p) p = &(*p)->next;
    *p = r;
    xd_irq_post(&s_irq);
    OSRestoreInterrupts(level);
}
