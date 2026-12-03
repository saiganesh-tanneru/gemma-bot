#pragma once

#include <stdint.h>

#include "face.h"

/* Measured gemma-baby-yawn.wav is 87318 frames at 44100 Hz = 1.980 s.
 * Act 3 is that long. Acts 4 and 5 keep their scored lengths and start earlier.
 * 1400+2200+1980+3400+3300 = 12280 ms, inside 12.9 s ± 1 s. */

#define GEMMA_YAWN_MS 1980u
#define GEMMA_ACT_STIR_MS 1400u
#define GEMMA_ACT_FLUTTER_MS 2200u
#define GEMMA_ACT_YAWN_MS GEMMA_YAWN_MS
#define GEMMA_ACT_LOOK_MS 3400u
#define GEMMA_ACT_FOUND_MS 3300u
#define GEMMA_RITUAL_MS (GEMMA_ACT_STIR_MS + GEMMA_ACT_FLUTTER_MS + GEMMA_ACT_YAWN_MS + GEMMA_ACT_LOOK_MS + GEMMA_ACT_FOUND_MS)
#define GEMMA_BOOT_SLEEP_MS 1000u
#define GEMMA_SERVO_DETACH_MS 20000u
#define GEMMA_DROWSY_BLINK_MS 1200u
#define GEMMA_DROWSY_BOW_MS 2000u
#define GEMMA_DROWSY_MS (GEMMA_DROWSY_BLINK_MS + GEMMA_YAWN_MS + GEMMA_DROWSY_BOW_MS)

typedef enum {
    G_BOOT = 0,
    G_SLEEP,
    G_CHARGING,
    G_STIR,
    G_FLUTTER,
    G_YAWN,
    G_LOOK,
    G_FOUND,
    G_IDLE,
    G_DROWSY,
    G_DIZZY
} gemma_state_t;

typedef enum {
    GEMMA_TRIG_PAT = 1,
    GEMMA_TRIG_WAKE,
    GEMMA_TRIG_ALARM,
    GEMMA_TRIG_SLEEP_CMD,
    GEMMA_TRIG_CLAP
} gemma_trig_t;

typedef enum {
    GEMMA_CUE_CHIRP = 1,
    GEMMA_CUE_DOUBLE = 2,
    GEMMA_CUE_YAWN = 4
} gemma_cue_t;

enum {
    GEMMA_TAG_MAX = 6,
    GEMMA_TAG_LEN = 48
};

typedef struct {
    gemma_state_t state;
    uint32_t state_ms;
    uint32_t now_ms;
    int charging;
    int charge_latched_in_ritual;
    uint32_t asleep_ms;
    int wakes_started;
    int bond;
    int energy_milli; /* 100000 = 100% */
    uint32_t energy_resid;
    int boredom;
    uint32_t boredom_resid;
    uint32_t quiet_ms;
    int mood; /* 0 content, 1 happy, 2 sleepy */
    uint32_t mood_left_ms;
    uint32_t rng;
    int ignored;
    int speech_events;
    int yawn_cues;
    int chirp_cues;
    uint32_t cues;
    int ntags;
    char tags[GEMMA_TAG_MAX][GEMMA_TAG_LEN];
    uint32_t pat_ms[4];
    int pat_n;
    uint32_t last_pat_ms;
    int react; /* 0 none, 1 pet, 2 wiggle, 3 clap, 4 name, 5 idle gesture */
    uint32_t react_ms;
    uint32_t react_dur;
    int idle_kind;
    int last_idle_kind;
    uint32_t idle_wait_ms;
    uint32_t idle_target_ms;
    uint32_t blink_wait_ms;
    uint32_t blink_close_ms;
    int found_settled;
    int boot_wake_latched;
} gemma_t;

void gemma_init(gemma_t *g, int charging, uint32_t seed);
void gemma_set_charging(gemma_t *g, int charging);
void gemma_trigger(gemma_t *g, gemma_trig_t trig);
void gemma_step(gemma_t *g, uint32_t dt_ms);
void gemma_face(const gemma_t *g, face_params_t *out);

int gemma_servos_attached(const gemma_t *g);
void gemma_head(const gemma_t *g, float *pan_deg, float *tilt_deg);
int gemma_yawn_active(const gemma_t *g);
int gemma_in_ritual(gemma_state_t s);
const char *gemma_state_name(gemma_state_t s);

/* Cues stick until taken, so a slow main loop cannot drop the edge. */
uint32_t gemma_take_cues(gemma_t *g);
