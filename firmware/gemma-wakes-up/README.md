# Gemma Wakes Up — ESP32-S3 head firmware

Wordless 5-act wake for the Waveshare **ESP32-S3-Touch-AMOLED-2.06** (ESP32-S3R8). One ritual for cold start, charging-sleep and wake. No greeting, no spoken line, no TTS.

The yawn is `assets/gemma-baby-yawn.wav` (1.980 s, 44.1 kHz mono, sha256 `60a2bdd22163e6edaafb10056d570c3e8ab596134baf4a6f5554d38be91f7b6a`). Act 3 is that long. Later acts keep their scored lengths, so the ritual is **12.280 s**.

| Act | From | Length | Face |
|---|---:|---:|---|
| 0 sleep | before the ritual | loops | closed eyes, Z, `#006066`, panel `0x51` ≤ `0x66` |
| 1 stir | 0.000 s | 1.400 s | left eye first, then the right |
| 2 flutter | 1.400 s | 2.200 s | heights 19 → 48 → 26 → 61 → 35 → 70, right eye ~60 ms behind |
| 3 yawn | 3.600 s | 1.980 s | mouth 115×90, the wav, no synth |
| 4 look | 5.580 s | 3.400 s | eyes lead the pan by 150 ms |
| 5 found you | 8.980 s | 3.300 s | arcs 0.5 s, heart fades inside 1.2 s, then idle |

Cold power-on holds the sleep face for 1 s, homes the head, then runs the ritual if she is not charging. A trigger during the five acts is ignored. Plugging in never starts the ritual. Servos detach 20 s after sleep.

State diagram: [docs/state-diagram.md](docs/state-diagram.md). Rehearsal numbers: [docs/rehearsal-log.md](docs/rehearsal-log.md). Face stills: [docs/previews/](docs/previews/).

## Flash over USB-C

Production units are pre-flashed. A demo board is built and flashed on the USB-C port (native USB, GPIO19/20). This tree was built with **ESP-IDF v5.5.5**.

```bash
cd firmware/gemma-wakes-up
. "$HOME/esp/esp-idf/export.sh"    # or your IDF 5.5 export
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

The console is USB Serial/JTAG, not UART0, because GPIO43/44 are the provisional pogo pads. If the port never shows up, hold BOOT, tap RESET (or re-plug USB-C), and release BOOT so the ROM download mode enumerates. `idf.py monitor` exits with Ctrl-].

Flash size in `sdkconfig.defaults` is **32 MB QIO**, matching the schematic GD25Q256E. Waveshare's LVGL example still says 16 MB. PSRAM is octal, 8 MB, on the ESP32-S3R8.

## Serial hooks

| Line | Effect |
|---|---|
| `pat` | Screen pat. From sleep this is the ritual. From idle it is the pet. |
| `wake` | **Stub** for the wake word "Hey Gemma". WakeNet does not ship that phrase; nothing is streamed. |
| `alarm` | Alarm hook. GPIO39 (PCF85063 INT, active low) does the same when the RTC flag is set. |
| `sleep` | "Go to sleep": drowsy, the yawn file, then a bow. |
| `clap` | Awake-only flinch. Does not wake her. |
| `body` | Optional pogo touch. Off unless `GEMMA_BODY_TOUCH_ENABLE` is 1. |
| `charge 0` | Force not-charging. Bypasses the 100 ms debounce so a USB-C session can rehearse a cold wake. |
| `charge 1` | Force charging-sleep. Does not wake her. |
| `charge auto` | Back to the AXP2101 poll. |
| `status` | State, charge flag, servo attach, meters. |

Act lines look like `TAG [BOT: mood=sleepy, gesture=yawn]`. `yawn` and `blink_slow` are also in the desk controller's gesture registry.

## Charge, and why USB-C looks docked

`is_charging` is true when the AXP2101 reports `isVbusIn()` or `isCharging()`, debounced 100 ms. Registers only: STATUS1 `0x00` bit 5 (VBUS good) and STATUS2 `0x01` (bit 3 clear and VBUS good = VBUS in; bits 7:5 == 1 = charging). Same bits as XPowersLib. No voltage and no percentage.

The AXP2101 IRQ pin is not wired to the ESP32, so this is a poll. USB-C VBUS and pogo pin 2 are the **same net**. A board powered from a laptop looks docked and stays in charging-sleep until `charge 0`, or until it runs from the cell with VBUS absent.

## Pins

Onboard nets are from the [Waveshare wiki](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-2.06), the [schematic PDF](https://files.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-2.06/ESP32-S3-Touch-AMOLED-2.06.pdf), and the [demo repo](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.06) (`pin_config.h`, the factory BSP header, `08_ES8311`). The pogo columns are the electronics plan of 2026-12-03 and are **not tested on hardware**. Change them only in `main/board_pins.h`.

| Function | Pin | Notes |
|---|---|---|
| CO5300 QSPI D0–D3, CLK, CS, RST, TE | 4, 5, 6, 7, 11, 12, 8, 13 | 410×502. Column offset 0x16. |
| FT3168 touch `0x38` | SCL 14, SDA 15, INT 38, RST 9 | This is the head pat. |
| ES8311 `0x18` | MCLK 16, BCLK 41, LRCK 45, DOUT 40, DIN 42 | Yawn and chirp out. |
| NS4150B amp | GPIO46 high while audio plays | 10 kΩ pulldown on the board. |
| ES7210 mic ADC | I2C, schematic says `0x40` | Address not verified. Unused. |
| AXP2101 `0x34` | I2C 14/15 | Charge poll. IRQ not routed. |
| PCF85063 `0x51` | INT GPIO39 | Alarm. |
| QMI8658 `0x6B` | INT GPIO21 | Not a wake source. |
| Pan PWM | **GPIO18**, LEDC inverted | MOTOR pad, open-collector. Needs 4.7 kΩ to 3V3. Fallback GPIO43. |
| Tilt PWM | **GPIO44** | RXD pad. 50 Hz, centre 1.5 ms. |
| Body touch | **GPIO43**, off by default | ROM boot text prints here. |

Do not use GPIO19/20 (USB flashing) or GPIO26–37 (flash and octal PSRAM). GPIO47/48 have no net.

Servos are powered from the body's 5 V. Only the PWM wires cross the pogo.

Pogo, outer to inner. Pin 1 is the longest GND.

1. GND
2. 5 V VBUS_IN (into the head's VBUS pad, so the AXP2101 charges)
3. GND
4. PAN (GPIO18 via the MOTOR pad)
5. TILT (GPIO44)
6. TOUCH / spare (GPIO43 only if body touch is enabled)

## Face

The seven states use the designer's 410×502 table. Scale S = 410/128 = 3.203125. The face box is 410×205 at (0, 149). Eye centres are (128, 239) and (282, 239). Every pixel is clipped to the r=114 rounded panel. Sleep is `#006066` at no more than 40% panel brightness, with a ±3 px breath. Idle eyes drift ±3 px. The heart fades inside 1.2 s. Z and the heart sit in the top margin.

## Host checks

```bash
make -C firmware/gemma-wakes-up/host test
make -C firmware/gemma-wakes-up/host previews
python3 firmware/gemma-wakes-up/host/check_assets.py
```

The timing model covers the ritual, the ignored mid-yawn pat, charging-sleep, unplug, bond, the drowsy path, and servo detach. It does not hear the speaker or see the panel. Those need the board. What the model measured, and what it cannot, is in the rehearsal log.
