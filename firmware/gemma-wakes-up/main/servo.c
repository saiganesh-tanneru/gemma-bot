#include "board_pins.h"

#include "driver/ledc.h"
#include "esp_log.h"

static const char *TAG = "servo";
static int s_attached = -1;

/* 50 Hz, 14-bit. Centre 1.5 ms. ±90 deg maps to ±0.5 ms, then clamped
 * by the caller to the wake range (pan ±50, tilt -12..+14). */
static uint32_t pulse_duty(float deg)
{
    float us = 1500.f + (deg / 90.f) * 500.f;
    if (us < 1000.f) {
        us = 1000.f;
    }
    if (us > 2000.f) {
        us = 2000.f;
    }
    return (uint32_t)(us / 20000.f * 16384.f);
}

static void channel(ledc_channel_t ch, int gpio, int invert, uint32_t duty)
{
    ledc_channel_config_t cfg = {
        .gpio_num = gpio,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = ch,
        .timer_sel = LEDC_TIMER_0,
        .duty = duty,
        .hpoint = 0,
        .flags.output_invert = invert ? 1u : 0u,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&cfg));
}

void servo_init(void)
{
    ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_14_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 50,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer));
    channel(LEDC_CHANNEL_0, GEMMA_PIN_PAN, GEMMA_PIN_PAN_INVERT, pulse_duty(0));
    channel(LEDC_CHANNEL_1, GEMMA_PIN_TILT, 0, pulse_duty(-12));
    s_attached = 1;
    ESP_LOGI(TAG, "pan GPIO%d invert=%d, tilt GPIO%d (provisional)",
             (int)GEMMA_PIN_PAN, GEMMA_PIN_PAN_INVERT, (int)GEMMA_PIN_TILT);
}

void servo_apply(int attached, float pan_deg, float tilt_deg)
{
    if (!attached) {
        if (s_attached != 0) {
            ledc_stop(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0);
            ledc_stop(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, 0);
            gpio_reset_pin(GEMMA_PIN_PAN);
            gpio_reset_pin(GEMMA_PIN_TILT);
            gpio_set_direction(GEMMA_PIN_PAN, GPIO_MODE_INPUT);
            gpio_set_direction(GEMMA_PIN_TILT, GPIO_MODE_INPUT);
            s_attached = 0;
            ESP_LOGI(TAG, "detached");
        }
        return;
    }
    if (s_attached != 1) {
        channel(LEDC_CHANNEL_0, GEMMA_PIN_PAN, GEMMA_PIN_PAN_INVERT, pulse_duty(pan_deg));
        channel(LEDC_CHANNEL_1, GEMMA_PIN_TILT, 0, pulse_duty(tilt_deg));
        s_attached = 1;
        ESP_LOGI(TAG, "attached");
        return;
    }
    ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, pulse_duty(pan_deg)));
    ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0));
    ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, pulse_duty(tilt_deg)));
    ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1));
}
