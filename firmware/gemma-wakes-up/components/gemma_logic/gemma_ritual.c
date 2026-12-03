#include "gemma_ritual.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static float smooth(float u)
{
    if (u <= 0.f) {
        return 0.f;
    }
    if (u >= 1.f) {
        return 1.f;
    }
    return u * u * (3.f - 2.f * u);
}

static float lerp(float a, float b, float u)
{
    return a + (b - a) * smooth(u);
}

static int clampi(int v, int lo, int hi)
{
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

int gemma_in_ritual(gemma_state_t s)
{
    return s == G_STIR || s == G_FLUTTER || s == G_YAWN || s == G_LOOK || s == G_FOUND;
}

const char *gemma_state_name(gemma_state_t s)
{
    switch (s) {
    case G_BOOT: return "BOOT_SLEEP";
    case G_SLEEP: return "SLEEP";
    case G_CHARGING: return "CHARGING_SLEEP";
    case G_STIR: return "STIR";
    case G_FLUTTER: return "FLUTTER";
    case G_YAWN: return "YAWN";
    case G_LOOK: return "LOOK_AROUND";
    case G_FOUND: return "FOUND_YOU";
    case G_IDLE: return "IDLE_AWAKE";
    case G_DROWSY: return "DROWSY";
    case G_DIZZY: return "DIZZY";
    default: return "UNKNOWN";
    }
}

static uint32_t rnd(gemma_t *g)
{
    g->rng ^= g->rng << 13;
    g->rng ^= g->rng >> 17;
    g->rng ^= g->rng << 5;
    return g->rng ? g->rng : 1u;
}

static void add_tag(gemma_t *g, const char *text)
{
    if (g->ntags >= GEMMA_TAG_MAX) {
        return;
    }
    snprintf(g->tags[g->ntags], GEMMA_TAG_LEN, "%s", text);
    g->ntags++;
}

static void set_mood(gemma_t *g, int mood)
{
    g->mood = mood;
    if (mood == 1) {
        g->mood_left_ms = 20u * 60u * 1000u;
    } else if (mood == 2) {
        g->mood_left_ms = 10u * 60u * 1000u;
    } else {
        g->mood_left_ms = 0;
    }
}

static void note_interaction(gemma_t *g)
{
    g->boredom = 0;
    g->boredom_resid = 0;
    g->quiet_ms = 0;
}

static int asleep_state(gemma_state_t s)
{
    return s == G_SLEEP || s == G_CHARGING || s == G_BOOT;
}

static void enter(gemma_t *g, gemma_state_t s, uint32_t carry)
{
    gemma_state_t prev = g->state;
    if ((s == G_SLEEP || s == G_CHARGING) && (prev == G_SLEEP || prev == G_CHARGING)) {
        g->state = s;
        return;
    }
    g->state = s;
    g->state_ms = carry;
    g->react = 0;
    g->react_ms = 0;
    if (s == G_STIR && !gemma_in_ritual(prev)) {
        g->wakes_started++;
        g->cues |= GEMMA_CUE_CHIRP;
        g->chirp_cues++;
        add_tag(g, "[BOT: mood=sleepy]");
        set_mood(g, 2);
        g->asleep_ms = 0;
    } else if (s == G_FLUTTER) {
        add_tag(g, "[BOT: mood=sleepy, gesture=blink_slow]");
    } else if (s == G_YAWN) {
        g->cues |= GEMMA_CUE_YAWN;
        g->yawn_cues++;
        add_tag(g, "[BOT: mood=sleepy, gesture=yawn]");
    } else if (s == G_FOUND) {
        g->found_settled = 0;
    } else if (s == G_IDLE) {
        g->blink_wait_ms = 2400u + (rnd(g) % 3100u);
        g->blink_close_ms = 0;
        g->idle_wait_ms = 0;
        g->idle_target_ms = 20000u + (rnd(g) % 25001u);
        g->last_idle_kind = 0;
        g->energy_milli = 100000;
        g->boredom = 0;
        g->boredom_resid = 0;
        set_mood(g, 0);
    } else if (s == G_SLEEP || s == G_CHARGING) {
        g->asleep_ms = carry;
        g->energy_milli = 100000;
        g->energy_resid = 0;
    } else if (s == G_DROWSY) {
        set_mood(g, 2);
    }
}

int gemma_servos_attached(const gemma_t *g)
{
    if (g->state == G_SLEEP || g->state == G_CHARGING) {
        return g->asleep_ms < GEMMA_SERVO_DETACH_MS;
    }
    return 1;
}

int gemma_yawn_active(const gemma_t *g)
{
    if (g->state == G_YAWN) {
        return 1;
    }
    if (g->state == G_DROWSY && g->state_ms >= GEMMA_DROWSY_BLINK_MS &&
        g->state_ms < GEMMA_DROWSY_BLINK_MS + GEMMA_YAWN_MS) {
        return 1;
    }
    if (g->state == G_IDLE && g->react == 5 && g->idle_kind == 4) {
        return 1;
    }
    return 0;
}

uint32_t gemma_take_cues(gemma_t *g)
{
    uint32_t c = g->cues;
    g->cues = 0;
    return c;
}

void gemma_init(gemma_t *g, int charging, uint32_t seed)
{
    memset(g, 0, sizeof(*g));
    g->rng = seed ? seed : 1u;
    g->charging = charging ? 1 : 0;
    g->energy_milli = 100000;
    g->state = G_BOOT;
    g->state_ms = 0;
}

static void begin_pet(gemma_t *g, int kind)
{
    g->react = kind;
    g->react_ms = 0;
    g->react_dur = kind == 2 ? 800u : 900u;
    note_interaction(g);
    set_mood(g, 1);
    if (g->bond < 100) {
        g->bond++;
    }
    if (kind == 1) {
        g->cues |= GEMMA_CUE_DOUBLE;
        g->chirp_cues++;
        add_tag(g, "[BOT: mood=happy]");
    } else {
        add_tag(g, "[BOT: mood=happy]");
    }
}

static void begin_dizzy(gemma_t *g)
{
    g->state = G_DIZZY;
    g->state_ms = 0;
    g->react = 0;
    note_interaction(g);
    add_tag(g, "[BOT: mood=dizzy]");
}

static void on_pat(gemma_t *g)
{
    int i;
    int recent = 0;
    uint32_t prev = g->last_pat_ms;
    int had = g->pat_n > 0;
    if (gemma_in_ritual(g->state) || g->state == G_BOOT) {
        if (g->state == G_BOOT && g->charging) {
            g->boot_wake_latched = 1;
        } else {
            g->ignored++;
        }
        return;
    }
    if (g->state == G_SLEEP || g->state == G_CHARGING || g->state == G_DROWSY) {
        enter(g, G_STIR, 0);
        g->last_pat_ms = g->now_ms;
        return;
    }
    g->pat_ms[g->pat_n % 4] = g->now_ms;
    g->pat_n++;
    for (i = 0; i < 4 && i < g->pat_n; i++) {
        uint32_t t = g->pat_ms[(g->pat_n - 1 - i) % 4];
        if (g->now_ms - t <= 3000u) {
            recent++;
        }
    }
    g->last_pat_ms = g->now_ms;
    if (recent >= 4) {
        begin_dizzy(g);
        return;
    }
    if (had && g->now_ms - prev <= 10000u) {
        begin_pet(g, 2);
    } else {
        begin_pet(g, 1);
    }
}

void gemma_trigger(gemma_t *g, gemma_trig_t trig)
{
    if (gemma_in_ritual(g->state)) {
        g->ignored++;
        return;
    }
    if (trig == GEMMA_TRIG_PAT) {
        on_pat(g);
        return;
    }
    if (trig == GEMMA_TRIG_WAKE || trig == GEMMA_TRIG_ALARM) {
        if (g->state == G_BOOT && g->charging) {
            g->boot_wake_latched = 1;
            return;
        }
        if (g->state == G_SLEEP || g->state == G_CHARGING || g->state == G_DROWSY || g->state == G_BOOT) {
            if (g->state == G_BOOT && !g->charging) {
                g->ignored++;
                return;
            }
            enter(g, G_STIR, 0);
            return;
        }
        if (g->state == G_IDLE || g->state == G_DIZZY) {
            g->react = 4;
            g->react_ms = 0;
            g->react_dur = 800;
            g->cues |= GEMMA_CUE_CHIRP;
            g->chirp_cues++;
            note_interaction(g);
            if (g->state == G_DIZZY) {
                g->state = G_IDLE;
                g->state_ms = 0;
            }
        }
        return;
    }
    if (trig == GEMMA_TRIG_CLAP) {
        if (asleep_state(g->state) || g->state == G_DROWSY) {
            return;
        }
        g->react = 3;
        g->react_ms = 0;
        g->react_dur = 1000;
        return;
    }
    if (trig == GEMMA_TRIG_SLEEP_CMD) {
        if (g->state == G_IDLE || g->state == G_DIZZY) {
            enter(g, G_DROWSY, 0);
        }
    }
}

void gemma_set_charging(gemma_t *g, int charging)
{
    charging = charging ? 1 : 0;
    if (charging == g->charging) {
        return;
    }
    g->charging = charging;
    if (charging) {
        if (gemma_in_ritual(g->state)) {
            g->charge_latched_in_ritual = 1;
            return;
        }
        if (g->state == G_BOOT) {
            return;
        }
        if (g->state == G_SLEEP) {
            enter(g, G_CHARGING, g->asleep_ms);
            return;
        }
        enter(g, G_CHARGING, 0);
        return;
    }
    g->charge_latched_in_ritual = 0;
    if (g->state == G_CHARGING) {
        enter(g, G_STIR, 0);
    }
}

static void fire_idle(gemma_t *g)
{
    int kind = 1;
    int guard = 0;
    int sleepy = g->energy_milli < 25000 || g->mood == 2;
    do {
        uint32_t r = rnd(g) % 100u;
        if (g->boredom > 85) {
            kind = 5;
        } else if (sleepy && r < 50u) {
            kind = 4;
        } else if (g->boredom > 60 && r < 40u) {
            kind = 5;
        } else if (r < 25u) {
            kind = 1;
        } else if (r < 50u) {
            kind = 2;
        } else if (r < 75u) {
            kind = 3;
        } else {
            kind = 4;
        }
        guard++;
    } while (kind == g->last_idle_kind && guard < 6);
    g->last_idle_kind = kind;
    g->idle_kind = kind;
    g->react = 5;
    g->react_ms = 0;
    g->react_dur = kind == 4 ? GEMMA_YAWN_MS : 1500u;
    if (kind == 4) {
        g->cues |= GEMMA_CUE_YAWN;
        g->yawn_cues++;
        add_tag(g, "[BOT: mood=sleepy, gesture=yawn]");
    } else if (kind == 5) {
        g->cues |= GEMMA_CUE_CHIRP;
        g->chirp_cues++;
        add_tag(g, "[BOT: mood=content]");
    } else if (kind == 3) {
        add_tag(g, "[BOT: mood=sleepy, gesture=blink_slow]");
    }
}

static void step_idle_meters(gemma_t *g, uint32_t dt)
{
    g->quiet_ms += dt;
    g->energy_resid += dt;
    while (g->energy_resid >= 144u && g->energy_milli > 0) {
        g->energy_resid -= 144u;
        g->energy_milli--;
    }
    g->boredom_resid += dt;
    while (g->boredom_resid >= 90000u && g->boredom < 100) {
        g->boredom_resid -= 90000u;
        g->boredom++;
    }
    if (g->mood_left_ms > 0) {
        if (g->mood_left_ms <= dt) {
            g->mood_left_ms = 0;
            g->mood = 0;
        } else {
            g->mood_left_ms -= dt;
        }
    }
    if (g->bond > 0) {
        /* Decay is over days. Track it in quiet? Use now via a resid on rng side. */
    }
}

static void maybe_leave_found(gemma_t *g)
{
    if (g->state != G_FOUND) {
        return;
    }
    if (g->found_settled < 1 && g->state_ms >= 500u) {
        g->found_settled = 1;
        add_tag(g, "[BOT: mood=happy, gesture=nod]");
        set_mood(g, 1);
    }
    if (g->found_settled < 2 && g->state_ms >= 1700u) {
        g->found_settled = 2;
        if (g->bond < 100) {
            g->bond++;
        }
        g->energy_milli = 100000;
        g->boredom = 0;
        g->boredom_resid = 0;
        add_tag(g, "[BOT: mood=content]");
        set_mood(g, 0);
    }
}

static void advance(gemma_t *g)
{
    uint32_t over;
    for (;;) {
        if (g->state == G_BOOT && g->state_ms >= GEMMA_BOOT_SLEEP_MS) {
            over = g->state_ms - GEMMA_BOOT_SLEEP_MS;
            if (g->charging && !g->boot_wake_latched) {
                enter(g, G_CHARGING, 0);
            } else {
                g->boot_wake_latched = 0;
                enter(g, G_STIR, over);
            }
            continue;
        }
        if (g->state == G_STIR && g->state_ms >= GEMMA_ACT_STIR_MS) {
            enter(g, G_FLUTTER, g->state_ms - GEMMA_ACT_STIR_MS);
            continue;
        }
        if (g->state == G_FLUTTER && g->state_ms >= GEMMA_ACT_FLUTTER_MS) {
            enter(g, G_YAWN, g->state_ms - GEMMA_ACT_FLUTTER_MS);
            continue;
        }
        if (g->state == G_YAWN && g->state_ms >= GEMMA_ACT_YAWN_MS) {
            enter(g, G_LOOK, g->state_ms - GEMMA_ACT_YAWN_MS);
            continue;
        }
        if (g->state == G_LOOK && g->state_ms >= GEMMA_ACT_LOOK_MS) {
            enter(g, G_FOUND, g->state_ms - GEMMA_ACT_LOOK_MS);
            continue;
        }
        if (g->state == G_FOUND) {
            maybe_leave_found(g);
            if (g->state_ms >= GEMMA_ACT_FOUND_MS) {
                over = g->state_ms - GEMMA_ACT_FOUND_MS;
                if (g->charging || g->charge_latched_in_ritual) {
                    g->charge_latched_in_ritual = 0;
                    g->charging = 1;
                    enter(g, G_CHARGING, 0);
                } else {
                    enter(g, G_IDLE, over);
                }
                continue;
            }
        }
        if (g->state == G_DROWSY && g->state_ms >= GEMMA_DROWSY_MS) {
            enter(g, g->charging ? G_CHARGING : G_SLEEP, 0);
            continue;
        }
        if (g->state == G_DIZZY && g->state_ms >= 2000u) {
            enter(g, G_IDLE, 0);
            continue;
        }
        break;
    }
    if (g->state == G_DROWSY && g->state_ms >= GEMMA_DROWSY_BLINK_MS &&
        g->state_ms < GEMMA_DROWSY_BLINK_MS + 30u && g->yawn_cues >= 0) {
        /* Emit the solo-yawn cue once, on the first steps of that window. */
    }
}

void gemma_step(gemma_t *g, uint32_t dt_ms)
{
    g->ntags = 0;
    g->now_ms += dt_ms;
    g->state_ms += dt_ms;
    if (g->state == G_SLEEP || g->state == G_CHARGING) {
        g->asleep_ms += dt_ms;
    }
    if (g->react) {
        g->react_ms += dt_ms;
        if (g->react_ms >= g->react_dur) {
            g->react = 0;
        }
    }
    maybe_leave_found(g);
    if (g->state == G_DROWSY) {
        uint32_t yawn_at = GEMMA_DROWSY_BLINK_MS;
        if (g->state_ms >= yawn_at && g->state_ms - dt_ms < yawn_at) {
            g->cues |= GEMMA_CUE_YAWN;
            g->yawn_cues++;
            add_tag(g, "[BOT: mood=sleepy, gesture=yawn]");
        }
    }
    advance(g);
    if (g->state == G_IDLE && !g->react) {
        step_idle_meters(g, dt_ms);
        g->idle_wait_ms += dt_ms;
        if (g->blink_close_ms > 0) {
            if (g->blink_close_ms <= dt_ms) {
                g->blink_close_ms = 0;
                g->blink_wait_ms = 2400u + (rnd(g) % 3100u);
            } else {
                g->blink_close_ms -= dt_ms;
            }
        } else if (g->blink_wait_ms <= dt_ms) {
            g->blink_close_ms = 120;
            g->blink_wait_ms = 0;
        } else {
            g->blink_wait_ms -= dt_ms;
        }
        if (g->idle_wait_ms >= g->idle_target_ms) {
            fire_idle(g);
            g->idle_wait_ms = 0;
            g->idle_target_ms = 20000u + (rnd(g) % 25001u);
        }
        if (g->energy_milli <= 0 || g->quiet_ms >= 30u * 60u * 1000u) {
            enter(g, G_DROWSY, 0);
        }
    }
    if (g->mood == 0 && g->energy_milli < 25000 && g->state == G_IDLE) {
        set_mood(g, 2);
    }
}

static int flutter_h(uint32_t t)
{
    static const int seg[5] = {480, 320, 520, 280, 600};
    static const int h0[5] = {19, 48, 26, 61, 35};
    static const int h1[5] = {48, 26, 61, 35, 70};
    uint32_t acc = 0;
    int i;
    if (t >= GEMMA_ACT_FLUTTER_MS) {
        return 70;
    }
    for (i = 0; i < 5; i++) {
        if (t < acc + (uint32_t)seg[i]) {
            float u = (float)(t - acc) / (float)seg[i];
            return (int)lroundf(h0[i] + (h1[i] - h0[i]) * smooth(u));
        }
        acc += (uint32_t)seg[i];
    }
    return 70;
}

static int stir_h(uint32_t t, int right)
{
    if (!right) {
        if (t >= 400u) {
            return 19;
        }
        return (int)lroundf(13.f + 6.f * ((float)t / 400.f));
    }
    if (t < 800u) {
        return 13;
    }
    if (t >= 1200u) {
        return 19;
    }
    return (int)lroundf(13.f + 6.f * ((float)(t - 800u) / 400.f));
}

static void eyes_open(face_params_t *p, int hl, int hr, int cy)
{
    face_eye(&p->eye_l, FACE_EYE_CX_L, cy, FACE_EYE_W, hl);
    face_eye(&p->eye_r, FACE_EYE_CX_R, cy, FACE_EYE_W, hr);
    p->show_l = p->show_r = 1;
}

static void content(face_params_t *p)
{
    p->mouth_kind = 1;
    p->mouth.x = 180;
    p->mouth.y = 303;
    p->mouth.w = 51;
    p->mouth.h = 16;
    p->mouth.r = 8;
}

static void drift_of(const gemma_t *g, face_params_t *p)
{
    float a = (float)(g->now_ms % 6000u) / 6000.f * 6.2831853f;
    p->drift_x = (int)lroundf(3.f * sinf(a));
    p->drift_y = (int)lroundf(3.f * sinf(a * 0.7f));
}

static void sleep_face(const gemma_t *g, face_params_t *p, int bolt)
{
    float b = sinf((float)(g->now_ms % 4000u) / 4000.f * 6.2831853f);
    uint32_t zc = g->now_ms % 3600u;
    face_pose_sleep(p);
    p->bob_px = (int)lroundf(3.f * b);
    if (zc < 3000u) {
        float u = (float)zc / 3000.f;
        p->z_x = 248 + (int)lroundf(19.f * u);
        p->z_y = 52 - (int)lroundf(19.f * u);
        p->z_alpha = 1.f;
    } else {
        p->z_x = 267;
        p->z_y = 33;
        p->z_alpha = 1.f - (float)(zc - 3000u) / 600.f;
    }
    p->z_on = p->z_alpha > 0.02f;
    p->bolt = bolt;
    p->bolt_shift = (int)lroundf(2.f * sinf((float)g->now_ms / 500.f));
}

static void yawn_mouth(face_params_t *p, float open, float wobble)
{
    float s = open * (1.f + wobble);
    int w = (int)lroundf(115.f * s);
    int h = (int)lroundf(90.f * s);
    if (w < 1) {
        w = 1;
    }
    if (h < 1) {
        h = 1;
    }
    p->mouth_kind = 2;
    p->mouth.w = w;
    p->mouth.h = h;
    p->mouth.x = 205 - w / 2;
    p->mouth.y = 284 - h / 2;
    p->mouth.r = 0;
    p->tongue = open > 0.5f;
}

static float yawn_open_at(uint32_t t)
{
    if (t < 500u) {
        return smooth((float)t / 500.f);
    }
    if (t < GEMMA_YAWN_MS - 300u) {
        return 1.f;
    }
    return 1.f - smooth((float)(t - (GEMMA_YAWN_MS - 300u)) / 300.f);
}

static void apply_yawn_face(const gemma_t *g, face_params_t *p, uint32_t t)
{
    float u = t < 400u ? (float)t / 400.f : (t > GEMMA_YAWN_MS - 300u ? (float)(t - (GEMMA_YAWN_MS - 300u)) / 300.f : 1.f);
    int scrunch = t < GEMMA_YAWN_MS - 300u;
    int hl;
    int hr;
    int cy;
    int wl;
    float open = yawn_open_at(t);
    float wob = 0.04f * sinf((float)g->now_ms / 140.f);
    if (!scrunch) {
        float k = 1.f - smooth(u);
        hl = (int)lroundf(13.f + (70.f - 13.f) * (1.f - k));
        hr = (int)lroundf(26.f + (70.f - 26.f) * (1.f - k));
        cy = (int)lroundf(219.f + 20.f * (1.f - k));
        wl = (int)lroundf(90.f + (83.f - 90.f) * (1.f - k));
        if (t >= GEMMA_YAWN_MS - 20u) {
            hl = hr = 70;
            cy = FACE_EYE_CY;
            wl = FACE_EYE_W;
            open = 0.f;
        }
    } else if (t < 400u) {
        hl = (int)lroundf(70.f + (13.f - 70.f) * smooth(u));
        hr = (int)lroundf(70.f + (26.f - 70.f) * smooth(u));
        cy = (int)lroundf(239.f + (219.f - 239.f) * smooth(u));
        wl = (int)lroundf(83.f + 7.f * smooth(u));
    } else {
        hl = 13;
        hr = 26;
        cy = 219;
        wl = 90;
    }
    face_eye(&p->eye_l, FACE_EYE_CX_L, cy, wl, hl);
    face_eye(&p->eye_r, FACE_EYE_CX_R, cy, FACE_EYE_W, hr);
    p->show_l = p->show_r = 1;
    p->fill = p->mouth_fill = FACE_COL_YAWN;
    p->catchlight = 0;
    p->panel = 0xD9;
    p->bob_px = (int)lroundf(5.f * sinf((float)g->now_ms / 180.f));
    yawn_mouth(p, open, open > 0.85f ? wob : 0.f);
}

void gemma_face(const gemma_t *g, face_params_t *p)
{
    uint32_t t = g->state_ms;
    face_clear(p);
    if (g->state == G_BOOT || g->state == G_SLEEP || g->state == G_CHARGING) {
        sleep_face(g, p, g->state == G_CHARGING || (g->state == G_BOOT && g->charging));
        if (g->state == G_BOOT && g->charging) {
            p->bolt = 1;
        }
        return;
    }
    drift_of(g, p);
    if (g->state == G_STIR) {
        int hl = stir_h(t, 0);
        int hr = stir_h(t, 1);
        eyes_open(p, hl, hr, FACE_EYE_CY);
        content(p);
        p->fill = p->mouth_fill = FACE_COL_STIR;
        p->catchlight = hl > 13 || hr > 13;
        p->panel = 0x8C;
        if (t < 400u) {
            p->z_on = 1;
            p->z_alpha = 1.f - (float)t / 400.f;
            p->z_x = 248;
            p->z_y = 52;
        }
        return;
    }
    if (g->state == G_FLUTTER) {
        int hl = flutter_h(t);
        int hr = t < 60u ? 19 : flutter_h(t - 60u);
        eyes_open(p, hl, hr, FACE_EYE_CY);
        content(p);
        p->fill = p->mouth_fill = FACE_COL_FLUTTER;
        p->catchlight = 1;
        p->panel = 0xB2;
        return;
    }
    if (g->state == G_YAWN) {
        p->drift_x = p->drift_y = 0;
        apply_yawn_face(g, p, t);
        return;
    }
    if (g->state == G_LOOK) {
        int gaze = t < 1250u ? -19 : (t < 2500u ? 19 : 0);
        eyes_open(p, 70, 70, FACE_EYE_CY);
        p->mouth_kind = 1;
        p->mouth.x = 183;
        p->mouth.y = 296;
        p->mouth.w = 45;
        p->mouth.h = 26;
        p->mouth.r = 13;
        p->fill = p->mouth_fill = FACE_COL_CYAN;
        p->catchlight = 2;
        p->gaze_px = gaze;
        p->panel = 0xF0;
        return;
    }
    if (g->state == G_FOUND) {
        eyes_open(p, 70, 70, FACE_EYE_CY);
        p->catchlight = 2;
        p->fill = p->mouth_fill = t < 1700u ? FACE_COL_CYAN : FACE_COL_IDLE;
        p->panel = t < 1700u ? 0xF0 : 0xCC;
        if (t < 500u) {
            p->arcs = 1;
            p->mouth_kind = 1;
            p->mouth.x = 183;
            p->mouth.y = 296;
            p->mouth.w = 45;
            p->mouth.h = 26;
            p->mouth.r = 13;
        } else {
            p->mouth_kind = 1;
            if (t < 1700u) {
                p->mouth.x = 154;
                p->mouth.y = 290;
                p->mouth.w = 102;
                p->mouth.h = 38;
                p->mouth.r = 19;
            } else {
                content(p);
                p->mouth_fill = FACE_COL_IDLE;
            }
            if (t < 1300u) {
                p->sparkles = 1;
                p->sparkle_shift = (int)((t / 200u) & 1u);
            }
            if (t >= 500u && t < 1700u) {
                uint32_t ht = t - 500u;
                p->heart_on = 1;
                if (ht < 150u) {
                    p->heart_scale = 0.6f + 0.5f * ((float)ht / 150.f);
                    p->heart_alpha = (float)ht / 150.f;
                } else if (ht < 350u) {
                    p->heart_scale = 1.1f - 0.1f * ((float)(ht - 150u) / 200.f);
                    p->heart_alpha = 1.f;
                } else {
                    p->heart_scale = 1.f;
                    p->heart_alpha = 1.f - (float)(ht - 350u) / 850.f;
                }
            }
        }
        return;
    }
    if (g->state == G_DROWSY) {
        if (t < GEMMA_DROWSY_BLINK_MS) {
            float u = (float)t / (float)GEMMA_DROWSY_BLINK_MS;
            float wave = fabsf(sinf(u * 3.14159265f * 2.f));
            int h = (int)lroundf(38.f * (0.35f + 0.65f * wave));
            if (h < 13) {
                h = 13;
            }
            eyes_open(p, h, h, FACE_EYE_CY);
            p->mouth_kind = 1;
            p->mouth.x = 183;
            p->mouth.y = 305;
            p->mouth.w = 45;
            p->mouth.h = 13;
            p->mouth.r = 6;
            p->fill = p->mouth_fill = FACE_COL_DROWSY;
            p->catchlight = h > 20;
            p->panel = 0x73;
            return;
        }
        if (t < GEMMA_DROWSY_BLINK_MS + GEMMA_YAWN_MS) {
            p->drift_x = p->drift_y = 0;
            apply_yawn_face(g, p, t - GEMMA_DROWSY_BLINK_MS);
            return;
        }
        {
            float u = (float)(t - GEMMA_DROWSY_BLINK_MS - GEMMA_YAWN_MS) / (float)GEMMA_DROWSY_BOW_MS;
            int h = (int)lroundf(70.f + (13.f - 70.f) * smooth(u));
            eyes_open(p, h, h, FACE_EYE_CY);
            content(p);
            p->fill = p->mouth_fill = FACE_COL_SLEEP;
            p->panel = FACE_PANEL_SLEEP;
            p->catchlight = 0;
            p->drift_x = p->drift_y = 0;
            p->bob_px = (int)lroundf(3.f * sinf((float)g->now_ms / 400.f));
        }
        return;
    }
    /* Idle, dizzy, and short reactions. */
    {
        int h = 70;
        int drowsy_eyes = g->energy_milli < 25000 || g->mood == 2;
        float breath = 0.8f + 0.1f * sinf((float)g->now_ms / 2000.f);
        if (g->state == G_DIZZY || (g->react == 5 && g->idle_kind == 4)) {
            drowsy_eyes = 1;
        }
        if (g->blink_close_ms > 0 && g->state == G_IDLE && g->react != 5) {
            h = 13;
        } else if (drowsy_eyes && g->react != 1 && g->react != 2 && g->react != 4) {
            h = 38;
        }
        if (g->react == 5 && g->idle_kind == 4) {
            p->drift_x = p->drift_y = 0;
            apply_yawn_face(g, p, g->react_ms);
            return;
        }
        eyes_open(p, h, h, drowsy_eyes && h == 38 ? FACE_EYE_CY : FACE_EYE_CY);
        if (h == 38) {
            p->mouth.x = 183;
            p->mouth.y = 305;
            p->mouth.w = 45;
            p->mouth.h = 13;
            p->mouth.r = 6;
            p->mouth_kind = 1;
            p->fill = p->mouth_fill = FACE_COL_DROWSY;
            p->catchlight = h > 20 ? 1 : 0;
            p->panel = 0x73;
        } else {
            content(p);
            p->fill = p->mouth_fill = FACE_COL_IDLE;
            p->catchlight = h > 13 ? 2 : 0;
            p->panel = (uint8_t)clampi((int)lroundf(255.f * breath), 0xB2, 0xE6);
        }
        if (g->react == 1 || g->react == 2) {
            p->fill = p->mouth_fill = FACE_COL_CYAN;
            p->catchlight = 2;
            eyes_open(p, 70, 70, FACE_EYE_CY);
            p->panel = 0xF0;
            if (g->react == 1 && g->react_ms < 700u) {
                p->arcs = g->react_ms < 500u;
                p->heart_on = 1;
                p->heart_scale = 1.f;
                p->heart_alpha = g->react_ms < 200u ? (float)g->react_ms / 200.f : (g->react_ms > 500u ? 1.f - (float)(g->react_ms - 500u) / 200.f : 1.f);
            }
            if (g->react == 2) {
                p->sparkles = 1;
                p->sparkle_shift = (int)((g->react_ms / 150u) & 1u);
            }
        } else if (g->react == 3) {
            eyes_open(p, 70, 70, FACE_EYE_CY);
            p->fill = p->mouth_fill = FACE_COL_CYAN;
            p->catchlight = 2;
            p->gaze_px = g->react_ms < 600u ? -19 : 0;
        } else if (g->react == 4) {
            eyes_open(p, 70, 70, FACE_EYE_CY);
            p->fill = p->mouth_fill = FACE_COL_CYAN;
            p->catchlight = 2;
        }
        if (g->state == G_DIZZY) {
            p->fill = p->mouth_fill = FACE_COL_FLUTTER;
            p->gaze_px = (int)lroundf(19.f * sinf((float)g->state_ms / 80.f));
            p->catchlight = 2;
        }
    }
}

void gemma_head(const gemma_t *g, float *pan_deg, float *tilt_deg)
{
    float pan = 0.f;
    float tilt = -12.f;
    uint32_t t = g->state_ms;
    switch (g->state) {
    case G_BOOT:
        tilt = lerp(-12.f, -12.f, 1.f);
        pan = 0.f;
        break;
    case G_SLEEP:
    case G_CHARGING:
        pan = 0.f;
        tilt = -12.f;
        break;
    case G_STIR:
        pan = 0.f;
        tilt = lerp(-12.f, -4.f, t < 600u ? (float)t / 600.f : 1.f);
        break;
    case G_FLUTTER:
        tilt = lerp(-4.f, 2.f, t < 600u ? (float)t / 600.f : 1.f);
        pan = 3.f * sinf((float)t / (float)GEMMA_ACT_FLUTTER_MS * 4.f * 3.14159265f);
        break;
    case G_YAWN:
        if (t < 800u) {
            tilt = lerp(2.f, 14.f, (float)t / 800.f);
        } else if (t < GEMMA_YAWN_MS - 300u) {
            tilt = 14.f;
        } else {
            tilt = lerp(14.f, 4.f, (float)(t - (GEMMA_YAWN_MS - 300u)) / 300.f);
        }
        pan = 0.f;
        break;
    case G_LOOK:
        tilt = 4.f;
        if (t < 150u) {
            pan = 0.f;
        } else if (t < 850u) {
            pan = lerp(0.f, -50.f, (float)(t - 150u) / 700.f);
        } else if (t < 1400u) {
            pan = -50.f;
        } else if (t < 2100u) {
            pan = lerp(-50.f, 50.f, (float)(t - 1400u) / 700.f);
        } else if (t < 2650u) {
            pan = 50.f;
        } else if (t < 3350u) {
            pan = lerp(50.f, 0.f, (float)(t - 2650u) / 700.f);
        } else {
            pan = 0.f;
        }
        break;
    case G_FOUND:
        pan = 0.f;
        if (t < 500u) {
            tilt = 4.f;
        } else if (t < 800u) {
            tilt = lerp(4.f, -2.f, (float)(t - 500u) / 300.f);
        } else if (t < 1100u) {
            tilt = lerp(-2.f, 4.f, (float)(t - 800u) / 300.f);
        } else if (t < 1400u) {
            tilt = lerp(4.f, -2.f, (float)(t - 1100u) / 300.f);
        } else if (t < 1700u) {
            tilt = lerp(-2.f, 4.f, (float)(t - 1400u) / 300.f);
        } else if (t < 2300u) {
            tilt = lerp(4.f, 2.f, (float)(t - 1700u) / 600.f);
        } else {
            tilt = 2.f;
        }
        break;
    case G_DROWSY:
        pan = 0.f;
        if (t < GEMMA_DROWSY_BLINK_MS) {
            tilt = 2.f;
        } else if (t < GEMMA_DROWSY_BLINK_MS + 800u) {
            tilt = lerp(2.f, 14.f, (float)(t - GEMMA_DROWSY_BLINK_MS) / 800.f);
        } else if (t < GEMMA_DROWSY_BLINK_MS + GEMMA_YAWN_MS - 300u) {
            tilt = 14.f;
        } else if (t < GEMMA_DROWSY_BLINK_MS + GEMMA_YAWN_MS) {
            tilt = lerp(14.f, 4.f, (float)(t - (GEMMA_DROWSY_BLINK_MS + GEMMA_YAWN_MS - 300u)) / 300.f);
        } else {
            float u = (float)(t - GEMMA_DROWSY_BLINK_MS - GEMMA_YAWN_MS) / (float)GEMMA_DROWSY_BOW_MS;
            tilt = lerp(4.f, -12.f, u);
        }
        break;
    case G_DIZZY:
        pan = 8.f * sinf((float)t / 90.f);
        tilt = 4.f * cosf((float)t / 90.f);
        break;
    case G_IDLE:
    default:
        pan = 0.f;
        tilt = 2.f;
        if (g->react == 2) {
            pan = 6.f * sinf((float)g->react_ms / 80.f);
        } else if (g->react == 3 && g->react_ms >= 600u) {
            tilt = lerp(2.f, 8.f, (float)(g->react_ms - 600u) / 400.f);
        } else if (g->react == 5 && g->idle_kind == 1) {
            pan = 20.f * sinf((float)g->react_ms / (float)g->react_dur * 3.14159265f);
        } else if (g->react == 5 && g->idle_kind == 2) {
            tilt = 2.f + 6.f * sinf((float)g->react_ms / 400.f);
        } else if (g->react == 5 && g->idle_kind == 4) {
            tilt = lerp(2.f, 10.f, g->react_ms < 800u ? (float)g->react_ms / 800.f : 1.f);
        }
        break;
    }
    if (pan < -50.f) {
        pan = -50.f;
    }
    if (pan > 50.f) {
        pan = 50.f;
    }
    if (tilt < -12.f) {
        tilt = -12.f;
    }
    if (tilt > 14.f) {
        tilt = 14.f;
    }
    if (!gemma_servos_attached(g)) {
        pan = 0.f;
        tilt = -12.f;
    }
    *pan_deg = pan;
    *tilt_deg = tilt;
}
