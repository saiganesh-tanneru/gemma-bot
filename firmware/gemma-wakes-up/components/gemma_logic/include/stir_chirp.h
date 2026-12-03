#pragma once

#include <stdint.h>

/* Soft two-tone "mm?": E5 then G5, sine, 110 ms each, about -14 dB.
 * This is the only synthesised cue. The yawn is a recording. */

#define STIR_CHIRP_HZ_A 659
#define STIR_CHIRP_HZ_B 784
#define STIR_CHIRP_TONE_MS 110
#define STIR_CHIRP_SAMPLE_RATE 44100
#define STIR_CHIRP_FRAMES ((STIR_CHIRP_SAMPLE_RATE * STIR_CHIRP_TONE_MS * 2) / 1000)

/* Writes mono int16 PCM. Returns the frame count (always STIR_CHIRP_FRAMES). */
int stir_chirp_render(int16_t *dst, int dst_frames);
int stir_chirp_peak(const int16_t *pcm, int frames);
