#include "board_pins.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "stir_chirp.h"

/* Yawn playback is the embedded recording only. This file never synthesises it.
 * Playback stays 44.1 kHz so the file's 1.980 s is the act length.
 * Wake-word capture is a separate 16 kHz full-duplex-off listen mode on the
 * same I2S pins. The two rates do not run together: listening pauses while
 * the chirp or the yawn is playing, and it stays off for the whole ritual. */

extern const uint8_t yawn_wav_start[] asm("_binary_gemma_baby_yawn_wav_start");
extern const uint8_t yawn_wav_end[] asm("_binary_gemma_baby_yawn_wav_end");

static const char *TAG = "audio";
static i2c_master_dev_handle_t s_codec;
static i2c_master_dev_handle_t s_mic;
static int s_mic_addr;
static i2s_chan_handle_t s_tx;
static i2s_chan_handle_t s_rx;
static int s_mode; /* 0 idle, 1 playback, 2 listen */
static const int16_t *s_play;
static int s_frames;
static int s_pos;
static int s_gap;
static int s_repeat;
static int16_t s_chirp[STIR_CHIRP_FRAMES];
static int16_t s_stereo[512 * 2];
static int s_is_yawn;
static int s_mic_logged;

static esp_err_t codec_w(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    if (!s_codec) {
        return ESP_ERR_INVALID_STATE;
    }
    return i2c_master_transmit(s_codec, buf, 2, 50);
}

static void codec_init(void)
{
    /* 44.1 kHz, MCLK = 256*fs = 11.2896 MHz. Coefficients from the
     * Waveshare/Espressif es8311 table row {11289600, 44100, ...}. */
    const uint8_t seq[][2] = {
        {0x00, 0x1F}, {0x00, 0x00}, {0x00, 0x80},
        {0x01, 0x3F}, {0x02, 0x00}, {0x03, 0x10}, {0x04, 0x10},
        {0x05, 0x00}, {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xFF},
        {0x00, 0x80}, {0x09, 0x0C}, {0x0A, 0x0C},
        {0x0D, 0x01}, {0x0E, 0x02}, {0x12, 0x00}, {0x13, 0x10},
        {0x1C, 0x6A}, {0x37, 0x08}, {0x32, 0xB0}, {0x31, 0x00},
    };
    size_t i;
    for (i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
        if (codec_w(seq[i][0], seq[i][1]) != ESP_OK) {
            ESP_LOGW(TAG, "ES8311 reg 0x%02x failed", seq[i][0]);
            return;
        }
    }
    ESP_LOGI(TAG, "ES8311 ready");
}

static int mic_w(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    if (!s_mic) {
        return -1;
    }
    return i2c_master_transmit(s_mic, buf, 2, 50) == ESP_OK ? 0 : -1;
}

static int mic_r(uint8_t reg, uint8_t *val)
{
    if (!s_mic) {
        return -1;
    }
    return i2c_master_transmit_receive(s_mic, &reg, 1, val, 1, 50) == ESP_OK ? 0 : -1;
}

/* Slave I2S, 16-bit, mic1+mic2, clocks for 16 kHz with MCLK = 256*fs = 4.096 MHz.
 * The sequence follows Espressif's es7210 slave open plus the 4.096 MHz / 16 kHz
 * coefficient row. Register 0x3D == 0x72 is the id used by that driver.
 * Until a board log shows that id, the address and this table stay provisional. */
static void es7210_program(void)
{
    static const uint8_t seq[][2] = {
        {0x00, 0xFF}, {0x00, 0x41}, {0x01, 0x3F},
        {0x09, 0x30}, {0x0A, 0x30},
        {0x23, 0x2A}, {0x22, 0x0A}, {0x20, 0x0A}, {0x21, 0x2A},
        {0x08, 0x00}, {0x40, 0x43}, {0x41, 0x70}, {0x42, 0x70},
        {0x07, 0x20}, {0x02, 0xC1}, {0x04, 0x01}, {0x05, 0x00},
        {0x11, 0x60}, {0x12, 0x00},
        {0x43, 0x1A}, {0x44, 0x1A},
        {0x47, 0x08}, {0x48, 0x08}, {0x49, 0xFF}, {0x4A, 0xFF},
        {0x4B, 0x00}, {0x4C, 0xFF},
        {0x06, 0x00}, {0x01, 0x00},
        {0x00, 0x71}, {0x00, 0x41},
    };
    size_t i;
    uint8_t id1 = 0;
    uint8_t id2 = 0;
    for (i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
        if (mic_w(seq[i][0], seq[i][1]) != 0) {
            ESP_LOGW(TAG, "ES7210 reg 0x%02x failed (provisional init)", seq[i][0]);
            return;
        }
    }
    mic_r(0x3D, &id1);
    mic_r(0x3E, &id2);
    if (id1 == 0x72) {
        ESP_LOGI(TAG, "ES7210 addr 0x%02x chip id 0x%02x%02x", s_mic_addr, id1, id2);
    } else {
        ESP_LOGW(TAG, "ES7210 addr 0x%02x chip id 0x%02x%02x, expected 0x72xx. PROVISIONAL.",
                 s_mic_addr, id1, id2);
    }
}

static void i2s_shutdown(void)
{
    gpio_set_level(GEMMA_PA_PIN, 0);
    if (s_tx) {
        i2s_channel_disable(s_tx);
        i2s_del_channel(s_tx);
        s_tx = NULL;
    }
    if (s_rx) {
        i2s_channel_disable(s_rx);
        i2s_del_channel(s_rx);
        s_rx = NULL;
    }
    s_mode = 0;
}

static void ensure_tx(void)
{
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    i2s_std_config_t std = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(44100),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = GEMMA_I2S_MCLK,
            .bclk = GEMMA_I2S_BCLK,
            .ws = GEMMA_I2S_LRCK,
            .dout = GEMMA_I2S_DOUT,
            .din = I2S_GPIO_UNUSED,
        },
    };
    if (s_mode == 1 && s_tx) {
        return;
    }
    std.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    i2s_shutdown();
    ESP_ERROR_CHECK(i2s_new_channel(&chan, &s_tx, NULL));
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_tx, &std));
    ESP_ERROR_CHECK(i2s_channel_enable(s_tx));
    s_mode = 1;
    codec_init();
}

static void ensure_rx(void)
{
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    i2s_std_config_t std = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = GEMMA_I2S_MCLK,
            .bclk = GEMMA_I2S_BCLK,
            .ws = GEMMA_I2S_LRCK,
            .dout = I2S_GPIO_UNUSED,
            .din = GEMMA_I2S_DIN,
        },
    };
    esp_err_t err;
    if (!s_mic || (s_mode == 2 && s_rx)) {
        return;
    }
    std.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    chan.dma_desc_num = 4;
    chan.dma_frame_num = 256;
    i2s_shutdown();
    err = i2s_new_channel(&chan, NULL, &s_rx);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mic i2s channel failed");
        s_mode = 0;
        return;
    }
    err = i2s_channel_init_std_mode(s_rx, &std);
    if (err == ESP_OK) {
        err = i2s_channel_enable(s_rx);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mic i2s enable failed");
        i2s_shutdown();
        return;
    }
    s_mode = 2;
    vTaskDelay(pdMS_TO_TICKS(20));
    es7210_program();
    if (!s_mic_logged) {
        s_mic_logged = 1;
        ESP_LOGI(TAG, "listening at 16 kHz; audio stays on the board");
    }
}

void audio_bind_codec(i2c_master_dev_handle_t codec)
{
    s_codec = codec;
}

void audio_bind_mic(i2c_master_dev_handle_t mic, int addr)
{
    s_mic = mic;
    s_mic_addr = addr;
}

void audio_init(void)
{
    gpio_config_t pa = {
        .pin_bit_mask = 1ULL << GEMMA_PA_PIN,
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&pa);
    gpio_set_level(GEMMA_PA_PIN, 0);
    stir_chirp_render(s_chirp, STIR_CHIRP_FRAMES);
    ensure_tx();
}

static const int16_t *wav_samples(int *frames)
{
    const uint8_t *p = yawn_wav_start;
    const uint8_t *end = yawn_wav_end;
    size_t n = (size_t)(end - p);
    size_t i;
    if (n < 44 || memcmp(p, "RIFF", 4) != 0) {
        *frames = 0;
        return NULL;
    }
    for (i = 12; i + 8 < n; i++) {
        if (memcmp(p + i, "data", 4) == 0) {
            uint32_t bytes = (uint32_t)p[i + 4] | ((uint32_t)p[i + 5] << 8) |
                             ((uint32_t)p[i + 6] << 16) | ((uint32_t)p[i + 7] << 24);
            *frames = (int)(bytes / 2);
            return (const int16_t *)(p + i + 8);
        }
    }
    *frames = 0;
    return NULL;
}

static void start_pcm(const int16_t *pcm, int frames, int repeat)
{
    ensure_tx();
    s_play = pcm;
    s_frames = frames;
    s_pos = 0;
    s_gap = 0;
    s_repeat = repeat;
    gpio_set_level(GEMMA_PA_PIN, 1);
}

void audio_play_chirp(int twice)
{
    s_is_yawn = 0;
    start_pcm(s_chirp, STIR_CHIRP_FRAMES, twice ? 2 : 1);
}

void audio_play_yawn(void)
{
    int frames = 0;
    const int16_t *pcm = wav_samples(&frames);
    if (!pcm || frames <= 0) {
        ESP_LOGE(TAG, "yawn wav missing");
        return;
    }
    s_is_yawn = 1;
    start_pcm(pcm, frames, 1);
}

void audio_stop(void)
{
    s_play = NULL;
    s_repeat = 0;
    s_is_yawn = 0;
    gpio_set_level(GEMMA_PA_PIN, 0);
}

void audio_stop_yawn(void)
{
    if (s_is_yawn) {
        audio_stop();
    }
}

int audio_is_playing(void)
{
    return s_play != NULL;
}

void audio_pump(void)
{
    int chunk;
    int i;
    size_t wrote = 0;
    if (!s_play || !s_tx) {
        return;
    }
    if (s_gap > 0) {
        int n = s_gap > 256 ? 256 : s_gap;
        memset(s_stereo, 0, (size_t)n * 4);
        i2s_channel_write(s_tx, s_stereo, (size_t)n * 4, &wrote, 0);
        s_gap -= n;
        return;
    }
    chunk = s_frames - s_pos;
    if (chunk > 512) {
        chunk = 512;
    }
    if (chunk <= 0) {
        if (s_repeat > 1) {
            s_repeat--;
            s_pos = 0;
            s_gap = 44100 / 12;
            return;
        }
        audio_stop();
        return;
    }
    for (i = 0; i < chunk; i++) {
        s_stereo[i * 2] = s_play[s_pos + i];
        s_stereo[i * 2 + 1] = s_play[s_pos + i];
    }
    if (i2s_channel_write(s_tx, s_stereo, (size_t)chunk * 4, &wrote, 0) == ESP_OK && wrote >= 4) {
        s_pos += (int)(wrote / 4);
    }
}

void audio_service(int want_listen)
{
    audio_pump();
    if (s_play) {
        return;
    }
    if (want_listen) {
        ensure_rx();
    }
}

int audio_read_mono(int16_t *dst, int max)
{
    int16_t raw[256 * 2];
    size_t got = 0;
    int frames;
    int i;
    if (s_mode != 2 || !s_rx || max <= 0) {
        return 0;
    }
    if (max > 256) {
        max = 256;
    }
    if (i2s_channel_read(s_rx, raw, (size_t)max * 4, &got, 0) != ESP_OK || got < 4) {
        return 0;
    }
    frames = (int)(got / 4);
    for (i = 0; i < frames; i++) {
        int mixed = ((int)raw[i * 2] + (int)raw[i * 2 + 1]) / 2;
        dst[i] = (int16_t)mixed;
    }
    return frames;
}
