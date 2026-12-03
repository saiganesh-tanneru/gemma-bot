#include "board_pins.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "face.h"
#include "gemma_charge.h"
#include "gemma_ritual.h"

void display_init(void);
void display_draw(const face_params_t *face);
void audio_init(void);
void audio_bind_codec(i2c_master_dev_handle_t codec);
void audio_play_chirp(int twice);
void audio_play_yawn(void);
void audio_stop_yawn(void);
void audio_pump(void);
void servo_init(void);
void servo_apply(int attached, float pan_deg, float tilt_deg);
void board_io_init(void);
i2c_master_dev_handle_t board_codec_device(void);
int board_charge_sample(int *vbus_in, int *charging);
int board_pat_edge(void);
int board_alarm_edge(void);

static const char *TAG = "gemma";
static gemma_t s_gemma;
static gemma_charge_db_t s_charge;
static int s_override = -1; /* -1 auto, 0 forced off, 1 forced on */
static char s_line[64];
static int s_llen;
static uint32_t s_charge_wait;

/* STUB: "Hey Gemma" is not a WakeNet word we can ship this pass.
 * `wake` on the USB serial console is the on-device trigger. Nothing is streamed.
 * Alarm: PCF85063 INT (GPIO39) plus the `alarm` serial hook. */

static void apply_cues(uint32_t cues)
{
    if (cues & GEMMA_CUE_YAWN) {
        audio_play_yawn();
    } else if (cues & GEMMA_CUE_DOUBLE) {
        audio_play_chirp(1);
    } else if (cues & GEMMA_CUE_CHIRP) {
        audio_play_chirp(0);
    }
}

static void print_status(void)
{
    float pan = 0.f;
    float tilt = 0.f;
    int i;
    gemma_head(&s_gemma, &pan, &tilt);
    printf("state %s charge %d override %d attached %d pan %.1f tilt %.1f\n",
           gemma_state_name(s_gemma.state), s_gemma.charging, s_override,
           gemma_servos_attached(&s_gemma), pan, tilt);
    printf("energy %d boredom %d bond %d wakes %d ignored %d\n",
           s_gemma.energy_milli / 1000, s_gemma.boredom, s_gemma.bond,
           s_gemma.wakes_started, s_gemma.ignored);
    for (i = 0; i < s_gemma.ntags; i++) {
        printf("TAG %s\n", s_gemma.tags[i]);
    }
}

static void handle_line(char *line)
{
    while (*line == ' ') {
        line++;
    }
    if (strcmp(line, "pat") == 0) {
        gemma_trigger(&s_gemma, GEMMA_TRIG_PAT);
    } else if (strcmp(line, "wake") == 0) {
        gemma_trigger(&s_gemma, GEMMA_TRIG_WAKE);
    } else if (strcmp(line, "alarm") == 0) {
        gemma_trigger(&s_gemma, GEMMA_TRIG_ALARM);
    } else if (strcmp(line, "sleep") == 0) {
        gemma_trigger(&s_gemma, GEMMA_TRIG_SLEEP_CMD);
    } else if (strcmp(line, "clap") == 0) {
        gemma_trigger(&s_gemma, GEMMA_TRIG_CLAP);
    } else if (strcmp(line, "body") == 0) {
#if GEMMA_BODY_TOUCH_ENABLE
        gemma_trigger(&s_gemma, GEMMA_TRIG_PAT);
#else
        printf("body touch is off (GPIO43). use pat for the screen.\n");
#endif
    } else if (strcmp(line, "charge 0") == 0) {
        s_override = 0;
        gemma_set_charging(&s_gemma, 0);
        printf("charge override 0 (hook, debounce bypassed)\n");
    } else if (strcmp(line, "charge 1") == 0) {
        s_override = 1;
        gemma_set_charging(&s_gemma, 1);
        printf("charge override 1 (hook, debounce bypassed)\n");
    } else if (strcmp(line, "charge auto") == 0) {
        s_override = -1;
        gemma_charge_db_init(&s_charge, s_gemma.charging);
        printf("charge override cleared; polling AXP2101\n");
    } else if (strcmp(line, "status") == 0) {
        print_status();
    } else if (strcmp(line, "help") == 0) {
        printf("pat | wake | alarm | sleep | clap | body | charge 0|1|auto | status\n");
    } else if (line[0]) {
        printf("unknown. type help\n");
    }
}

static void poll_serial(void)
{
    unsigned char buf[16];
    int n = (int)read(STDIN_FILENO, buf, sizeof(buf));
    int i;
    if (n <= 0) {
        return;
    }
    for (i = 0; i < n; i++) {
        char c = (char)buf[i];
        if (c == '\r' || c == '\n') {
            s_line[s_llen] = 0;
            handle_line(s_line);
            s_llen = 0;
        } else if (s_llen < (int)sizeof(s_line) - 1) {
            s_line[s_llen++] = c;
        }
    }
}

static void poll_charge(uint32_t dt)
{
    int vbus = 0;
    int chg = 0;
    int sample;
    int stable;
    if (s_override >= 0) {
        return;
    }
    s_charge_wait += dt;
    if (s_charge_wait < 50) {
        return;
    }
    s_charge_wait = 0;
    if (board_charge_sample(&vbus, &chg) != 0) {
        return;
    }
    /* Plugged-in is VBUS present or the charger actually in CC/CV.
     * A full battery on the dock still counts, because unplug is VBUS leaving.
     * USB-C cannot be told apart from the dock. */
    sample = vbus || chg;
    stable = gemma_charge_db_apply(&s_charge, sample, 50);
    gemma_set_charging(&s_gemma, stable);
}

void app_main(void)
{
    int flags;
    ESP_LOGI(TAG, "Gemma wakes up. Ritual %u ms, yawn file %u ms.",
             (unsigned)GEMMA_RITUAL_MS, (unsigned)GEMMA_YAWN_MS);
    ESP_LOGI(TAG, "USB-C VBUS and dock VBUS are the same AXP2101 input.");
    board_io_init();
    display_init();
    audio_bind_codec(board_codec_device());
    audio_init();
    servo_init();
    gemma_charge_db_init(&s_charge, 0);
    gemma_init(&s_gemma, 0, 0xC0FFEEu);
    flags = fcntl(STDIN_FILENO, F_GETFL, 0);
    if (flags >= 0) {
        fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);
    }
    printf("hooks: pat, wake, alarm, sleep, clap, charge 0|1|auto, status\n");
    while (1) {
        face_params_t face;
        float pan = 0.f;
        float tilt = 0.f;
        uint32_t cues;
        int i;
        poll_serial();
        poll_charge(20);
        if (board_pat_edge()) {
            gemma_trigger(&s_gemma, GEMMA_TRIG_PAT);
        }
        if (board_alarm_edge()) {
            gemma_trigger(&s_gemma, GEMMA_TRIG_ALARM);
        }
        gemma_step(&s_gemma, 20);
        cues = gemma_take_cues(&s_gemma);
        apply_cues(cues);
        if (!gemma_yawn_active(&s_gemma)) {
            audio_stop_yawn();
        }
        for (i = 0; i < s_gemma.ntags; i++) {
            printf("TAG %s\n", s_gemma.tags[i]);
        }
        gemma_face(&s_gemma, &face);
        display_draw(&face);
        gemma_head(&s_gemma, &pan, &tilt);
        servo_apply(gemma_servos_attached(&s_gemma), pan, tilt);
        audio_pump();
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
