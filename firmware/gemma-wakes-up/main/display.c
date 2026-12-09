#include "board_pins.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "face.h"

static const char *TAG = "face";
static spi_device_handle_t s_lcd;
static uint16_t *s_fb;
static uint8_t *s_dma;
static uint8_t s_panel = 0xFF;
static const char *s_banner;

/* 3x5 glyphs, top row in bits 14..12. Used only for the provisioning PoP. */
static uint16_t banner_glyph(char c)
{
    switch (c) {
    case '0': return 0x7B6F;
    case '1': return 0x2C97;
    case '2': return 0x73E7;
    case '3': return 0x73CF;
    case '4': return 0x5BC9;
    case '5': return 0x79CF;
    case '6': return 0x79EF;
    case '7': return 0x7249;
    case '8': return 0x7BEF;
    case '9': return 0x7BCF;
    case 'A': return 0x7BED;
    case 'B': return 0x6BAE;
    case 'C': return 0x7927;
    case 'D': return 0x6B6E;
    case 'E': return 0x79E7;
    case 'F': return 0x79E4;
    case 'P': return 0x7BE4;
    case 'O': return 0x7B6F;
    case ':': return 0x0210;
    default: return 0;
    }
}

static void blit_glyph(int x, int y, uint16_t g)
{
    int row;
    int col;
    const int scale = 4;
    if (!g) {
        return;
    }
    for (row = 0; row < 5; row++) {
        int bits = (g >> ((4 - row) * 3)) & 7;
        for (col = 0; col < 3; col++) {
            int sy;
            if ((bits & (4 >> col)) == 0) {
                continue;
            }
            for (sy = 0; sy < scale; sy++) {
                int sx;
                int py = y + row * scale + sy;
                if (py < 0 || py >= GEMMA_LCD_H) {
                    continue;
                }
                for (sx = 0; sx < scale; sx++) {
                    int px = x + col * scale + sx;
                    if (px < 0 || px >= GEMMA_LCD_W) {
                        continue;
                    }
                    s_fb[py * GEMMA_LCD_W + px] = 0xFFFF;
                }
            }
        }
    }
}

static void draw_banner(void)
{
    int n;
    int step = 16;
    int width;
    int x;
    int i;
    if (!s_banner || !s_banner[0] || !s_fb) {
        return;
    }
    n = (int)strlen(s_banner);
    if (n > 16) {
        n = 16;
    }
    width = n * step;
    x = (GEMMA_LCD_W - width) / 2;
    for (i = 0; i < n; i++) {
        char c = s_banner[i];
        if (c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        }
        blit_glyph(x + i * step, 18, banner_glyph(c));
    }
}

void display_set_banner(const char *text)
{
    s_banner = text;
}

int display_ok(void)
{
    return s_fb && s_dma && s_lcd ? 1 : 0;
}

/* Factory BSP init list, plus 0x3A=0x55 from the Arduino CO5300 demo so
 * the panel is in 16-bit color before the first frame. Brightness stays 0
 * until the first frame is on the glass (the BSP comment says so). */
static void lcd_cmd(uint8_t cmd, const uint8_t *data, size_t len)
{
    uint8_t hdr[4] = {0x02, 0x00, cmd, 0x00};
    spi_transaction_t head = {
        .length = 32,
        .tx_buffer = hdr,
        .flags = (data && len) ? SPI_TRANS_CS_KEEP_ACTIVE : 0,
    };
    ESP_ERROR_CHECK(spi_device_polling_transmit(s_lcd, &head));
    if (data && len) {
        spi_transaction_t body = {
            .length = len * 8,
            .tx_buffer = data,
        };
        ESP_ERROR_CHECK(spi_device_polling_transmit(s_lcd, &body));
    }
}

static void lcd_delay(int ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}

void display_set_panel(uint8_t level)
{
    if (!s_lcd || level == s_panel) {
        return;
    }
    s_panel = level;
    lcd_cmd(0x51, &level, 1);
}

static void lcd_init_panel(void)
{
    gpio_config_t rst = {
        .pin_bit_mask = 1ULL << GEMMA_LCD_RST,
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&rst);
    gpio_set_level(GEMMA_LCD_RST, 1);
    lcd_delay(10);
    gpio_set_level(GEMMA_LCD_RST, 0);
    lcd_delay(20);
    gpio_set_level(GEMMA_LCD_RST, 1);
    lcd_delay(120);

    lcd_cmd(0x11, NULL, 0);
    lcd_delay(120);
    lcd_cmd(0xC4, (uint8_t[]){0x80}, 1);
    lcd_cmd(0x3A, (uint8_t[]){0x55}, 1);
    lcd_cmd(0x36, (uint8_t[]){0x00}, 1);
    lcd_cmd(0x44, (uint8_t[]){0x01, 0xD1}, 2);
    lcd_cmd(0x35, (uint8_t[]){0x00}, 1);
    lcd_cmd(0x53, (uint8_t[]){0x20}, 1);
    lcd_delay(10);
    lcd_cmd(0x63, (uint8_t[]){0xFF}, 1);
    lcd_delay(10);
    lcd_cmd(0x51, (uint8_t[]){0x00}, 1);
    lcd_delay(10);
    lcd_cmd(0x2A, (uint8_t[]){0x00, 0x16, 0x01, 0xAF}, 4);
    lcd_cmd(0x2B, (uint8_t[]){0x00, 0x00, 0x01, 0xF5}, 4);
    lcd_cmd(0x29, NULL, 0);
    lcd_delay(10);
    s_panel = 0x00;
}

void display_init(void)
{
    spi_bus_config_t bus = {
        .data0_io_num = GEMMA_LCD_D0,
        .data1_io_num = GEMMA_LCD_D1,
        .sclk_io_num = GEMMA_LCD_CLK,
        .data2_io_num = GEMMA_LCD_D2,
        .data3_io_num = GEMMA_LCD_D3,
        .max_transfer_sz = GEMMA_LCD_W * 16 * 2,
        .flags = SPICOMMON_BUSFLAG_MASTER | SPICOMMON_BUSFLAG_QUAD,
    };
    spi_device_interface_config_t dev = {
        .clock_speed_hz = 40 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = GEMMA_LCD_CS,
        .queue_size = 1,
        .flags = SPI_DEVICE_HALFDUPLEX,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dev, &s_lcd));
    s_fb = heap_caps_malloc(GEMMA_LCD_W * GEMMA_LCD_H * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_dma = heap_caps_malloc(GEMMA_LCD_W * 16 * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!s_fb || !s_dma) {
        ESP_LOGE(TAG, "framebuffer alloc failed");
        return;
    }
    lcd_init_panel();
    ESP_LOGI(TAG, "CO5300 %dx%d", GEMMA_LCD_W, GEMMA_LCD_H);
}

void display_draw(const face_params_t *face)
{
    int y;
    if (!s_fb || !s_dma || !s_lcd) {
        return;
    }
    face_render(s_fb, face);
    draw_banner();
    if (face->panel <= 0x66 || face->panel != s_panel) {
        uint8_t level = face->panel;
        if (level > 0xF0) {
            level = 0xF0; /* no parked full-bright panel */
        }
        display_set_panel(level);
    }
    for (y = 0; y < GEMMA_LCD_H; y += 16) {
        int rows = 16;
        int r;
        int x;
        uint8_t caset[4];
        uint8_t paset[4];
        uint16_t x0 = GEMMA_LCD_COL_OFFSET;
        uint16_t x1 = (uint16_t)(GEMMA_LCD_COL_OFFSET + GEMMA_LCD_W - 1);
        uint16_t y1;
        if (y + rows > GEMMA_LCD_H) {
            rows = GEMMA_LCD_H - y;
        }
        y1 = (uint16_t)(y + rows - 1);
        caset[0] = x0 >> 8;
        caset[1] = x0 & 0xFF;
        caset[2] = x1 >> 8;
        caset[3] = x1 & 0xFF;
        paset[0] = (uint16_t)y >> 8;
        paset[1] = (uint16_t)y & 0xFF;
        paset[2] = y1 >> 8;
        paset[3] = y1 & 0xFF;
        lcd_cmd(0x2A, caset, 4);
        lcd_cmd(0x2B, paset, 4);
        for (r = 0; r < rows; r++) {
            for (x = 0; x < GEMMA_LCD_W; x++) {
                uint16_t p = s_fb[(y + r) * GEMMA_LCD_W + x];
                s_dma[(r * GEMMA_LCD_W + x) * 2] = p >> 8;
                s_dma[(r * GEMMA_LCD_W + x) * 2 + 1] = p & 0xFF;
            }
        }
        {
            uint8_t hdr[4] = {0x32, 0x00, 0x2C, 0x00};
            spi_transaction_t head = {
                .length = 32,
                .tx_buffer = hdr,
                .flags = SPI_TRANS_CS_KEEP_ACTIVE,
            };
            spi_transaction_t body = {
                .length = (size_t)GEMMA_LCD_W * rows * 16,
                .tx_buffer = s_dma,
                .flags = SPI_TRANS_MODE_QIO,
            };
            ESP_ERROR_CHECK(spi_device_polling_transmit(s_lcd, &head));
            ESP_ERROR_CHECK(spi_device_polling_transmit(s_lcd, &body));
        }
    }
}
