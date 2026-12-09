---
tags:
  - devlog
  - firmware
date: 2026-12-06
related:
  - "[[00-Index]]"
  - "[[Architecture/ADR-003-on-device-chintu-wifi-ota]]"
---

# ESP32 wake word, BLE Wi-Fi, and OTA

## Context

The ESP32-S3 head firmware had a serial `wake` stub because WakeNet does not ship "Chintu". This session added an on-device detector, phone provisioning, and HTTPS OTA without changing the wordless ritual or the yawn file.

## Findings / Changes

- Wake-word weights are trained by `firmware/gemma-wakes-up/wakeword/train_chintu.py` and committed as `chintu_wake_model.h`. Held-out synthetic clips: 88.6% recall, 0/34 false accepts, threshold 997. Not measured on the ES7210.
- The detector calls `GEMMA_TRIG_WAKE`. Host test `test_radio` checks that path from charging-sleep and the ignored mid-yawn case, plus provisioning backoff and the OTA gate.
- BLE security 1, NimBLE, PoP on serial and on the panel outside the ritual. Station radio stops for the ritual.
- Partition table is two 6 MB OTA slots on the 32 MB GD25Q256E. Built image is about 1.5 MB (75% of a slot free). `esp_https_ota`, sha256 check, rollback until 15 s healthy.
- ES7210 address `0x40` is the schematic/wiki value. The firmware probes `0x40`–`0x43` and logs chip id `0x3D`. Still provisional until that log shows `0x72` on hardware.
- `assets/gemma-baby-yawn.wav` hash is unchanged (`60a2bdd2…`).

## Verification

- `idf.py set-target esp32s3 && idf.py build` succeeded (ESP-IDF v5.5.5).
- `make -C firmware/gemma-wakes-up/host test` passed.
- `host/check_assets.py` passed.
- Repo pytest: voice and reminder tests pass once FastAPI and httpx are installed. `test_webots_proto_matches_fitted_cad_and_controller_autodetects_502x410` fails on unchanged `worlds/gemma_bot.wbt` because it contains `GemaClockDock`. That failure is not from this firmware change.

## Still needs the board

Spoken "Chintu" and the score line, the ESP BLE Provisioning app, a real join, and one manifest update plus a deliberate bad image to see rollback.
