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

Three things sit beside that ritual and do not change it. She can hear the name **Chintu** on the board (nothing is uploaded). A phone can store Wi-Fi with Espressif's BLE provisioning app. An update can be pulled over HTTPS only while she is awake and powered from the dock or USB.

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

Flash size in `sdkconfig.defaults` is **32 MB**, matching the schematic GD25Q256E (the ESP32-S3R8 brings 8 MB octal PSRAM; the flash is the external chip). Waveshare's LVGL example still says 16 MB. The table in `partitions.csv` is two 6 MB OTA slots plus `otadata`, not the old 4 MB factory slot. `idf.py flash` writes the first slot. The ROM boot header stays in the mode ESP-IDF selects so the ROM can start; QIO is the configured mode after that.

## Serial hooks

| Line | Effect |
|---|---|
| `pat` | Screen pat. From sleep this is the ritual. From idle it is the pet. |
| `wake` | Same trigger the on-device "Chintu" detector uses. Kept as a serial test command. |
| `wake threshold` | Print the detect threshold, 0–1000. |
| `wake threshold 900` | Save a new threshold in NVS. |
| `wifi status` | Provisioning state, IP, proof of possession, BLE name. |
| `wifi reset` | Forget the network and reboot into BLE provisioning. |
| `ota check` | Read the manifest. Refused unless she is awake and on power. |
| `ota now` | Download a newer image, same gate. |
| `ota url https://…` | Save the manifest URL (https only). |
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
| ES7210 mic ADC | I2C, schematic and wiki say `0x40` | Probes `0x40`–`0x43`. Chip id `0x3D == 0x72` is the check; until a boot log shows that, the address and the init table are provisional. |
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

The timing model covers the ritual, the ignored mid-yawn pat, charging-sleep, unplug, bond, the drowsy path, and servo detach. `test_radio` covers the Chintu clip against the saved threshold, the same wake trigger from charging-sleep, a mid-yawn detection that is ignored, BLE provisioning backoff, and the OTA gate. It does not hear the speaker, the mics, or the radio. Those need the board. What the model measured, and what it cannot, is in the rehearsal log.

## Wake word "Chintu"

WakeNet does not ship this word, and Espressif's custom WakeNet training is a paid service. The detector on the chip is a small streaming network (16 kHz, 16 ms frames, 24-unit hidden layer) trained in `wakeword/train_chintu.py`. The same C code runs in the host test and on the ESP32. Samples never leave the board: there is no upload path.

The shipped weights were trained on espeak-ng (US, British, Scottish, Caribbean, Hindi, Telugu, Tamil, and female variants of those) plus a small vowel synthesizer, with noise and level changes. Piper is supported by the script when a voice model is installed; this training run did not have Piper. Held-out clips the trainer did not fit: **88.6%** of "Chintu" clips detected, **0 of 34** other clips. That is not a measurement on the ES7210 or in a room. A person saying the name into these mics will often score lower. The default threshold is **997 / 1000**, which is strict on purpose.

On the board:

1. Flash, then `idf.py -p /dev/ttyACM0 monitor`.
2. On USB-C she stays in charging-sleep. Say "Chintu" close to the two mics.
3. A hit prints `wake detect score N thr 997` and starts the ritual. Because she is still charging, the ritual ends back in charging-sleep. `status` shows the bond went up by 1 and `speech` stays 0.
4. If nothing prints, look for `wake level score …`. Lower the bar with `wake threshold 850` (saved in NVS) and try again. Raise it if other words wake her.
5. `wake` still forces the same trigger with no microphone.
6. Say it again during the yawn. The line may still print, and `status` shows the trigger ignored. The ritual is not restarted.
7. The boot log names the ES7210 address and chip id. `0x72` in register `0x3D` means the id matches Espressif's driver. Anything else is marked provisional.

Retrain notes: [wakeword/README.md](wakeword/README.md).

## Wi-Fi from a phone

First boot (and every boot after `wifi reset`) prints a line like:

```text
wifi name PROV_A1B2C3 security 1 pop 4f2a91
ESP BLE Provisioning: BLE, Security 1, proof of possession 4f2a91
```

The screen shows `POP:4F2A91` in the top margin while she is advertising and not in the ritual. The BLE name is `PROV_` plus the last three MAC bytes. The proof of possession is not that suffix; it is six hex digits from the MAC, so it is not written in the advertisement.

1. Install Espressif's free **ESP BLE Provisioning** app.
2. Scan, choose `PROV_…`, security **1**, and type the pop exactly as printed (lowercase).
3. Pick the 2.4 GHz network and enter its password. The password is not printed on the serial log.
4. `wifi status` should show `ONLINE`, an IP, and an RSSI. Credentials stay in NVS. The next boot reconnects on its own.
5. If the join fails, the wait doubles from 1 s up to 60 s. `wifi reset` erases the credentials and reboots into advertising.

The station is stopped for the whole wake ritual and for the one second of boot sleep, so the ritual does not share the radio with a join. BLE advertising can stay up. Plugging in does not start the ritual.

## OTA

Flash is the schematic **GD25Q256E, 32 MB**. The app is about **1.5 MB** (the yawn wav is inside it). The partition table has two **6 MB** OTA slots (`ota_0`, `ota_1`) plus `otadata`. About 75% of each slot is free. There is no factory slot: `idf.py flash` writes `ota_0` and an initial `otadata`.

Rollback is on. A new image stays `pending verify` until the face loop has been alive for **15 s** with the display buffer allocated. Only then is it marked valid. A crash or a sha256 mismatch before that rolls back to the previous slot. The expected sha256 is stored in NVS before the reboot and checked against the running partition on the way up.

She updates only when `gemma_ota_allowed` is true: state is `IDLE_AWAKE` or `DIZZY`, and power is present (VBUS or the charger bit). The ritual, boot sleep, ordinary sleep, charging-sleep, drowsy, and battery are refused. `charge 0` does not hide a real VBUS from this check, so a USB cable still counts as power after that rehearsal hook.

On USB-C she boots into charging-sleep, and a wake while the charge flag is still set returns her there. To be awake and powered at the same time:

1. `charge 0` (the state machine treats this as unplug and runs the ritual; the cable is still supplying VBUS).
2. Wait until `status` says `IDLE_AWAKE`.
3. `ota url https://…/manifest.json`
4. `ota check`, then `ota now` if it reports a newer version.

`ota now` during the ritual, while asleep, or with no VBUS prints `ota refused: …` and does not open a connection.

### Manifest

`ota url` is the JSON document, not the `.bin`. Both URLs must be `https://`. GitHub release assets redirect; the client follows redirects and uses the built-in CA bundle.

```json
{
  "version": "1.1.0",
  "url": "https://github.com/OWNER/REPO/releases/download/v1.1.0/gemma-wakes-up.bin",
  "sha256": "64 lowercase or uppercase hex digits of the .bin"
}
```

`version` is compared numerically with the running app (`1.2.9` is older than `1.2.10`). The image's own version and project name (`gemma-wakes-up`) must match the manifest or the download is aborted. The sha256 is the hash of the `.bin` file.

### Cutting a release

```bash
cd firmware/gemma-wakes-up
# bump PROJECT_VER in CMakeLists.txt
. "$HOME/esp/esp-idf/export.sh"
idf.py set-target esp32s3
idf.py build
sha256sum build/gemma-wakes-up.bin
```

Put `gemma-wakes-up.bin` and a `manifest.json` on the release. Point `ota url` at the manifest. The `url` field inside the manifest points at the `.bin`. Do not send an update while she is in the ritual or on the cell. After the reboot, wait for `ota image marked valid` before unplugging. If that line never comes and she reboots back to the old version, the new image did not stay up for 15 s.
