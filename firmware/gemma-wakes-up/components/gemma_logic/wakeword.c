#include "gemma_wakeword.h"

#include <math.h>
#include <string.h>

#ifndef WW_DUMP
#include "chintu_wake_model.h"
#endif

static const int WW_BIN[WW_BANDS] = {
    2, 3, 4, 5, 6, 8, 10, 13, 16, 20, 25, 31, 39, 49, 62, 78
};

static float s_cos[WW_BANDS][WW_FRAME];
static float s_sin[WW_BANDS][WW_FRAME];
static float s_hann[WW_FRAME];
static int s_tables;

static void ww_tables(void)
{
    int b;
    int n;
    if (s_tables) {
        return;
    }
    for (n = 0; n < WW_FRAME; n++) {
        s_hann[n] = 0.5f * (1.f - cosf((2.f * 3.14159265f * (float)n) / (float)(WW_FRAME - 1)));
    }
    for (b = 0; b < WW_BANDS; b++) {
        int k = WW_BIN[b];
        for (n = 0; n < WW_FRAME; n++) {
            float ang = (2.f * 3.14159265f * (float)k * (float)n) / (float)WW_FRAME;
            s_cos[b][n] = cosf(ang);
            s_sin[b][n] = sinf(ang);
        }
    }
    s_tables = 1;
}

void ww_listener_init(ww_listener_t *w)
{
    memset(w, 0, sizeof(*w));
}

static void frame_bands(const ww_listener_t *w, float bands[WW_BANDS])
{
    float x[WW_FRAME];
    float prev = (float)w->before;
    float mean = 0.f;
    int n;
    int b;
    for (n = 0; n < WW_FRAME; n++) {
        float s = (float)w->hist[n];
        x[n] = (s - 0.97f * prev) * s_hann[n];
        prev = s;
    }
    for (b = 0; b < WW_BANDS; b++) {
        float re = 0.f;
        float im = 0.f;
        float mag;
        for (n = 0; n < WW_FRAME; n++) {
            re += x[n] * s_cos[b][n];
            im += x[n] * s_sin[b][n];
        }
        mag = sqrtf(re * re + im * im);
        bands[b] = logf(mag + 1e-3f);
        mean += bands[b];
    }
    mean /= (float)WW_BANDS;
    for (b = 0; b < WW_BANDS; b++) {
        bands[b] -= mean;
    }
}

static void build_feat(const ww_listener_t *w, float feat[WW_FEATS])
{
    float seq[WW_STEPS][WW_BANDS];
    int base = WW_CONTEXT - 1 - (WW_STEPS - 1) * WW_STRIDE;
    int t;
    int b;
    for (t = 0; t < WW_STEPS; t++) {
        int rel = base + t * WW_STRIDE;
        int src = (w->band_pos + rel) % WW_CONTEXT;
        for (b = 0; b < WW_BANDS; b++) {
            seq[t][b] = w->bands[src][b];
        }
    }
    for (t = 0; t < WW_STEPS; t++) {
        for (b = 0; b < WW_BANDS; b++) {
            float cur = seq[t][b];
            float prev = seq[t == 0 ? 0 : t - 1][b];
            feat[t * WW_BANDS + b] = cur;
            feat[WW_STEPS * WW_BANDS + t * WW_BANDS + b] = cur - prev;
        }
    }
}

static void emit_frame(ww_listener_t *w, ww_feat_fn fn, void *ctx)
{
    float bands[WW_BANDS];
    float feat[WW_FEATS];
    frame_bands(w, bands);
    memcpy(w->bands[w->band_pos], bands, sizeof(bands));
    w->band_pos++;
    if (w->band_pos >= WW_CONTEXT) {
        w->band_pos = 0;
    }
    if (w->band_count < WW_CONTEXT) {
        w->band_count++;
    }
    if (w->band_count < WW_CONTEXT || !fn) {
        return;
    }
    build_feat(w, feat);
    fn(ctx, w->total_samples, feat);
}

void ww_listener_featurize(ww_listener_t *w, const int16_t *pcm, int n, ww_feat_fn fn, void *ctx)
{
    int off = 0;
    ww_tables();
    while (off < n) {
        int space;
        int take;
        if (w->filled < WW_FRAME) {
            space = WW_FRAME - w->filled;
        } else {
            space = WW_HOP - w->hop_fill;
        }
        take = n - off;
        if (take > space) {
            take = space;
        }
        if (w->filled < WW_FRAME) {
            memcpy(w->hist + w->filled, pcm + off, (size_t)take * sizeof(int16_t));
            w->filled += take;
            w->total_samples += take;
            off += take;
            if (w->filled == WW_FRAME) {
                w->before = 0;
                emit_frame(w, fn, ctx);
                w->hop_fill = 0;
            }
            continue;
        }
        memcpy(w->hop + w->hop_fill, pcm + off, (size_t)take * sizeof(int16_t));
        w->hop_fill += take;
        w->total_samples += take;
        off += take;
        if (w->hop_fill == WW_HOP) {
            w->before = w->hist[WW_HOP - 1];
            memmove(w->hist, w->hist + WW_HOP, (size_t)(WW_FRAME - WW_HOP) * sizeof(int16_t));
            memcpy(w->hist + (WW_FRAME - WW_HOP), w->hop, (size_t)WW_HOP * sizeof(int16_t));
            w->hop_fill = 0;
            emit_frame(w, fn, ctx);
        }
    }
}

#ifndef WW_DUMP

int ww_score_milli(const float feat[WW_FEATS])
{
    float hidden[WW_HIDDEN];
    float logit;
    float p;
    int j;
    int i;
    for (j = 0; j < WW_HIDDEN; j++) {
        float s = WW_B1[j];
        const float *row = WW_W1 + (size_t)j * WW_FEATS;
        for (i = 0; i < WW_FEATS; i++) {
            float z = (feat[i] - WW_MEAN[i]) * WW_INV_STD[i];
            s += z * row[i];
        }
        hidden[j] = s > 0.f ? s : 0.f;
    }
    logit = WW_B2;
    for (j = 0; j < WW_HIDDEN; j++) {
        logit += hidden[j] * WW_W2[j];
    }
    if (logit > 20.f) {
        logit = 20.f;
    } else if (logit < -20.f) {
        logit = -20.f;
    }
    p = 1.f / (1.f + expf(-logit));
    if (p < 0.f) {
        p = 0.f;
    } else if (p > 1.f) {
        p = 1.f;
    }
    return (int)(p * 1000.f + 0.5f);
}

struct ww_push_ctx {
    ww_listener_t *w;
    int thr;
    int det;
};

static void on_scored_frame(void *ctx, int end_sample, const float *feat)
{
    struct ww_push_ctx *c = ctx;
    int score = ww_score_milli(feat);
    int slot;
    (void)end_sample;
    c->w->last_score_milli = score;
    slot = c->w->score_hist_n % 3;
    c->w->score_hist[slot] = score;
    c->w->score_hist_n++;
    if (c->w->score_hist_n >= 3) {
        int m = c->w->score_hist[0];
        if (c->w->score_hist[1] < m) {
            m = c->w->score_hist[1];
        }
        if (c->w->score_hist[2] < m) {
            m = c->w->score_hist[2];
        }
        if (m > c->w->peak3) {
            c->w->peak3 = m;
        }
    }
    if (c->w->refractory_ms > 0) {
        c->w->refractory_ms -= WW_FRAME_MS;
        if (c->w->refractory_ms < 0) {
            c->w->refractory_ms = 0;
        }
        c->w->hot = 0;
        return;
    }
    if (score >= c->thr) {
        c->w->hot++;
    } else {
        c->w->hot = 0;
    }
    if (c->w->hot >= WW_HOT_NEED) {
        c->det = 1;
        c->w->hot = 0;
        c->w->refractory_ms = WW_REFRACTORY_MS;
    }
}

int ww_listener_push(ww_listener_t *w, const int16_t *pcm, int n, int thr_milli, int *score_milli)
{
    struct ww_push_ctx c;
    c.w = w;
    c.thr = thr_milli;
    c.det = 0;
    ww_listener_featurize(w, pcm, n, on_scored_frame, &c);
    if (score_milli) {
        *score_milli = w->last_score_milli;
    }
    return c.det;
}

int ww_default_threshold_milli(void)
{
    return WW_DEFAULT_THR_MILLI;
}

const char *ww_model_note(void)
{
    return WW_MODEL_NOTE;
}

int ww_model_is_placeholder(void)
{
    return WW_MODEL_PLACEHOLDER;
}

#endif /* WW_DUMP */

#if defined(WW_DUMP) || defined(WW_TOOL)

#include <stdio.h>
#include <stdlib.h>

#ifdef WW_DUMP

static void dump_feat(void *ctx, int end_sample, const float *feat)
{
    int32_t end = end_sample;
    FILE *out = ctx;
    fwrite(&end, sizeof(end), 1, out);
    fwrite(feat, sizeof(float), WW_FEATS, out);
}

int main(int argc, char **argv)
{
    FILE *in;
    ww_listener_t w;
    int16_t buf[256];
    size_t n;
    if (argc < 2) {
        fprintf(stderr, "usage: ww_dump file.raw\n");
        return 1;
    }
    in = fopen(argv[1], "rb");
    if (!in) {
        perror(argv[1]);
        return 1;
    }
    ww_listener_init(&w);
    while ((n = fread(buf, sizeof(int16_t), 256, in)) > 0) {
        ww_listener_featurize(&w, buf, (int)n, dump_feat, stdout);
    }
    fclose(in);
    return 0;
}

#else

int main(int argc, char **argv)
{
    FILE *in;
    ww_listener_t w;
    int16_t buf[256];
    size_t n;
    int thr;
    int det = 0;
    int max_score = 0;
    int score = 0;
    if (argc < 3) {
        fprintf(stderr, "usage: ww_score thr file.raw\n");
        return 1;
    }
    thr = atoi(argv[1]);
    in = fopen(argv[2], "rb");
    if (!in) {
        perror(argv[2]);
        return 1;
    }
    ww_listener_init(&w);
    while ((n = fread(buf, sizeof(int16_t), 256, in)) > 0) {
        int d = ww_listener_push(&w, buf, (int)n, thr, &score);
        if (score > max_score) {
            max_score = score;
        }
        if (d) {
            det = 1;
        }
    }
    fclose(in);
    printf("det %d max %d peak3 %d\n", det, max_score, w.peak3);
    return 0;
}

#endif
#endif
