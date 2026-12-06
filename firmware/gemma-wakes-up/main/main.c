#include "board_pins.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "face.h"
#include "gemma_charge.h"
#include "gemma_radio.h"
#include "gemma_ritual.h"
#include "gemma_wakeword.h"

#include "gemma_nvs.h"
#include "ota_update.h"
#include "wifi_radio.h"

void display_init(void);
void display_draw(const face_params_t *face);
void display_set_banner(const char *text);
int display_ok(void);
void audio_init(void);
void audio_bind_codec(i2c_master_dev_handle_t codec);
void audio_bind_mic(i2c_master_dev_handle_t mic, int addr);
void audio_play_chirp(int twice);
void audio_play_yawn(void);
void audio_stop_yawn(void);
void audio_service(int want_listen);
int audio_is_playing(void);
int audio_read_mono(int16_t *dst, int max);
void servo_init(void);
void servo_apply(int attached, float pan_deg, float tilt_deg);
void board_io_init(void);
i2c_master_dev_handle_t board_codec_device(void);
i2c_master_dev_handle_t board_mic_device(void);
int board_mic_addr(void);
int board_charge_sample(int *vbus_in, int *charging);
int board_pat_edge(void);
int board_alarm_edge(void);

static const char *TAG = "gemma";
static gemma_t s_gemma;
static gemma_charge_db_t s_charge;
static int s_override = -1; /* -1 auto, 0 forced off, 1 forced on */
static char s_line[192];
static int s_llen;
static uint32_t s_charge_wait;
static int s_vbus;
static int s_chg_bit;
static int s_thr;
static ww_listener_t s_ww;
static uint32_t s_uptime_ms;
static uint32_t s_level_ms;
static char s_banner[16];

/* `wake` on the console is still the test trigger. A mic detection calls
 * the same GEMMA_TRIG_WAKE. Samples are not sent anywhere. */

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

static int on_power(void)
{
    return gemma_on_power(s_override, s_vbus, s_chg_bit);
}

static int radio_quiet(void)
{
    return gemma_in_ritual(s_gemma.state) || s_gemma.state == G_BOOT;
}

static void print_status(void)
{
    float pan = 0.f;
    float tilt = 0.f;
    int i;
    const char *why;
    gemma_head(&s_gemma, &pan, &tilt);
    printf("version %s state %s charge %d on_power %d override %d attached %d pan %.1f tilt %.1f\n",
           ota_version(), gemma_state_name(s_gemma.state), s_gemma.charging, on_power(), s_override,
           gemma_servos_attached(&s_gemma), pan, tilt);
    printf("energy %d boredom %d bond %d wakes %d ignored %d speech %d\n",
           s_gemma.energy_milli / 1000, s_gemma.boredom, s_gemma.bond,
           s_gemma.wakes_started, s_gemma.ignored, s_gemma.speech_events);
    printf("wake threshold %d %s\n", s_thr, ww_model_note());
    radio_status();
    why = gemma_ota_refuse_reason(s_gemma.state, on_power());
    printf("ota %s\n", why ? why : "allowed");
    for (i = 0; i < s_gemma.ntags; i++) {
        printf("TAG %s\n", s_gemma.tags[i]);
    }
}

static void request_ota(int apply)
{
    const char *why = gemma_ota_refuse_reason(s_gemma.state, on_power());
    char url[184];
    if (why) {
        printf("ota refused: %s\n", why);
        return;
    }
    if (!radio_online()) {
        printf("ota refused: wifi not connected\n");
        return;
    }
    if (!gemma_nvs_get_url(url, sizeof(url))) {
        printf("ota refused: no manifest url. set one with: ota url https://...\n");
        return;
    }
    ota_set_gate(1);
    printf("ota %s queued\n", apply ? "now" : "check");
    ota_request(apply);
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
    } else if (strncmp(line, "wake threshold", 14) == 0) {
        const char *arg = line + 14;
        while (*arg == ' ') {
            arg++;
        }
        if (!arg[0]) {
            printf("wake threshold %d\n", s_thr);
        } else {
            int v = atoi(arg);
            if (v < 0) {
                v = 0;
            }
            if (v > 1000) {
                v = 1000;
            }
            s_thr = v;
            gemma_nvs_set_thr(v);
            printf("wake threshold %d saved\n", s_thr);
        }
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
    } else if (strcmp(line, "wifi status") == 0) {
        radio_status();
    } else if (strcmp(line, "wifi reset") == 0) {
        radio_reset();
    } else if (strcmp(line, "ota check") == 0) {
        request_ota(0);
    } else if (strcmp(line, "ota now") == 0) {
        request_ota(1);
    } else if (strncmp(line, "ota url ", 8) == 0) {
        const char *url = line + 8;
        while (*url == ' ') {
            url++;
        }
        if (!gemma_url_is_https(url) || strlen(url) > 180) {
            printf("ota url must be https and fit on one line\n");
        } else {
            gemma_nvs_set_url(url);
            printf("ota url saved\n");
        }
    } else if (strcmp(line, "status") == 0) {
        print_status();
    } else if (strcmp(line, "help") == 0) {
        printf("pat | wake | wake threshold [0-1000] | alarm | sleep | clap | body\n");
        printf("charge 0|1|auto | wifi status | wifi reset | ota check | ota now | ota url <https> | status\n");
    } else if (line[0]) {
        printf("unknown. type help\n");
    }
}

static void poll_serial(void)
{
    unsigned char buf[32];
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
    s_charge_wait += dt;
    if (s_charge_wait < 50) {
        return;
    }
    s_charge_wait = 0;
    if (board_charge_sample(&vbus, &chg) != 0) {
        return;
    }
    s_vbus = vbus;
    s_chg_bit = chg;
    if (s_override >= 0) {
        return;
    }
    /* Plugged-in is VBUS present or the charger actually in CC/CV.
     * A full battery on the dock still counts, because unplug is VBUS leaving.
     * USB-C cannot be told apart from the dock. */
    sample = vbus || chg;
    stable = gemma_charge_db_apply(&s_charge, sample, 50);
    gemma_set_charging(&s_gemma, stable);
}

static void poll_wake(void)
{
    int16_t mono[256];
    int n;
    int score = 0;
    int det;
    if (radio_quiet() || audio_is_playing()) {
        return;
    }
    n = audio_read_mono(mono, 256);
    if (n <= 0) {
        return;
    }
    det = ww_listener_push(&s_ww, mono, n, s_thr, &score);
    s_level_ms += 20;
    if (score >= s_thr / 2 && score > 0 && s_level_ms >= 2000) {
        printf("wake level score %d thr %d\n", score, s_thr);
        s_level_ms = 0;
    }
    if (det) {
        printf("wake detect score %d thr %d\n", score, s_thr);
        ESP_LOGI(TAG, "Chintu detect score %d thr %d", score, s_thr);
        gemma_trigger(&s_gemma, GEMMA_TRIG_WAKE);
    }
}

static void refresh_banner(void)
{
    const char *pop;
    int i;
    if (radio_quiet() || !radio_show_pop()) {
        display_set_banner(NULL);
        return;
    }
    pop = radio_pop();
    snprintf(s_banner, sizeof(s_banner), "POP:%s", pop);
    for (i = 0; s_banner[i]; i++) {
        if (s_banner[i] >= 'a' && s_banner[i] <= 'z') {
            s_banner[i] = (char)(s_banner[i] - 'a' + 'A');
        }
    }
    display_set_banner(s_banner);
}

void app_main(void)
{
    int flags;
    radio_init();
    ota_init();
    s_thr = gemma_nvs_get_thr(ww_default_threshold_milli());
    ww_listener_init(&s_ww);
    ESP_LOGI(TAG, "Gemma wakes up. Ritual %u ms, yawn file %u ms. firmware %s.",
             (unsigned)GEMMA_RITUAL_MS, (unsigned)GEMMA_YAWN_MS, ota_version());
    ESP_LOGI(TAG, "wake word Chintu threshold %d. %s", s_thr, ww_model_note());
    if (ww_model_is_placeholder()) {
        ESP_LOGW(TAG, "wake model is a placeholder and will not reliably hear Chintu");
    }
    ESP_LOGI(TAG, "USB-C VBUS and dock VBUS are the same AXP2101 input.");
    board_io_init();
    display_init();
    audio_bind_codec(board_codec_device());
    audio_bind_mic(board_mic_device(), board_mic_addr());
    audio_init();
    servo_init();
    gemma_charge_db_init(&s_charge, 0);
    gemma_init(&s_gemma, 0, 0xC0FFEEu);
    flags = fcntl(STDIN_FILENO, F_GETFL, 0);
    if (flags >= 0) {
        fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);
    }
    printf("hooks: pat, wake, wake threshold, alarm, sleep, clap, charge 0|1|auto, wifi status, wifi reset, ota check, ota now, status\n");
    while (1) {
        face_params_t face;
        float pan = 0.f;
        float tilt = 0.f;
        uint32_t cues;
        int i;
        int allowed;
        poll_serial();
        poll_charge(20);
        poll_wake();
        if (board_pat_edge()) {
            gemma_trigger(&s_gemma, GEMMA_TRIG_PAT);
        }
        if (board_alarm_edge()) {
            gemma_trigger(&s_gemma, GEMMA_TRIG_ALARM);
        }
        radio_poll(radio_quiet(), 20);
        allowed = gemma_ota_allowed(s_gemma.state, on_power());
        ota_set_gate(allowed);
        s_uptime_ms += 20;
        ota_poll_health(s_uptime_ms, display_ok());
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
        refresh_banner();
        display_draw(&face);
        gemma_head(&s_gemma, &pan, &tilt);
        servo_apply(gemma_servos_attached(&s_gemma), pan, tilt);
        audio_service(!radio_quiet() && !audio_is_playing());
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
