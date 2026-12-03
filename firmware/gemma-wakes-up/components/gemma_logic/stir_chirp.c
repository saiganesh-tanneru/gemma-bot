#include "stir_chirp.h"

#include <math.h>

int stir_chirp_render(int16_t *dst, int dst_frames)
{
    const int tone = (STIR_CHIRP_SAMPLE_RATE * STIR_CHIRP_TONE_MS) / 1000;
    const float amp = 32767.f * 0.199526f; /* -14 dB */
    int i;
    if (dst_frames < STIR_CHIRP_FRAMES) {
        return 0;
    }
    for (i = 0; i < STIR_CHIRP_FRAMES; i++) {
        int hz = i < tone ? STIR_CHIRP_HZ_A : STIR_CHIRP_HZ_B;
        int local = i < tone ? i : i - tone;
        float env = 1.f;
        float edge = 0.004f * STIR_CHIRP_SAMPLE_RATE;
        if (local < edge) {
            env = local / edge;
        } else if (local > tone - edge) {
            env = (tone - local) / edge;
        }
        dst[i] = (int16_t)(amp * env * sinf(2.f * 3.14159265f * hz * local / STIR_CHIRP_SAMPLE_RATE));
    }
    return STIR_CHIRP_FRAMES;
}

int stir_chirp_peak(const int16_t *pcm, int frames)
{
    int peak = 0;
    int i;
    for (i = 0; i < frames; i++) {
        int a = pcm[i] < 0 ? -pcm[i] : pcm[i];
        if (a > peak) {
            peak = a;
        }
    }
    return peak;
}
