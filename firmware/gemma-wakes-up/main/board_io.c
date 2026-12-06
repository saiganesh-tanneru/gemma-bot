#include "board_pins.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* Charge sense is two AXP2101 status bits. No voltage, no percentage.
 * XPowersLib: isVbusGood = STATUS1 bit 5,
 * isVbusIn = STATUS2 bit 3 clear AND isVbusGood,
 * isCharging = (STATUS2 >> 5) == 1.
 * USB-C VBUS and the pogo VBUS_IN pad are the same net. */

static const char *TAG = "board";
static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_axp;
static i2c_master_dev_handle_t s_touch;
static i2c_master_dev_handle_t s_rtc;
static i2c_master_dev_handle_t s_codec;
static i2c_master_dev_handle_t s_mic;
static int s_mic_addr;
static int s_touch_down;

static i2c_master_dev_handle_t add_dev(uint8_t addr)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = 100000,
    };
    i2c_master_dev_handle_t dev = NULL;
    if (i2c_master_bus_add_device(s_bus, &cfg, &dev) != ESP_OK) {
        ESP_LOGW(TAG, "i2c addr 0x%02x not added", addr);
    }
    return dev;
}

static int reg_read(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t *out, size_t n)
{
    if (!dev) {
        return -1;
    }
    if (i2c_master_transmit_receive(dev, &reg, 1, out, n, 40) != ESP_OK) {
        return -1;
    }
    return 0;
}

static int reg_write(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    if (!dev) {
        return -1;
    }
    return i2c_master_transmit(dev, buf, 2, 40) == ESP_OK ? 0 : -1;
}

i2c_master_dev_handle_t board_codec_device(void)
{
    return s_codec;
}

i2c_master_dev_handle_t board_mic_device(void)
{
    return s_mic;
}

int board_mic_addr(void)
{
    return s_mic_addr;
}

void board_io_init(void)
{
    i2c_master_bus_config_t bus = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = GEMMA_I2C_SDA,
        .scl_io_num = GEMMA_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = false,
    };
    gpio_config_t in = {
        .pin_bit_mask = (1ULL << GEMMA_TP_INT) | (1ULL << GEMMA_RTC_INT),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config_t tp_rst = {
        .pin_bit_mask = 1ULL << GEMMA_TP_RST,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus, &s_bus));
    s_axp = add_dev(GEMMA_AXP2101_ADDR);
    s_touch = add_dev(GEMMA_TP_ADDR);
    s_rtc = add_dev(GEMMA_RTC_ADDR);
    s_codec = add_dev(GEMMA_ES8311_ADDR);
    gpio_config(&in);
    gpio_config(&tp_rst);
    gpio_set_level(GEMMA_TP_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(GEMMA_TP_RST, 1);
#if GEMMA_BODY_TOUCH_ENABLE
    {
        gpio_config_t body = {
            .pin_bit_mask = 1ULL << GEMMA_PIN_BODY_TOUCH,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
        };
        gpio_config(&body);
        ESP_LOGW(TAG, "body touch on GPIO43 enabled; ROM boot text shares this pad");
    }
#else
    ESP_LOGI(TAG, "body touch GPIO43 off (ROM boot log). Screen pat is FT3168.");
#endif
    ESP_LOGI(TAG, "IMU QMI8658 addr 0x%02x INT GPIO%d is not a wake source",
             GEMMA_IMU_ADDR, (int)GEMMA_IMU_INT);
    /* Schematic and the Waveshare wiki put the ES7210 at 0x40. Community
     * captures use that too. AD0/AD1 can move it, so probe 0x40-0x43.
     * The chip id is read later, once MCLK is running. Until that log
     * shows 0x72, treat the address as provisional. */
    {
        static const uint8_t candidates[] = {
            GEMMA_ES7210_ADDR_UNVERIFIED, 0x41, 0x42, 0x43
        };
        size_t i;
        for (i = 0; i < sizeof(candidates); i++) {
            if (i2c_master_probe(s_bus, candidates[i], 30) == ESP_OK) {
                s_mic = add_dev(candidates[i]);
                s_mic_addr = candidates[i];
                break;
            }
        }
        if (s_mic) {
            ESP_LOGI(TAG, "ES7210 ACK at 0x%02x (provisional until chip id 0x72)", s_mic_addr);
        } else {
            ESP_LOGW(TAG, "ES7210 no ACK on 0x40-0x43. Wake-word capture is off. Address unverified.");
        }
    }
}

int board_charge_sample(int *vbus_in, int *charging)
{
    uint8_t s1 = 0;
    uint8_t s2 = 0;
    int good;
    if (reg_read(s_axp, 0x00, &s1, 1) || reg_read(s_axp, 0x01, &s2, 1)) {
        return -1;
    }
    good = (s1 >> 5) & 1;
    *vbus_in = (((s2 >> 3) & 1) == 0) && good;
    *charging = ((s2 >> 5) & 0x7) == 0x1;
    return 0;
}

int board_pat_edge(void)
{
    uint8_t buf[5];
    int down = 0;
    int edge;
#if GEMMA_BODY_TOUCH_ENABLE
    if (gpio_get_level(GEMMA_PIN_BODY_TOUCH) == 0) {
        down = 1;
    }
#endif
    if (reg_read(s_touch, 0x02, buf, 5) == 0 && (buf[0] & 0x0F) > 0) {
        down = 1;
    }
    edge = down && !s_touch_down;
    s_touch_down = down;
    return edge;
}

int board_alarm_edge(void)
{
    static int armed_low;
    uint8_t ctrl = 0;
    int low = gpio_get_level(GEMMA_RTC_INT) == 0;
    int edge = low && !armed_low;
    armed_low = low;
    if (!edge) {
        return 0;
    }
    /* PCF85063 Control_2 (0x01): bit 7 AIE, bit 6 AF. Clear AF only. */
    if (reg_read(s_rtc, 0x01, &ctrl, 1) == 0) {
        reg_write(s_rtc, 0x01, (uint8_t)(ctrl & (uint8_t)~0x40));
    }
    return 1;
}
