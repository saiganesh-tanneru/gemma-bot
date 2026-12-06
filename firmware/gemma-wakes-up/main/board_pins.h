#pragma once

#include "driver/gpio.h"

/* Gemma Wakes Up — pin map.
 *
 * Onboard nets below are taken from the Waveshare ESP32-S3-Touch-AMOLED-2.06
 * wiki, schematic and demos. They are not guesses and they are not free to move:
 *   Wiki:  https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-2.06
 *   Same:  https://www.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-2.06
 *   Schem: https://files.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-2.06/ESP32-S3-Touch-AMOLED-2.06.pdf
 *   Demo:  https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.06
 *          examples/arduino/libraries/board_config/pin_config.h
 *          examples/factory/.../bsp/esp32_s3_touch_amoled_2_06.h
 *          examples/arduino/examples/08_ES8311
 *   AXP:   XPowersLib XPowersAXP2101.hpp (isVbusGood / isVbusIn / isCharging)
 *
 * PROVISIONAL — Electronics, 2026-12-03, not yet tested on hardware.
 * Remap only the GEMMA_PIN_* macros. Servo power stays on the body 5 V rail.
 * Only PWM (and the optional touch wire) crosses the pogo.
 *
 * Do not use GPIO19/20 (USB-C D-/D+, flashing and the serial console).
 * Do not use GPIO26-37 (SPI flash / octal PSRAM on ESP32-S3R8).
 * GPIO47/48 have no net on this PCB.
 */

/* ---- Display: CO5300, 410x502, QSPI. No backlight pin. ---- */
#define GEMMA_LCD_D0 GPIO_NUM_4
#define GEMMA_LCD_D1 GPIO_NUM_5
#define GEMMA_LCD_D2 GPIO_NUM_6
#define GEMMA_LCD_D3 GPIO_NUM_7
#define GEMMA_LCD_CLK GPIO_NUM_11
#define GEMMA_LCD_CS GPIO_NUM_12
#define GEMMA_LCD_RST GPIO_NUM_8
#define GEMMA_LCD_TE GPIO_NUM_13
#define GEMMA_LCD_W 410
#define GEMMA_LCD_H 502
/* Controller column window starts at 0x16 (22). Factory BSP init sets it. */
#define GEMMA_LCD_COL_OFFSET 0x16

/* ---- Touch: FT3168, the head-pat trigger. ---- */
#define GEMMA_I2C_SCL GPIO_NUM_14
#define GEMMA_I2C_SDA GPIO_NUM_15
#define GEMMA_TP_INT GPIO_NUM_38
#define GEMMA_TP_RST GPIO_NUM_9
#define GEMMA_TP_ADDR 0x38

/* ---- Audio. ES7210 7-bit address is the schematic's 0x40.
 * The Waveshare wiki lists the mic ADC on this I2C bus at that address,
 * and board bring-up notes use 0x40 as well. It is still provisional
 * until a boot log shows chip-id register 0x3D == 0x72 (the id Espressif's
 * es7210 driver checks). The firmware probes 0x41-0x43 if 0x40 does not ACK. */
#define GEMMA_ES8311_ADDR 0x18
#define GEMMA_ES7210_ADDR_UNVERIFIED 0x40
#define GEMMA_I2S_MCLK GPIO_NUM_16
#define GEMMA_I2S_BCLK GPIO_NUM_41
#define GEMMA_I2S_LRCK GPIO_NUM_45
#define GEMMA_I2S_DOUT GPIO_NUM_40
#define GEMMA_I2S_DIN GPIO_NUM_42
#define GEMMA_PA_PIN GPIO_NUM_46

/* ---- PMU / RTC / IMU on the same I2C bus. ---- */
#define GEMMA_AXP2101_ADDR 0x34
#define GEMMA_RTC_ADDR 0x51
#define GEMMA_RTC_INT GPIO_NUM_39
#define GEMMA_IMU_ADDR 0x6B
#define GEMMA_IMU_INT GPIO_NUM_21 /* QMI8658 INT1. Not a wake source. */

/* ---- PROVISIONAL pogo signals. EE plan, untested. ----
 * Pan: GPIO18 through the MOTOR pad (NPN open-collector, inverted).
 *      LEDC output invert is required. Add 4.7k from the pad to 3V3.
 *      Fallback pan pin is GPIO43 (UART0 TX). ROM boot logs on that pad,
 *      so it is not the default, and it cannot also be the body-touch input.
 * Tilt: GPIO44 (UART0 RX pad). Console is USB-Serial-JTAG, not UART0.
 * Body touch: GPIO43, off unless GEMMA_BODY_TOUCH_ENABLE is 1.
 * Charge: no GPIO. Poll the AXP2101. USB-C VBUS and pogo VBUS_IN are the
 *      same net, so a tethered demo looks docked until `charge 0`.
 */
#define GEMMA_PIN_PAN GPIO_NUM_18
#define GEMMA_PIN_PAN_INVERT 1
#define GEMMA_PIN_PAN_FALLBACK GPIO_NUM_43
#define GEMMA_PIN_TILT GPIO_NUM_44
#define GEMMA_PIN_BODY_TOUCH GPIO_NUM_43
#ifndef GEMMA_BODY_TOUCH_ENABLE
#define GEMMA_BODY_TOUCH_ENABLE 0
#endif

#if GEMMA_BODY_TOUCH_ENABLE && (GEMMA_PIN_PAN == GEMMA_PIN_BODY_TOUCH)
#error GPIO43 cannot be both the pan fallback and the body-touch input
#endif

/* 6-pin magnetic pogo, outer to inner. GND is the longest pin.
 *  1 GND
 *  2 5V VBUS_IN  (body -> head VBUS pad, AXP2101 charges)
 *  3 GND
 *  4 PAN         (GPIO18 via MOTOR pad)
 *  5 TILT        (GPIO44)
 *  6 TOUCH/spare (GPIO43 only if GEMMA_BODY_TOUCH_ENABLE, else spare)
 */
