/* The console's instruction for a rough 1 / sqrt(x), which the game's files call by its name.
 *
 * The console looks its answer up in a table and is off by up to 1/4096. This one is far
 * closer, and that changes nothing the game sees: all 30 places that call it go on with
 * three Newton steps, which reach the same rounded root from any start within 1/4096
 * (tests/math/test_sqrt.c). Code that used the rough answer as it is would see a difference. */
double __frsqrte(double x);
double __frsqrte(double x) {
    /* Singles are much faster on the ARM11, and every caller passes one. */
    if (x >= 0x1p-126 && x < 0x1p127) return 1.0f / __builtin_sqrtf((float)x);
    return 1.0 / __builtin_sqrt(x); /* 0 gives infinity, less than 0 no number, as on the console */
}
