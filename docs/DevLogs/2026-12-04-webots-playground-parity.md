---
tags:
  - devlog
  - chintu
  - webots
  - playground
date: 2026-12-04
status: complete
related:
  - "[[Architecture/ADR-002-chintu-webots-playground-parity]]"
  - "[[DevLogs/2026-12-04-main-verification-fixes]]"
  - "[[00-Index]]"
---

# Webots matches the Chintu Face Playground

Back to [[DevLogs/README]] | [[00-Index]].

## Context
The Face Playground and the Webots controller already shared `ChintuStateMachine` and the HTTP queue. The 3D robot still missed a few outputs, and a plug during a running wake ritual left her awake.

## What changed
- Preview buttons post `{preview}` and both the OLED and `/status` use `frame_for_output`, so the browser canvas and the 502×410 panel show the same storyboard.
- Weather, reminders, talk, phrases, and the other `/command` buttons were already on the shared queue. The Webots loop renders that frame, moves `head_yaw` / `head_pitch`, and now plays cues on a head `speaker` (host `aplay`/`paplay`/`afplay` if the device rejects the file). The yawn path is the real `assets/chintu-baby-yawn.wav`.
- Keyboard help lists the playground actions, including face previews `0`–`7` and the seven weather keys.
- Charging latched during the five wake acts waits until Found You ends, then enters `CHARGING_SLEEP` with no extra chirp and no TTS. A plug during drowsy cuts that descent. Cold power-on keeps the same reminder scheduler.

## Verification
`tests/test_chintu_webots_parity.py` stubs `controller` and drives `ChintuCompanion`. `.venv/bin/pytest` — 85 passed. The Webots GUI itself was not opened.
