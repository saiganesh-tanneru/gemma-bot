---
tags:
  - devlog
  - index
status: active
---

# DevLogs

Back to [[00-Index]].

Store chronological debugging notes, session summaries, and non-obvious implementation findings here.

## Logs
- [[2026-11-27-obsidian-knowledge-base]] — Obsidian vault, agent instructions, and gitignore for local workspace state.
- [[2026-11-27-chintu-freecad-model]] — 4-part FreeCAD parametric model, STEP/STL exports, and Pan/Tilt/CoM CAD verification.
- [[2026-11-27-emotion-engine]] — Reusable MIT Emotion Engine package (`EyeConfig` morphing, weighted roulette, chirps, and controller/intent refactor).
- [[2026-11-27-chintu-weather-playground]] — Live Open-Meteo weather + 7 creative multi-beat animated weather shows in Playground.
- [[2026-11-28-offline-reminders]] — Persistent offline-capable reminders in Chintu Playground and full-stack voice/CLI/controller fallbacks.
- [[2026-12-04-main-verification-fixes]] — Charging no longer starts the Chintu cold-boot ritual, and the default Webots world no longer seats her on the clock dock.
- [[2026-12-04-webots-playground-parity]] — Playground controls drive the Webots robot's screen, head, and speaker, and a plug during the wake ritual settles into charging-sleep.
- [[2026-12-05-speaker-path-and-sleep-blanket]] — Speaker cues use absolute WAV paths, and sleep pulls the sheets up.
- [[2026-12-06-esp32-wake-wifi-ota]] — On-device "Chintu" detector, BLE Wi-Fi provisioning, and gated HTTPS OTA on the ESP32-S3 head.

## Naming Convention
`YYYY-MM-DD-short-topic.md`

## Note Template
```markdown
---
tags:
  - devlog
date: YYYY-MM-DD
related:
  - "[[Architecture/System-Overview]]"
---

# Title

## Context
What problem or feature was worked on.

## Findings / Changes
- Key files touched and why.

## Verification
- Tests or manual checks run.
```
