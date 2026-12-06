#pragma once

#include <stdint.h>

/* Streaming "Chintu" detector.
 *
 * 16 kHz mono, 16 ms frames, 8 ms hop, 40-frame context (about 320 ms).
 * Each frame is 16 mean-removed log band energies. The classifier sees
 * every other frame plus the deltas: 640 features into a 24-unit ReLU net.
 * Audio is scored on the board. Nothing here opens a socket.
 *
 * WakeNet has no "Chintu" model and Espressif's custom WakeNet training is
 * a paid service. microWakeWord's trainer wants a TensorFlow desktop run
 * and large background corpora this tree does not vendor. This net is the
 * on-device engine: same C on the host and the chip, weights from
 * wakeword/train_chintu.py (espeak-ng voices, including Hindi, Telugu and
 * Tamil, plus a small vowel synthesizer). It is not a TFLite graph.
 */

#define WW_FS 16000
#define WW_FRAME 256
#define WW_HOP 128
#define WW_BANDS 16
#define WW_CONTEXT 40
#define WW_STRIDE 2
#define WW_STEPS (WW_CONTEXT / WW_STRIDE)
#define WW_FEATS (WW_STEPS * WW_BANDS * 2)
#define WW_HIDDEN 24
#define WW_HOT_NEED 3
#define WW_REFRACTORY_MS 2000
#define WW_FRAME_MS ((WW_HOP * 1000) / WW_FS)

typedef struct {
    int16_t hist[WW_FRAME];
    int16_t hop[WW_HOP];
    int16_t before;
    int filled;
    int hop_fill;
    float bands[WW_CONTEXT][WW_BANDS];
    int band_pos;
    int band_count;
    int hot;
    int refractory_ms;
    int total_samples;
    int last_score_milli;
    int score_hist[3];
    int score_hist_n;
    /* Highest threshold that still has three consecutive frames at or above it. */
    int peak3;
} ww_listener_t;

void ww_listener_init(ww_listener_t *w);

typedef void (*ww_feat_fn)(void *ctx, int end_sample, const float *feat);

/* Slides the window and, once the context is full, calls fn for each new step. */
void ww_listener_featurize(ww_listener_t *w, const int16_t *pcm, int n, ww_feat_fn fn, void *ctx);

/* 1 when the score stays at or above thr for WW_HOT_NEED frames.
 * A detection then waits WW_REFRACTORY_MS before another can fire.
 * score_milli may be NULL. */
int ww_listener_push(ww_listener_t *w, const int16_t *pcm, int n, int thr_milli, int *score_milli);

int ww_score_milli(const float feat[WW_FEATS]);
int ww_default_threshold_milli(void);
const char *ww_model_note(void);
int ww_model_is_placeholder(void);
