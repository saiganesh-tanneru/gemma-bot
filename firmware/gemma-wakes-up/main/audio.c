#include "board_pins.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_log.h"

#include "stir_chirp.h"

/* Yawn playback is the embedded recording only. This file never synthesises it. */

extern const uint8_t yawn_wav_start[] asm("_binary_gemma_baby_yawn_wav_start");
extern const uint8_t yawn_wav_end[] asm("_binary_gemma_baby_yawn_wav_end");

static const char *TAG = "audio";
static i2c_master_dev_handle_t s_codec;
static i2s_chan_handle_t s_tx;
static const int16_t *s_play;
static int s_frames;
static int s_pos;
static int s_gap;
static int s_repeat;
static int16_t s_chirp[STIR_CHIRP_FRAMES];
static int16_t s_stereo[512 * 2];
static int s_is_yawn;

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

void audio_bind_codec(i2c_master_dev_handle_t codec)
{
    s_codec = codec;
}

void audio_init(void)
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
    gpio_config_t pa = {
        .pin_bit_mask = 1ULL << GEMMA_PA_PIN,
        .mode = GPIO_MODE_OUTPUT,
    };
    std.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    gpio_config(&pa);
    gpio_set_level(GEMMA_PA_PIN, 0);
    ESP_ERROR_CHECK(i2s_new_channel(&chan, &s_tx, NULL));
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_tx, &std));
    ESP_ERROR_CHECK(i2s_channel_enable(s_tx));
    stir_chirp_render(s_chirp, STIR_CHIRP_FRAMES);
    codec_init();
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

void audio_pump(void)
{
    int chunk;
    int i;
    size_t wrote = 0;
    if (!s_play) {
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
