/* Threads, queues, messages, mutexes. The structures are this port's own: the
 * game only allocates them and passes pointers, it never reads the fields. */
#ifndef XD_OSTHREAD_H
#define XD_OSTHREAD_H
#include <dolphin/types.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef s32 OSPriority;
/* The console's register file. A crash goes to the 3DS's own screen, so only
 * the type exists here. */
typedef struct OSContext { u32 unused; } OSContext;
typedef struct OSThread OSThread;
typedef struct OSMutex OSMutex;

typedef struct OSThreadQueue {
    OSThread* head;
    OSThread* tail;
} OSThreadQueue;

enum OS_THREAD_STATE {
    OS_THREAD_STATE_READY = 1,
    OS_THREAD_STATE_RUNNING = 2,
    OS_THREAD_STATE_WAITING = 4,
    OS_THREAD_STATE_MORIBUND = 8
};

#define OS_PRIORITY_MIN 0
#define OS_PRIORITY_MAX 31
#define OS_PRIORITY_IDLE 31
#define OS_THREAD_ATTR_DETACH 1u

struct OSThread {
    void* sp;             /* saved stack pointer while switched out */
    u8* stack;            /* our own stack block, not the caller's */
    u32 stackSize;
    u16 state;            /* 0 = no such thread */
    u16 attr;
    s32 suspend;
    OSPriority priority;  /* effective, may be raised by a mutex */
    OSPriority base;
    int ints;             /* interrupt level to restore on switch in */
    OSThreadQueue* queue; /* the queue it is on, if any */
    OSThread* next;
    OSThread* prev;
    OSThread* allNext;
    OSThread* allPrev;
    OSThreadQueue joiners;
    OSMutex* waitingFor;
    OSMutex* held;        /* list of mutexes it owns */
    void* (*func)(void*);
    void* arg;
    void* result;
    void* coroutine;      /* GSthread now running on this thread */
};

typedef void (*OSIdleFunction)(void*);

BOOL OSCreateThread(OSThread* thread, void* (*func)(void*), void* param, void* stack, u32 stackSize,
                    OSPriority priority, u16 attr);
void OSExitThread(void* val);
void OSCancelThread(OSThread* thread);
void OSDetachThread(OSThread* thread);
BOOL OSJoinThread(OSThread* thread, void** val);
s32 OSResumeThread(OSThread* thread);
s32 OSSuspendThread(OSThread* thread);
void OSYieldThread(void);
OSThread* OSGetCurrentThread(void);
BOOL OSIsThreadTerminated(OSThread* thread);
BOOL OSIsThreadSuspended(OSThread* thread);
BOOL OSSetThreadPriority(OSThread* thread, OSPriority priority);
s32 OSGetThreadPriority(OSThread* thread);
OSThread* OSSetIdleFunction(OSIdleFunction idle, void* param, void* stack, u32 stackSize);
OSThread* OSGetIdleFunction(void);
s32 OSDisableScheduler(void);
s32 OSEnableScheduler(void);

void OSInitThreadQueue(OSThreadQueue* queue);
void OSSleepThread(OSThreadQueue* queue);
void OSWakeupThread(OSThreadQueue* queue);

struct OSMutex {
    OSThreadQueue queue;
    OSThread* thread;
    s32 count;
    OSMutex* nextHeld;
};
void OSInitMutex(OSMutex* mutex);
void OSLockMutex(OSMutex* mutex);
void OSUnlockMutex(OSMutex* mutex);
BOOL OSTryLockMutex(OSMutex* mutex);

typedef void* OSMessage;
#define OS_MESSAGE_NOBLOCK 0
#define OS_MESSAGE_BLOCK 1
typedef struct OSMessageQueue {
    OSMessage* slot;        /* ring of `slots` messages */
    s32 slots, waiting;     /* room, and how many are in it */
    s32 next;               /* the slot the next receiver takes */
    OSThreadQueue readers, writers;
} OSMessageQueue;
void OSInitMessageQueue(OSMessageQueue* mq, OSMessage* msgArray, s32 msgCount);
BOOL OSSendMessage(OSMessageQueue* mq, OSMessage msg, s32 flags);
BOOL OSJamMessage(OSMessageQueue* mq, OSMessage msg, s32 flags);
BOOL OSReceiveMessage(OSMessageQueue* mq, OSMessage* msg, s32 flags);

#ifdef __cplusplus
}
#endif
#endif
