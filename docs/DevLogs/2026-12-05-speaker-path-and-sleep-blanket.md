---
tags:
  - devlog
  - chintu
  - webots
  - speaker
date: 2026-12-05
status: complete
related:
  - "[[DevLogs/2026-12-04-webots-playground-parity]]"
  - "[[Architecture/ADR-002-chintu-webots-playground-parity]]"
  - "[[00-Index]]"
---

# Speaker paths and the sleep blanket

Back to [[DevLogs/README]] | [[00-Index]].

## Speaker warnings
`Speaker.playSound` in Webots R2025a forwards the path through ctypes. A Python `str` given to that C function without a `char*` type is a wide string, so `strlen` stops after the first character. Webots then logs `Invalid URL` for that one-character name and `Impossible to play` on the head speaker. The cues were already real `.wav` files (the yawn is `assets/chintu-baby-yawn.wav`); the path string was what arrived wrong.

Playback now passes an absolute `.wav` path as UTF-8 bytes, with ctypes told the argument is `char*`, and keeps that buffer alive for the call. Procedural cues are still written to temp `.wav` files first. The yawn file is not copied or edited.

`WARNING: Unsupported file type '/v1/models'` comes from Webots' own streaming HTTP server (`WbTcpServer`) when something GETs `/v1/models`. Nothing in this controller requests that path, and it is not a speaker filename. Sarvam URLs were left as they are.

## Sleep blanket
The quilt already existed as `blanket_alpha` for the starry weather show. Sleep frames never set it. Entering sleep (phrase, drowsy bow, charging-sleep, and a plug during the wake) now raises the sheets over 0.8 s and leaves them tucked. Stir pulls them down in the first 0.45 s. Wake act lengths, the yawn file, and the wordless rule are unchanged. The OLED and the playground both draw that field.

## Verification
`.venv/bin/pytest` — 87 passed. The Webots window was not opened on this machine.
