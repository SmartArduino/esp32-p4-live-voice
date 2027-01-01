#include "resample.h"

#include <math.h>
#include <string.h>

void resample_init(resample_t *r, int up, int down)
{
    memset(r, 0, sizeof(*r));
    r->up = up;
    r->down = down;
    r->length = RESAMPLE_TAPS / up;

    // Blackman-windowed low pass at 7.2 kHz, just below the 8 kHz that a
    // 16 kHz signal can carry. Each phase is scaled to unity gain at DC.
    const float pi = 3.14159265f, cutoff = 7200.0f / 48000.0f;
    for (int i = 0; i < RESAMPLE_TAPS; i++) {
        float x = (float)i - (RESAMPLE_TAPS - 1) / 2.0f;        // never zero, the length is even
        float w = (float)i / (RESAMPLE_TAPS - 1);
        r->taps[i] = sinf(2 * pi * cutoff * x) / (pi * x) *
                     (0.42f - 0.5f * cosf(2 * pi * w) + 0.08f * cosf(4 * pi * w));
    }
    for (int phase = 0; phase < up; phase++) {
        float sum = 0;
        for (int i = phase; i < RESAMPLE_TAPS; i += up) sum += r->taps[i];
        for (int i = phase; i < RESAMPLE_TAPS; i += up) r->taps[i] /= sum;
    }
}

int resample_run(resample_t *r, const int16_t *in, int count, int16_t *out)
{
    int written = 0;
    for (int n = 0; n < count; n++) {
        memmove(r->history + 1, r->history, (size_t)(r->length - 1) * sizeof(float));
        r->history[0] = in[n];
        // Outputs that fall between this input sample and the next one.
        for (; r->phase < r->up; r->phase += r->down) {
            float sum = 0;
            for (int i = 0; i < r->length; i++) sum += r->history[i] * r->taps[i * r->up + r->phase];
            int value = (int)lrintf(sum);
            out[written++] = (int16_t)(value > 32767 ? 32767 : value < -32768 ? -32768 : value);
        }
        r->phase -= r->up;
    }
    return written;
}
