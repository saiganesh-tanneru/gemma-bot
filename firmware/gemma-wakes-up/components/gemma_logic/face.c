#include "face.h"

#include <math.h>
#include <string.h>

void face_clear(face_params_t *p)
{
    memset(p, 0, sizeof(*p));
    p->fill = FACE_COL_SLEEP;
    p->mouth_fill = FACE_COL_SLEEP;
    p->panel = FACE_PANEL_SLEEP;
}

void face_eye(face_rect_t *e, int cx, int cy, int w, int h)
{
    e->w = w;
    e->h = h;
    e->x = cx - w / 2;
    e->y = cy - h / 2;
    e->r = (w < h ? w : h) / 2;
}

uint16_t face_rgb565(uint32_t rgb)
{
    unsigned r = (rgb >> 16) & 255u;
    unsigned g = (rgb >> 8) & 255u;
    unsigned b = rgb & 255u;
    return (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

int face_panel_contains(int x, int y)
{
    int cx;
    int cy;
    int dx;
    int dy;
    if ((unsigned)x >= FACE_W || (unsigned)y >= FACE_H) {
        return 0;
    }
    /* Straight mid-band is x=114..295, y=114..387. Corners are r=114 circles. */
    if (x < 114 && y < 114) {
        cx = 114;
        cy = 114;
    } else if (x > 295 && y < 114) {
        cx = 296;
        cy = 114;
    } else if (x < 114 && y > 387) {
        cx = 114;
        cy = 388;
    } else if (x > 295 && y > 387) {
        cx = 296;
        cy = 388;
    } else {
        return 1;
    }
    dx = x - cx;
    dy = y - cy;
    return dx * dx + dy * dy <= FACE_CORNER_R * FACE_CORNER_R;
}

static void plot(uint16_t *fb, int x, int y, uint32_t rgb)
{
    if (!face_panel_contains(x, y)) {
        return;
    }
    fb[y * FACE_W + x] = face_rgb565(rgb);
}

static int in_round(int lx, int ly, int w, int h, int r)
{
    int cx;
    int cy;
    int dx;
    int dy;
    if (lx < 0 || ly < 0 || lx >= w || ly >= h) {
        return 0;
    }
    if (r <= 0) {
        return 1;
    }
    if (lx >= r && lx < w - r) {
        return 1;
    }
    if (ly >= r && ly < h - r) {
        return 1;
    }
    cx = lx < r ? r : (w - r);
    cy = ly < r ? r : (h - r);
    if (cx < r) {
        cx = r;
    }
    if (cy < r) {
        cy = r;
    }
    dx = lx - cx;
    dy = ly - cy;
    return dx * dx + dy * dy <= r * r;
}

static void fill_stadium(uint16_t *fb, face_rect_t box, int ox, int oy, uint32_t rgb)
{
    int y;
    int x;
    box.x += ox;
    box.y += oy;
    if (box.w <= 0 || box.h <= 0) {
        return;
    }
    for (y = 0; y < box.h; y++) {
        for (x = 0; x < box.w; x++) {
            if (in_round(x, y, box.w, box.h, box.r)) {
                plot(fb, box.x + x, box.y + y, rgb);
            }
        }
    }
}

static void fill_ellipse(uint16_t *fb, int x0, int y0, int w, int h, int ox, int oy, uint32_t rgb)
{
    int cx;
    int cy;
    int rx;
    int ry;
    int y;
    int x;
    long rx2;
    long ry2;
    if (w <= 1 || h <= 1) {
        return;
    }
    x0 += ox;
    y0 += oy;
    cx = x0 + w / 2;
    cy = y0 + h / 2;
    rx = w / 2;
    ry = h / 2;
    rx2 = (long)rx * rx;
    ry2 = (long)ry * ry;
    for (y = y0; y < y0 + h; y++) {
        for (x = x0; x < x0 + w; x++) {
            long dx = x - cx;
            long dy = y - cy;
            if (dx * dx * ry2 + dy * dy * rx2 <= rx2 * ry2) {
                plot(fb, x, y, rgb);
            }
        }
    }
}

static int inside_eye(face_rect_t eye, int x, int y)
{
    return in_round(x - eye.x, y - eye.y, eye.w, eye.h, eye.r);
}

static void draw_catch(uint16_t *fb, face_rect_t eye, int gaze, int ox, int oy, uint32_t rgb, int base_x)
{
    /* 16x19 ellipse, r=8, top-left (99,213) / (253,213) at gaze 0. */
    int x0 = base_x + gaze + ox;
    int y0 = 213 + oy;
    int cx = x0 + 8;
    int cy = y0 + 9;
    int y;
    int x;
    if (eye.h <= 13) {
        return;
    }
    for (y = y0; y < y0 + 19; y++) {
        for (x = x0; x < x0 + 16; x++) {
            int dx = x - cx;
            int dy = y - cy;
            if (dx * dx * 9 * 9 + dy * dy * 8 * 8 <= 8 * 8 * 9 * 9 && inside_eye(eye, x - ox, y - oy)) {
                plot(fb, x, y, rgb);
            }
        }
    }
}

static int z_on(int lx, int ly)
{
    int diag;
    if (lx < 0 || ly < 0 || lx >= 26 || ly >= 32) {
        return 0;
    }
    if (ly < 4 || ly >= 28) {
        return 1;
    }
    /* 4 px stroke from the top-right of the box down to the bottom-left. */
    diag = 22 - (ly - 4) * 18 / 24;
    return lx >= diag - 2 && lx <= diag + 2;
}

static void draw_z(uint16_t *fb, int x0, int y0, float alpha, int bob)
{
    uint32_t col;
    int y;
    int x;
    if (alpha <= 0.f) {
        return;
    }
    col = FACE_COL_SLEEP;
    if (alpha < 0.999f) {
        col = ((unsigned)(0x60 * alpha) << 8) | (unsigned)(0x66 * alpha);
    }
    y0 += bob;
    for (y = 0; y < 32; y++) {
        for (x = 0; x < 26; x++) {
            if (z_on(x, y)) {
                plot(fb, x0 + x, y0 + y, col);
            }
        }
    }
}

static int heart_local(int lx, int ly)
{
    /* 35x32 pixel heart. Two lobes over a taper. */
    int dx;
    int dy;
    if (lx < 0 || ly < 0 || lx >= 35 || ly >= 32) {
        return 0;
    }
    if (ly < 16) {
        int lobe = lx < 18 ? 9 : 26;
        dx = lx - lobe;
        dy = ly - 8;
        return dx * dx + dy * dy <= 8 * 8;
    }
    {
        int mid = 17;
        int half = (32 - ly) * 17 / 16;
        return lx >= mid - half && lx <= mid + half;
    }
}

static void draw_heart(uint16_t *fb, float scale, float alpha)
{
    int cx = 300 + 17;
    int cy = 44 + 16;
    int reach;
    int y;
    int x;
    uint32_t col;
    if (alpha <= 0.f || scale <= 0.f) {
        return;
    }
    col = FACE_COL_CYAN;
    if (alpha < 0.999f) {
        col = ((unsigned)(0xF0 * alpha) << 8) | (unsigned)(0xFF * alpha);
    }
    reach = (int)(20 * scale) + 2;
    for (y = cy - reach; y <= cy + reach; y++) {
        for (x = cx - reach; x <= cx + reach; x++) {
            int lx = (int)lroundf((x - cx) / scale + 17.f);
            int ly = (int)lroundf((y - cy) / scale + 16.f);
            if (heart_local(lx, ly)) {
                plot(fb, x, y, col);
            }
        }
    }
    /* 8x8 white glint on the left lobe. */
    if (alpha > 0.4f) {
        int gx = cx + (int)lroundf((8 - 17) * scale);
        int gy = cy + (int)lroundf((4 - 16) * scale);
        for (y = 0; y < 8; y++) {
            for (x = 0; x < 8; x++) {
                plot(fb, gx + x, gy + y, FACE_COL_WHITE);
            }
        }
    }
}

static void draw_arcs(uint16_t *fb)
{
    /* 4 px crescents in 58x26 boxes at (99,168) and (253,168). */
    static const int xs[2] = {99, 253};
    int i;
    for (i = 0; i < 2; i++) {
        int y;
        int x;
        int cx = xs[i] + 29;
        int cy = 168 + 26;
        for (y = 168; y < 168 + 26; y++) {
            for (x = xs[i]; x < xs[i] + 58; x++) {
                int dx = x - cx;
                int dy = y - cy;
                int outer = dx * dx * 13 * 13 + dy * dy * 29 * 29;
                int inner_dx = dx;
                int inner_dy = dy + 4;
                int inner = inner_dx * inner_dx * 9 * 9 + inner_dy * inner_dy * 25 * 25;
                if (outer <= 29 * 29 * 13 * 13 && inner > 25 * 25 * 9 * 9 && dy <= 0) {
                    plot(fb, x, y, FACE_COL_CYAN);
                }
            }
        }
    }
}

static void draw_sparkles(uint16_t *fb, int shift)
{
    static const int pts[5][2] = {{78, 190}, {168, 186}, {214, 192}, {300, 186}, {340, 194}};
    int i;
    for (i = 0; i < 5; i++) {
        int y;
        int x;
        int x0 = pts[i][0] + ((i & 1) ? shift : -shift);
        int y0 = pts[i][1] + ((i & 1) ? -shift : shift);
        for (y = 0; y < 6; y++) {
            for (x = 0; x < 6; x++) {
                plot(fb, x0 + x, y0 + y, FACE_COL_WHITE);
            }
        }
    }
}

static void draw_bolt(uint16_t *fb, int shift)
{
    /* 19x26 at (36, 428), sleep cyan, ±2 px pulse. */
    int x0 = 36 + shift;
    int y0 = 428;
    int y;
    int x;
    for (y = 0; y < 26; y++) {
        int half;
        int mid;
        if (y < 12) {
            mid = 11 - y / 3;
            half = 3;
        } else {
            mid = 8 + (y - 12) / 4;
            half = 2;
        }
        for (x = mid - half; x <= mid + half; x++) {
            if (x >= 0 && x < 19) {
                plot(fb, x0 + x, y0 + y, FACE_COL_SLEEP);
            }
        }
    }
}

void face_render(uint16_t *fb, const face_params_t *p)
{
    face_rect_t el;
    face_rect_t er;
    uint32_t fill;
    int ox = p->drift_x;
    int oy = p->bob_px + p->drift_y;
    memset(fb, 0, (size_t)FACE_W * FACE_H * sizeof(uint16_t));
    fill = p->fill;
    el = p->eye_l;
    er = p->eye_r;
    if (p->show_l) {
        fill_stadium(fb, el, ox, oy, fill);
    }
    if (p->show_r) {
        fill_stadium(fb, er, ox, oy, fill);
    }
    if (p->catchlight && p->show_l) {
        uint32_t c = p->catchlight == 2 ? FACE_COL_WHITE : FACE_COL_WHITE_SOFT;
        draw_catch(fb, el, p->gaze_px, ox, oy, c, 99);
    }
    if (p->catchlight && p->show_r) {
        uint32_t c = p->catchlight == 2 ? FACE_COL_WHITE : FACE_COL_WHITE_SOFT;
        draw_catch(fb, er, p->gaze_px, ox, oy, c, 253);
    }
    if (p->mouth_kind == 1) {
        fill_stadium(fb, p->mouth, ox, oy, p->mouth_fill ? p->mouth_fill : fill);
    } else if (p->mouth_kind == 2 && p->mouth.w > 0 && p->mouth.h > 0) {
        fill_ellipse(fb, p->mouth.x, p->mouth.y, p->mouth.w, p->mouth.h, ox, oy, p->mouth_fill ? p->mouth_fill : fill);
        if (p->tongue) {
            fill_ellipse(fb, 189, 307, 32, 19, ox, oy, FACE_COL_TONGUE);
        }
    }
    if (p->z_on) {
        draw_z(fb, p->z_x, p->z_y, p->z_alpha, p->bob_px);
    }
    if (p->arcs) {
        draw_arcs(fb);
    }
    if (p->sparkles) {
        draw_sparkles(fb, p->sparkle_shift);
    }
    if (p->heart_on) {
        draw_heart(fb, p->heart_scale, p->heart_alpha);
    }
    if (p->bolt) {
        draw_bolt(fb, p->bolt_shift);
    }
}

static void content_mouth(face_rect_t *m)
{
    m->x = 180;
    m->y = 303;
    m->w = 51;
    m->h = 16;
    m->r = 8;
}

void face_pose_sleep(face_params_t *p)
{
    face_clear(p);
    face_eye(&p->eye_l, FACE_EYE_CX_L, FACE_EYE_CY, FACE_EYE_W, 13);
    face_eye(&p->eye_r, FACE_EYE_CX_R, FACE_EYE_CY, FACE_EYE_W, 13);
    p->show_l = p->show_r = 1;
    p->mouth_kind = 1;
    content_mouth(&p->mouth);
    p->fill = p->mouth_fill = FACE_COL_SLEEP;
    p->z_on = 1;
    p->z_x = 248;
    p->z_y = 52;
    p->z_alpha = 1.f;
    p->panel = FACE_PANEL_SLEEP;
    p->catchlight = 0;
}

void face_pose_stir(face_params_t *p)
{
    face_pose_sleep(p);
    face_eye(&p->eye_l, FACE_EYE_CX_L, FACE_EYE_CY, FACE_EYE_W, 19);
    face_eye(&p->eye_r, FACE_EYE_CX_R, FACE_EYE_CY, FACE_EYE_W, 13);
    p->fill = p->mouth_fill = FACE_COL_STIR;
    p->catchlight = 1;
    p->z_alpha = 0.f;
    p->z_on = 0;
    p->panel = 0x8C;
}

void face_pose_flutter(face_params_t *p)
{
    face_pose_sleep(p);
    face_eye(&p->eye_l, FACE_EYE_CX_L, FACE_EYE_CY, FACE_EYE_W, 48);
    face_eye(&p->eye_r, FACE_EYE_CX_R, FACE_EYE_CY, FACE_EYE_W, 48);
    p->fill = p->mouth_fill = FACE_COL_FLUTTER;
    p->catchlight = 1;
    p->z_on = 0;
    p->panel = 0xB2;
}

void face_pose_yawn(face_params_t *p)
{
    face_clear(p);
    face_eye(&p->eye_l, FACE_EYE_CX_L, 219, 90, 13);
    face_eye(&p->eye_r, FACE_EYE_CX_R, 219, FACE_EYE_W, 26);
    p->show_l = p->show_r = 1;
    p->mouth_kind = 2;
    p->mouth.x = 148;
    p->mouth.y = 239;
    p->mouth.w = 115;
    p->mouth.h = 90;
    p->mouth.r = 0;
    p->tongue = 1;
    p->fill = p->mouth_fill = FACE_COL_YAWN;
    p->catchlight = 0;
    p->panel = 0xD9;
}

void face_pose_look(face_params_t *p)
{
    face_clear(p);
    face_eye(&p->eye_l, FACE_EYE_CX_L, FACE_EYE_CY, FACE_EYE_W, 70);
    face_eye(&p->eye_r, FACE_EYE_CX_R, FACE_EYE_CY, FACE_EYE_W, 70);
    p->show_l = p->show_r = 1;
    p->mouth_kind = 1;
    p->mouth.x = 183;
    p->mouth.y = 296;
    p->mouth.w = 45;
    p->mouth.h = 26;
    p->mouth.r = 13;
    p->fill = p->mouth_fill = FACE_COL_CYAN;
    p->catchlight = 2;
    p->gaze_px = -19;
    p->panel = 0xF0;
}

void face_pose_found(face_params_t *p)
{
    face_pose_look(p);
    p->gaze_px = 0;
    p->mouth.x = 154;
    p->mouth.y = 290;
    p->mouth.w = 102;
    p->mouth.h = 38;
    p->mouth.r = 19;
    p->heart_on = 1;
    p->heart_scale = 1.f;
    p->heart_alpha = 1.f;
    p->sparkles = 1;
    p->panel = 0xF0;
}

void face_pose_idle(face_params_t *p)
{
    face_pose_look(p);
    p->gaze_px = 0;
    content_mouth(&p->mouth);
    p->fill = p->mouth_fill = FACE_COL_IDLE;
    p->panel = 0xCC;
}

void face_pose_drowsy(face_params_t *p)
{
    face_clear(p);
    face_eye(&p->eye_l, FACE_EYE_CX_L, FACE_EYE_CY, FACE_EYE_W, 38);
    face_eye(&p->eye_r, FACE_EYE_CX_R, FACE_EYE_CY, FACE_EYE_W, 38);
    p->show_l = p->show_r = 1;
    p->mouth_kind = 1;
    p->mouth.x = 183;
    p->mouth.y = 305;
    p->mouth.w = 45;
    p->mouth.h = 13;
    p->mouth.r = 6;
    p->fill = p->mouth_fill = FACE_COL_DROWSY;
    p->catchlight = 1;
    p->panel = 0x73;
}

void face_pose_charging_sleep(face_params_t *p)
{
    face_pose_sleep(p);
    p->bolt = 1;
}

void face_pose_arcs(face_params_t *p)
{
    face_pose_look(p);
    p->gaze_px = 0;
    p->arcs = 1;
}
