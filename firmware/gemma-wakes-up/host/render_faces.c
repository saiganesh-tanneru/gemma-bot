#include "face.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void write_ppm(const char *path, const uint16_t *fb)
{
    FILE *f = fopen(path, "wb");
    int i;
    if (!f) {
        perror(path);
        exit(1);
    }
    fprintf(f, "P6\n%d %d\n255\n", FACE_W, FACE_H);
    for (i = 0; i < FACE_W * FACE_H; i++) {
        uint16_t p = fb[i];
        unsigned r = (p >> 11) & 31;
        unsigned g = (p >> 5) & 63;
        unsigned b = p & 31;
        unsigned char rgb[3] = {
            (unsigned char)((r << 3) | (r >> 2)),
            (unsigned char)((g << 2) | (g >> 4)),
            (unsigned char)((b << 3) | (b >> 2)),
        };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void one(const char *path, void (*pose)(face_params_t *))
{
    face_params_t p;
    uint16_t *fb = calloc((size_t)FACE_W * FACE_H, sizeof(uint16_t));
    pose(&p);
    face_render(fb, &p);
    write_ppm(path, fb);
    free(fb);
    printf("wrote %s\n", path);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "/tmp/gemma-faces";
    char path[256];
    snprintf(path, sizeof path, "%s/01-sleep.ppm", dir);
    one(path, face_pose_sleep);
    snprintf(path, sizeof path, "%s/02-stir.ppm", dir);
    one(path, face_pose_stir);
    snprintf(path, sizeof path, "%s/03-flutter.ppm", dir);
    one(path, face_pose_flutter);
    snprintf(path, sizeof path, "%s/04-yawn.ppm", dir);
    one(path, face_pose_yawn);
    snprintf(path, sizeof path, "%s/05-look.ppm", dir);
    one(path, face_pose_look);
    snprintf(path, sizeof path, "%s/06-found-you.ppm", dir);
    one(path, face_pose_found);
    snprintf(path, sizeof path, "%s/07-idle.ppm", dir);
    one(path, face_pose_idle);
    snprintf(path, sizeof path, "%s/08-drowsy.ppm", dir);
    one(path, face_pose_drowsy);
    snprintf(path, sizeof path, "%s/09-charging-sleep.ppm", dir);
    one(path, face_pose_charging_sleep);
    snprintf(path, sizeof path, "%s/10-happy-arcs.ppm", dir);
    one(path, face_pose_arcs);
    return 0;
}
