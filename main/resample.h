// Sample rate conversion between the 24 kHz of the Live API and the 16 kHz
// the echo canceller works at. Windowed-sinc FIR, both filters at 48 kHz.
#pragma once

#include <stdint.h>

enum { RESAMPLE_TAPS = 96, RESAMPLE_HISTORY = RESAMPLE_TAPS / 2 };

typedef struct {
    int up, down;               // output rate = input rate * up / down
    int phase;                  // position of the next output, in 48 kHz steps
    int length;                 // input samples each output looks at
    float taps[RESAMPLE_TAPS];
    float history[RESAMPLE_HISTORY];
} resample_t;

// Supports 24000 → 16000 (up 2, down 3) and 16000 → 24000 (up 3, down 2).
void resample_init(resample_t *r, int up, int down);

// Returns the number of samples written: count * up / down, one more or less
// depending on the phase.
int resample_run(resample_t *r, const int16_t *in, int count, int16_t *out);
