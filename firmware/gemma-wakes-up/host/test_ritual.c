#include "face.h"
#include "gemma_charge.h"
#include "gemma_ritual.h"
#include "stir_chirp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fails;

static void expect(int cond, const char *msg)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", msg);
        g_fails++;
    }
}

static void run_until(gemma_t *g, gemma_state_t want, uint32_t cap_ms)
{
    uint32_t n = 0;
    while (g->state != want && n < cap_ms) {
        gemma_step(g, 10);
        n += 10;
    }
}

static void collect_wake(gemma_t *g, char order[][48], int *norder, uint32_t *ritual_ms, int *yawn_at_start)
{
    int seen_stir = 0;
    uint32_t stir_at = 0;
    *norder = 0;
    *yawn_at_start = g->yawn_cues;
    while (g->state != G_IDLE && g->state != G_CHARGING) {
        int i;
        gemma_step(g, 10);
        if (!seen_stir && g->state == G_STIR) {
            seen_stir = 1;
            stir_at = g->now_ms;
        }
        for (i = 0; i < g->ntags && *norder < 12; i++) {
            snprintf(order[*norder], 48, "%s", g->tags[i]);
            (*norder)++;
        }
        if (g->now_ms > 60000) {
            break;
        }
    }
    *ritual_ms = seen_stir ? g->now_ms - stir_at : 0;
}

static void test_cold_wake(void)
{
    gemma_t g;
    char order[12][48];
    int n = 0;
    uint32_t ritual = 0;
    int yawn0 = 0;
    int i;
    int saw_sleepy = 0, saw_blink = 0, saw_yawn = 0, saw_nod = 0, saw_content = 0;
    gemma_init(&g, 0, 0xC0FFEEu);
    expect(g.state == G_BOOT, "cold boot starts on the sleep face");
    collect_wake(&g, order, &n, &ritual, &yawn0);
    expect(g.state == G_IDLE, "cold wake ends idle");
    expect(ritual == GEMMA_RITUAL_MS, "ritual is 12280 ms");
    expect(ritual + 1000 >= 11900 && ritual <= 13900, "ritual inside 12.9 s ± 1 s");
    expect(g.bond == 1, "bond +1 for the cold wake");
    expect(g.energy_milli == 100000, "energy refilled");
    expect(g.boredom == 0, "boredom reset");
    expect(g.yawn_cues == yawn0 + 1, "one yawn cue");
    expect(g.chirp_cues == 1, "one stir chirp");
    expect(g.speech_events == 0, "no speech");
    for (i = 0; i < n; i++) {
        if (!saw_sleepy && strcmp(order[i], "[BOT: mood=sleepy]") == 0) saw_sleepy = 1;
        else if (saw_sleepy && !saw_blink && strcmp(order[i], "[BOT: mood=sleepy, gesture=blink_slow]") == 0) saw_blink = 1;
        else if (saw_blink && !saw_yawn && strcmp(order[i], "[BOT: mood=sleepy, gesture=yawn]") == 0) saw_yawn = 1;
        else if (saw_yawn && !saw_nod && strcmp(order[i], "[BOT: mood=happy, gesture=nod]") == 0) saw_nod = 1;
        else if (saw_nod && !saw_content && strcmp(order[i], "[BOT: mood=content]") == 0) saw_content = 1;
    }
    expect(saw_sleepy && saw_blink && saw_yawn && saw_nod && saw_content, "act tags in order");
    printf("cold ritual_ms=%u tags=%d bond=%d yawn=%d chirp=%d speech=%d\n",
           ritual, n, g.bond, g.yawn_cues, g.chirp_cues, g.speech_events);
}

static void test_pat_ignored_during_yawn(void)
{
    gemma_t g;
    int yawns;
    gemma_init(&g, 0, 1);
    run_until(&g, G_YAWN, 20000);
    expect(g.state == G_YAWN, "reached yawn");
    yawns = g.yawn_cues;
    gemma_trigger(&g, GEMMA_TRIG_PAT);
    gemma_trigger(&g, GEMMA_TRIG_WAKE);
    gemma_trigger(&g, GEMMA_TRIG_ALARM);
    expect(g.state == G_YAWN, "mid-yawn trigger ignored");
    expect(g.ignored == 3, "three ignored triggers");
    run_until(&g, G_IDLE, 20000);
    expect(g.state == G_IDLE, "ritual finishes after the ignored pat");
    expect(g.yawn_cues == yawns, "yawn not restarted");
    expect(g.bond == 1, "bond still exactly 1");
}

static void test_pat_from_sleep_is_fast(void)
{
    gemma_t g;
    gemma_init(&g, 1, 2);
    run_until(&g, G_CHARGING, 5000);
    expect(g.state == G_CHARGING, "charging boot stays asleep");
    expect(g.bond == 0 && g.yawn_cues == 0 && g.chirp_cues == 0, "no wake while docked at boot");
    gemma_trigger(&g, GEMMA_TRIG_PAT);
    expect(g.state == G_STIR, "pat reaches stir immediately");
    expect(g.chirp_cues == 1, "chirp on the pat");
}

static void test_plug_never_wakes(void)
{
    gemma_t g;
    int yawns;
    int chirps;
    gemma_init(&g, 0, 3);
    run_until(&g, G_IDLE, 30000);
    yawns = g.yawn_cues;
    chirps = g.chirp_cues;
    gemma_set_charging(&g, 1);
    expect(g.state == G_CHARGING, "plug from idle goes to charging-sleep");
    expect(g.yawn_cues == yawns && g.chirp_cues == chirps, "plug adds no sound");
    expect(g.speech_events == 0, "plug does not speak");
    gemma_trigger(&g, GEMMA_TRIG_CLAP);
    expect(g.state == G_CHARGING, "clap does not wake sleep");
    gemma_set_charging(&g, 0);
    expect(g.state == G_STIR, "unplug from charging-sleep starts stir");
}

static void test_wake_word_and_alarm(void)
{
    gemma_t g;
    gemma_init(&g, 1, 4);
    run_until(&g, G_CHARGING, 5000);
    gemma_trigger(&g, GEMMA_TRIG_WAKE);
    expect(g.state == G_STIR, "wake word stub starts the ritual");
    run_until(&g, G_CHARGING, 30000);
    /* finish wake then force charging by latching during the ritual? 
     * After a full wake with charging still 1, exit is charging-sleep. */
    expect(g.state == G_CHARGING, "still charging, so the wake settles back to sleep");
    gemma_trigger(&g, GEMMA_TRIG_ALARM);
    expect(g.state == G_STIR, "alarm starts the ritual");
}

static void test_servos_detach(void)
{
    gemma_t g;
    gemma_init(&g, 1, 5);
    run_until(&g, G_CHARGING, 5000);
    expect(gemma_servos_attached(&g), "servos still on as she settles to sleep");
    gemma_step(&g, 20000);
    expect(!gemma_servos_attached(&g), "detached 20 s after sleep");
    gemma_step(&g, 10000);
    expect(!gemma_servos_attached(&g), "still detached 30 s after sleep");
    expect(g.speech_events == 0, "silence");
}

static void test_three_wakes_bond(void)
{
    gemma_t g;
    int i;
    gemma_init(&g, 0, 6);
    for (i = 0; i < 3; i++) {
        if (i > 0) {
            gemma_trigger(&g, GEMMA_TRIG_SLEEP_CMD);
            run_until(&g, G_SLEEP, 20000);
            expect(g.state == G_SLEEP, "drowsy path reaches sleep");
            if (i == 1) {
                gemma_trigger(&g, GEMMA_TRIG_PAT);
            } else {
                gemma_trigger(&g, GEMMA_TRIG_ALARM);
            }
        }
        run_until(&g, G_IDLE, 30000);
        expect(g.bond == i + 1, "bond grows by exactly 1 per wake");
        expect(g.speech_events == 0, "still wordless");
    }
    printf("three_wakes bond=%d yawn_cues=%d speech=%d\n", g.bond, g.yawn_cues, g.speech_events);
}

static void test_drowsy_day(void)
{
    gemma_t g;
    int yawns;
    gemma_init(&g, 0, 7);
    run_until(&g, G_IDLE, 30000);
    yawns = g.yawn_cues;
    gemma_trigger(&g, GEMMA_TRIG_SLEEP_CMD);
    expect(g.state == G_DROWSY, "sleep command starts drowsy");
    run_until(&g, G_SLEEP, 20000);
    expect(g.state == G_SLEEP, "day cycle ends asleep");
    expect(g.yawn_cues == yawns + 1, "solo yawn uses the same cue");
    expect(g.speech_events == 0, "drowsy does not speak");
    gemma_step(&g, 20000);
    expect(!gemma_servos_attached(&g), "no servo hold 20 s later");
    printf("drowsy_ms=%u\n", (unsigned)GEMMA_DROWSY_MS);
}

static void test_plug_during_ritual_does_not_restart(void)
{
    gemma_t g;
    int chirps;
    gemma_init(&g, 0, 8);
    run_until(&g, G_YAWN, 20000);
    chirps = g.chirp_cues;
    gemma_set_charging(&g, 1);
    expect(g.state == G_YAWN, "plug during the ritual does not restart it");
    run_until(&g, G_CHARGING, 20000);
    expect(g.state == G_CHARGING, "after the wake she sleeps because she is docked");
    expect(g.chirp_cues == chirps, "plug added no chirp");
    expect(g.bond == 1, "the wake still counted");
}

static void test_look_leads(void)
{
    gemma_t g;
    face_params_t face;
    float pan = 0, tilt = 0;
    float prev = 0;
    float peak = 0;
    gemma_init(&g, 0, 9);
    run_until(&g, G_LOOK, 20000);
    gemma_step(&g, 100);
    gemma_head(&g, &pan, &tilt);
    gemma_face(&g, &face);
    expect(pan > -1.f && pan < 1.f, "head has not moved at 100 ms of look");
    expect(face.gaze_px == -19, "eyes already look left");
    while (g.state == G_LOOK) {
        float d;
        gemma_step(&g, 10);
        gemma_head(&g, &pan, &tilt);
        d = pan - prev;
        if (d < 0) d = -d;
        if (d / 0.01f > peak) peak = d / 0.01f;
        prev = pan;
    }
    printf("look_peak_deg_per_s=%.1f\n", peak);
    expect(peak > 50.f, "the pan actually travels");
}

static void test_stir_table(void)
{
    gemma_t g;
    face_params_t face;
    gemma_init(&g, 0, 10);
    run_until(&g, G_STIR, 5000);
    while (g.state == G_STIR && g.state_ms < 500) {
        gemma_step(&g, 10);
    }
    gemma_face(&g, &face);
    expect(face.eye_l.h == 19 && face.eye_l.y == 230 && face.eye_l.x == 87, "stir left eye table");
    expect(face.eye_r.h == 13 && face.eye_r.y == 233 && face.eye_r.x == 241, "stir right eye still shut");
    expect(face.fill == FACE_COL_STIR, "stir fill");
    expect(face.panel == 0x8C, "stir panel");
}

static void test_flutter_desync(void)
{
    gemma_t g;
    face_params_t face;
    gemma_init(&g, 0, 11);
    run_until(&g, G_FLUTTER, 20000);
    while (g.state == G_FLUTTER && g.state_ms < 120) {
        gemma_step(&g, 10);
    }
    gemma_face(&g, &face);
    expect(face.eye_l.h > face.eye_r.h, "right eye lags the flutter");
}

static void test_charge_debounce(void)
{
    gemma_charge_db_t d;
    gemma_charge_db_init(&d, 0);
    expect(gemma_charge_db_apply(&d, 1, 90) == 0, "90 ms is not enough");
    expect(gemma_charge_db_apply(&d, 1, 10) == 1, "100 ms accepts");
    gemma_charge_db_init(&d, 0);
    gemma_charge_db_apply(&d, 1, 50);
    expect(gemma_charge_db_apply(&d, 0, 50) == 0, "a bounce resets the timer");
}

static void test_chirp(void)
{
    int16_t pcm[STIR_CHIRP_FRAMES];
    int n = stir_chirp_render(pcm, STIR_CHIRP_FRAMES);
    int peak = stir_chirp_peak(pcm, n);
    expect(n == STIR_CHIRP_FRAMES, "chirp is two 110 ms tones");
    expect(peak > 5000 && peak < 8000, "chirp peak is about -14 dB");
}

static void test_pixels(void)
{
    face_params_t pose;
    uint16_t *fb = calloc((size_t)FACE_W * FACE_H, sizeof(uint16_t));
    uint16_t sleep = face_rgb565(FACE_COL_SLEEP);
    uint16_t yawn = face_rgb565(FACE_COL_YAWN);
    uint16_t cyan = face_rgb565(FACE_COL_CYAN);
    expect(fb != NULL, "fb");
    face_pose_sleep(&pose);
    expect(pose.eye_l.x == 87 && pose.eye_l.y == 233 && pose.eye_l.w == 83 && pose.eye_l.h == 13, "sleep eye box");
    expect(pose.eye_r.x == 241 && pose.z_x == 248 && pose.z_y == 52, "sleep z start");
    expect(pose.panel <= 0x66 && pose.fill == FACE_COL_SLEEP, "sleep dim");
    expect(pose.catchlight == 0, "no catchlight asleep");
    face_render(fb, &pose);
    expect(fb[0] == 0, "corner pixel is outside the rounded rect");
    expect(fb[239 * FACE_W + 128] == sleep, "sleep eye centre");
    face_pose_yawn(&pose);
    expect(pose.mouth.x == 148 && pose.mouth.y == 239 && pose.mouth.w == 115 && pose.mouth.h == 90, "yawn mouth box");
    expect(pose.eye_l.x == 83 && pose.eye_l.y == 213 && pose.eye_l.w == 90, "yawn left eye");
    expect(pose.eye_r.y == 206 && pose.eye_r.h == 26, "yawn right slit");
    face_render(fb, &pose);
    expect(fb[284 * FACE_W + 205] == yawn, "yawn mouth centre");
    face_pose_found(&pose);
    expect(pose.heart_on && pose.mouth.w == 102 && pose.eye_l.h == 70, "found-you table");
    face_render(fb, &pose);
    expect(fb[60 * FACE_W + 317] == cyan || fb[58 * FACE_W + 310] == cyan, "heart is drawn");
    face_pose_look(&pose);
    expect(pose.gaze_px == -19 && pose.eye_l.y == 204 && pose.fill == FACE_COL_CYAN, "look table");
    face_pose_idle(&pose);
    expect(pose.fill == FACE_COL_IDLE && pose.mouth.w == 51 && pose.mouth.y == 303, "idle mouth");
    face_pose_charging_sleep(&pose);
    expect(pose.bolt == 1 && pose.panel <= 0x66, "charging bolt on a dim sleep face");
    face_pose_drowsy(&pose);
    expect(pose.eye_l.h == 38 && pose.eye_l.y == 220 && pose.fill == FACE_COL_DROWSY, "drowsy table");
    face_pose_flutter(&pose);
    expect(pose.eye_l.h == 48 && pose.eye_l.y == 215 && pose.eye_l.r == 24, "flutter 70% beat");
    free(fb);
}

static void test_dizzy_and_idle_repeat(void)
{
    gemma_t g;
    int kind1;
    int kind2;
    gemma_init(&g, 0, 12);
    run_until(&g, G_IDLE, 30000);
    gemma_trigger(&g, GEMMA_TRIG_PAT);
    gemma_step(&g, 50);
    gemma_trigger(&g, GEMMA_TRIG_PAT);
    gemma_step(&g, 50);
    gemma_trigger(&g, GEMMA_TRIG_PAT);
    gemma_step(&g, 50);
    gemma_trigger(&g, GEMMA_TRIG_PAT);
    expect(g.state == G_DIZZY, "four pats in 3 s is the dizzy gag");
    run_until(&g, G_IDLE, 5000);
    kind1 = 0;
    while (g.state == G_IDLE && g.react != 5 && g.now_ms < 120000) {
        gemma_step(&g, 50);
    }
    kind1 = g.idle_kind;
    expect(g.react == 5, "an idle gesture fires");
    while (g.react == 5 && g.now_ms < 180000) {
        gemma_step(&g, 50);
    }
    while (g.state == G_IDLE && g.react != 5 && g.now_ms < 180000) {
        gemma_step(&g, 50);
    }
    kind2 = g.idle_kind;
    expect(kind1 != 0 && kind2 != kind1, "idle picker does not repeat");
}

int main(void)
{
    expect(GEMMA_RITUAL_MS == 12280u, "arithmetic");
    expect(GEMMA_YAWN_MS == 1980u, "yawn stretched to the file");
    expect(GEMMA_RITUAL_MS >= 11900u && GEMMA_RITUAL_MS <= 13900u, "window");
    test_charge_debounce();
    test_chirp();
    test_pixels();
    test_cold_wake();
    test_pat_ignored_during_yawn();
    test_pat_from_sleep_is_fast();
    test_plug_never_wakes();
    test_wake_word_and_alarm();
    test_servos_detach();
    test_three_wakes_bond();
    test_drowsy_day();
    test_plug_during_ritual_does_not_restart();
    test_look_leads();
    test_stir_table();
    test_flutter_desync();
    test_dizzy_and_idle_repeat();
    if (g_fails) {
        fprintf(stderr, "%d failed\n", g_fails);
        return 1;
    }
    printf("all ritual checks passed\n");
    return 0;
}
