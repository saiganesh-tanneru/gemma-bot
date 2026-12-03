---
tags:
  - devlog
  - reminders
  - offline
  - playground
date: 2026-11-28
status: complete
related:
  - "[[Tasks/offline-reminders]]"
  - "[[Architecture/System-Overview]]"
---

# Offline-Capable Reminders (Playground First & Full Stack)

Back to [[DevLogs/README]] | [[00-Index]]

## Summary
Implemented persistent SQLite-backed wall-clock reminders (`reminders/`) and full-stack offline fallbacks, starting with Chintu's Face Playground (`controllers/chintu_controller/`) and extending across `intent_parser.py`, `ai_assistant.py`, `controllers/gemma_bot_controller/`, `voice_server/`, `gemma_talk_bridge.py`, and `voice_client/`.

## Key Additions
- `reminders/` (`store.py`, `parser.py`, `scheduler.py`):
  - Thread-safe SQLite WAL persistence (`REMINDERS_DB_PATH` in `config.py`), recurrence (`none`, `daily`, `weekdays`, `weekly`, `interval:<sec>`), deterministic English/Tanglish parser, and injectable wall-clock scheduler.
- **Stage 1 — Chintu Playground & Webots (`controllers/chintu_controller/`)**:
  - `audio_cues.py`: Added procedural `reminder_chime` SFX.
  - `face_renderer.py` & `playground.html`: Expanded `3×5` pixel font, added bottom-margin AMOLED reminder pill (`reminder_label`, `reminder_ringing`), **Reminders** UI card, and `localStorage` cache fallback.
  - `wake_engine.py`, `hardware.py`, `server.py`, `runtime_helpers.py`: Wakes from sleep on due reminders, dismisses/snoozes via `head_touch`, and exposes `GET/POST/PATCH/DELETE /reminders`.
- **Stage 2 — Full-Stack Offline Fallbacks**:
  - `intent_parser.py` & `ai_assistant.py`: Added `reminder_*` structured actions, local keyword fallback, and `--reminders` CLI support.
  - `controllers/gemma_bot_controller/`: Added `/reminders` HTTP endpoints, scheduler polling, and `EspeakTTS` Linux offline fallback alongside `MacSayTTS`.
  - `voice_server/` (`session.py`, `main.py`, `stt.py`, `tts.py`, `llm.py`, `directives.py`): Pre-LLM local reminder router, runtime fallback from Sarvam STT/TTS/LLM to local engines/responders, `[REMINDER: ...]` directive stripping, `/api/reminders` endpoints, and proactive `/ws` + `/ws/events` push.
  - `gemma_talk_bridge.py` & `voice_client/`: Added `reminder_due` forwarding and reminder strip in `App.tsx`.
