/* A made-up machine for tests: its clock only moves when the code asks for the
 * time or waits, its disk is in memory, and every run gives the same result. */
#ifndef HOST_VIRTUAL_H
#define HOST_VIRTUAL_H
#include <xd_host.h>
#ifdef __cplusplus
extern "C" {
#endif
#define FIELD_TICKS 675675 /* 1/59.94 s */

void vh_put(const char* path, const void* data, uint32_t size); /* make a file */
uint8_t* vh_get(const char* path, uint32_t* size);              /* its bytes, or NULL */
void vh_advance(int64_t ticks);
extern int64_t vh_job_ticks;   /* how long one background job takes */
extern int vh_fail_reads;      /* the next n reads report an error */
extern int vh_fail_writes;
extern int vh_quiet;           /* keep the log to ourselves */
extern char vh_log[512];       /* the log's last line */
extern int vh_waits;           /* calls that put the CPU to sleep */
extern xd_buttons vh_buttons;
extern int64_t vh_start_date;
extern uint32_t vh_reset;

/* Every write and flush since vh_record was set, for power-cut tests. */
typedef struct vh_op {
    int64_t offset;
    uint8_t* data; /* NULL: a flush */
    uint32_t size;
} vh_op;
extern int vh_record;
extern vh_op vh_ops[4096];
extern int vh_op_count;
#ifdef __cplusplus
}
#endif
#endif
