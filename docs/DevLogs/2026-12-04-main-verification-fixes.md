---
tags:
  - devlog
  - wake-ritual
  - webots
date: 2026-12-04
status: complete
related:
  - "[[Architecture/System-Overview]]"
  - "[[2026-11-27-chintu-wake-ritual]]"
  - "[[2026-11-27-emotion-engine]]"
---

# Main verification fixes

Back to [[DevLogs/README]] | [[00-Index]].

## Context
After the merges of the voice pipeline, review-plan world, Chintu ritual, and ESP32 firmware, `pytest` had one failure and the Chintu cold-boot path broke a wake-ritual rule.

## Findings / Changes
- `ChintuStateMachine` treated every cold boot as a wake, including when `ChargingSensor` was already true and when the charger was plugged in during the 1 s sleep hold. Both paths played the stir chirp and entered the ritual. The hold now stays in `CHARGING_SLEEP` when she is charging at 1 s. Unplug still wakes. Covered by `test_cold_boot_and_plug_in_never_start_the_ritual_while_charging`.
- `worlds/gemma_bot.wbt` instantiated `GemaClockDock` and parked `GemaBotReview` at `z = 0.013` (the dock-pocket seat) plus saved joint velocities. `tests/test_emotion_engine.py` requires the default world to use `GemaBotReview` and not the clock dock. The dock node is gone, the base sits on the desk (`z = 0`), and the viewpoint follows `Chintu`. The clock-dock proto is unchanged. `worlds/gemabot_review_plan.wbt` is the scene whose info text still names a clock dock; it does not instance `GemaClockDock`.

## Verification
- `.venv/bin/pytest`
- Firmware host tests were already green and were not changed.
