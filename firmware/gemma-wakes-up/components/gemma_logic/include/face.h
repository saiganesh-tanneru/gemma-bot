#pragma once

#include <stdint.h>

/* Designer's 410x502 table. S = 410/128 = 3.203125.
 * Face box 410x205 at (0, 149). Eye centres (128, 239) and (282, 239).
 * Every drawn pixel is clipped to the r=114 rounded panel. */

#define FACE_W 410
#define FACE_H 502
#define FACE_CORNER_R 114

#define FACE_EYE_CX_L 128
#define FACE_EYE_CX_R 282
#define FACE_EYE_CY 239
#define FACE_EYE_W 83

#define FACE_COL_CYAN 0x00F0FFu
#define FACE_COL_YAWN 0x00D9E6u
#define FACE_COL_IDLE 0x00C0CCu
#define FACE_COL_FLUTTER 0x00A8B2u
#define FACE_COL_STIR 0x00848Cu
#define FACE_COL_DROWSY 0x006C73u
#define FACE_COL_SLEEP 0x006066u
#define FACE_COL_TONGUE 0x00343Au
#define FACE_COL_WHITE 0xFFFFFFu
#define FACE_COL_WHITE_SOFT 0xC8F6FFu

/* CO5300 brightness command 0x51. Sleep must stay <= 0x66 (40%). */
#define FACE_PANEL_SLEEP 0x66u

typedef struct {
    int x, y, w, h, r;
} face_rect_t;

typedef struct {
    face_rect_t eye_l;
    face_rect_t eye_r;
    int show_l;
    int show_r;
    /* 0 none, 1 soft #C8F6FF, 2 white. Drawn only inside the eye. */
    int catchlight;
    int gaze_px;
    /* 0 hidden, 1 stadium, 2 ellipse (yawn). */
    int mouth_kind;
    face_rect_t mouth;
    int tongue;
    uint32_t fill;
    uint32_t mouth_fill;
    int bob_px;
    int drift_x;
    int drift_y;
    int z_on;
    int z_x, z_y;
    float z_alpha;
    int heart_on;
    float heart_scale;
    float heart_alpha;
    int sparkles;
    int sparkle_shift;
    int arcs;
    int bolt;
    int bolt_shift;
    uint8_t panel;
} face_params_t;

void face_clear(face_params_t *p);
void face_eye(face_rect_t *e, int cx, int cy, int w, int h);
uint16_t face_rgb565(uint32_t rgb);
void face_render(uint16_t *fb, const face_params_t *p);

/* Characteristic table poses. Motion offsets are zero so pixels match the table. */
void face_pose_sleep(face_params_t *p);
void face_pose_stir(face_params_t *p);
void face_pose_flutter(face_params_t *p);
void face_pose_yawn(face_params_t *p);
void face_pose_look(face_params_t *p);
void face_pose_found(face_params_t *p);
void face_pose_idle(face_params_t *p);
void face_pose_drowsy(face_params_t *p);
void face_pose_charging_sleep(face_params_t *p);
void face_pose_arcs(face_params_t *p);

int face_panel_contains(int x, int y);
