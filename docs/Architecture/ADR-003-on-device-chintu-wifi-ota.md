---
tags:
  - adr
  - architecture
  - firmware
  - wake-word
date: 2026-12-06
status: accepted
related:
  - "[[00-Index]]"
  - "[[Architecture/System-Overview]]"
  - "[[DevLogs/2026-12-06-esp32-wake-wifi-ota]]"
---

# ADR-003: On-device "Chintu", BLE Wi-Fi, and gated OTA

Back to [[00-Index]] | [[Architecture/System-Overview]]

The head firmware in `firmware/gemma-wakes-up/` keeps the wordless wake ritual. Three production paths were added beside it.

## Decisions

### 1. Wake word engine

- The name is **Chintu**, one word. WakeNet does not ship it, and Espressif custom WakeNet training is a paid service.
- microWakeWord (the ESPHome TFLite Micro streaming model) was not used. Its trainer wants a TensorFlow desktop run and background corpora this repo does not vendor, and a graph we could not score on the host would be a placeholder.
- The on-device engine is a small streaming net in `components/gemma_logic/wakeword.c`: 16 kHz, 16 ms frames, 16 mean-removed log bands, deltas, 24-unit ReLU. The same C runs in the host test and on the ESP32-S3. Weights come from `wakeword/train_chintu.py` (espeak-ng, including Hindi, Telugu, and Tamil, plus a vowel synthesizer).
- A detection calls `GEMMA_TRIG_WAKE`, the same trigger as the serial `wake` command. Charging-sleep therefore starts the ritual and, if still docked, returns to charging-sleep. A detection during the five acts is ignored. Listening is off during those acts because playback keeps the I2S clocks at 44.1 kHz for the untouched yawn file. Samples are not sent off the board.
- The threshold is an integer 0–1000 in NVS (`wake threshold`). The shipped default is 997. Accuracy on the ES7210 is unmeasured.

### 2. Wi-Fi provisioning

- ESP-IDF `wifi_provisioning` over BLE, security 1 (X25519 + proof of possession + AES-CTR), which the free ESP BLE Provisioning app speaks.
- The BLE name is `PROV_` plus the last three MAC bytes. The proof of possession is six hex digits from a xor of the MAC halves, printed on serial and drawn on the panel only while advertising and not in the ritual.
- Credentials stay in the IDF NVS wifi namespace. Reconnect backs off from 1 s to 60 s. `wifi reset` clears them and reboots.
- The station is stopped for boot sleep and the wake ritual. BLE advertising may remain.

### 3. OTA

- The module is an ESP32-S3R8 (8 MB octal PSRAM). The board flash is the schematic GD25Q256E, 32 MB. `partitions.csv` has `otadata` and two 6 MB app slots. The image is about 1.5 MB, yawn included, with about 75% of each slot free.
- Updates use `esp_https_ota` and the certificate bundle. The manifest is JSON with `version`, an https `url`, and a 64-digit `sha256` of the `.bin`. The image header version and project name must match. The sha256 is checked before `esp_https_ota_finish`, stored in NVS, and checked again on the pending-verify boot.
- The new image is marked valid only after 15 s of the face loop with the display buffer allocated. Otherwise the bootloader rolls back.
- OTA is allowed only in `IDLE_AWAKE` or `DIZZY` while VBUS or the charger bit is present. The ritual, sleep, charging-sleep, drowsy, boot, and battery are refused. `charge 0` does not hide a real VBUS sample, which is how a USB-powered board can be awake and "on power" at the same time. The dock's normal charging-sleep does not update.

## Consequences

- Host tests in `firmware/gemma-wakes-up/host/test_radio.c` lock the trigger path, the provisioning backoff, and the OTA gate. They do not hear the mics or join a network.
- The ES7210 address `0x40` matches the schematic and the Waveshare wiki and is still provisional until a boot log shows chip id `0x72`.
- Sarvam, TTS, and the ritual timings are unchanged. Heavy speech stays off this chip.
