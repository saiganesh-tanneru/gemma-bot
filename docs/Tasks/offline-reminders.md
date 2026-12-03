---
tags:
  - task
  - reminders
  - offline
  - chintu
status: done
updated: 2026-11-28
---

# Offline-Capable Reminders (Playground First → Full Stack)

Back to [[Tasks/README]] | Related: [[Architecture/System-Overview]], [[DevLogs/2026-11-28-offline-reminders]]

## Goal
Implement persistent wall-clock reminders with full offline fallbacks, starting in `controllers/chintu_controller/` (Face Playground + Webots) and extending across `intent_parser.py`, `ai_assistant.py`, `gemma_bot_controller`, `voice_server/`, `gemma_talk_bridge.py`, and `voice_client/`.

## Checklist
- [x] Build shared zero-dependency `reminders/` package (`store.py`, `parser.py`, `scheduler.py`)
- [x] Integrate persistent reminders, `reminder_chime` SFX, AMOLED banner, `/reminders` HTTP routes, and UI card into `controllers/chintu_controller/` & `playground.html`
- [x] Add `reminder_*` intent schema + offline keyword/CLI fallback in `intent_parser.py` & `ai_assistant.py`
- [x] Add `/reminders` routes, scheduler polling, and Linux `espeak-ng` offline TTS fallback in `controllers/gemma_bot_controller/`
- [x] Add pre-LLM offline reminder routing, runtime STT/TTS/LLM offline fallbacks, and proactive reminder push across `voice_server/`, `gemma_talk_bridge.py`, and `voice_client/`
- [x] Verify with `tests/test_chintu_reminders.py` and `tests/test_reminders_fullstack.py`
