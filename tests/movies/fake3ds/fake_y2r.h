#ifndef FAKE_Y2R_H
#define FAKE_Y2R_H
typedef struct {
    int missing, no_event, refuse, never, waits; /* how it should behave */
    int conversions, waited;                     /* what it was asked */
} FakeY2r;
extern FakeY2r fake_y2r;
#endif
