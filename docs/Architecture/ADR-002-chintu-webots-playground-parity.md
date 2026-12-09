---
tags:
  - architecture
  - adr
  - chintu
  - webots
aliases:
  - ADR-002
status: accepted
updated: 2026-12-04
---

# ADR-002: Chintu Face Playground and the Webots robot share one runtime

Back to [[Architecture/System-Overview]] | [[00-Index]].

## Decision
`controllers/chintu_controller/chintu_controller.py` (the controller on `protos/GemaBotReview.proto`) and `run_playground.py` both drain `CHINTU_COMMAND_QUEUE` through `process_chintu_command_queue`, publish `/status` through `sync_chintu_status`, and choose the pixels with `frame_for_output`. The Webots loop is the one that also calls `FaceRenderer` on `oled_display` and `ServoRig` on `head_yaw` / `head_pitch`.

Storyboard preview buttons send `{preview: "<state>"}`. That flag changes the displayed frame only. `live` clears it. The wake state machine keeps stepping.

Cue audio uses `WebotsSpeakerAudioCuePlayer` when the robot has a `speaker` device. The yawn playback path is `assets/chintu-baby-yawn.wav` itself. Stir, weather, and reminder cues are the existing synthesized WAVs. If the Speaker cannot play, the player falls back to the host tool (`aplay` / `paplay` / `afplay`). `host_audio` in `/status` is true only when one of those outputs is actually available, so the playground page plays the same files in the browser when the machine is silent.

## Wake ritual
Plugging in during `STIR` through `FOUND_YOU` latches charging and does not restart the ritual, play a new cue, or speak. When Found You ends she bows into `CHARGING_SLEEP`. Unplugging before that clears the latch. A wake that *started* while she was already charging still finishes in `IDLE_AWAKE`. Plugging in during `DROWSY` cuts that descent and enters charging-sleep. Charging never starts the ritual. Servos still detach 20 s after sleep.

## Device
`Speaker { name "speaker" }` sits in the head of `GemaBotReview`, so both `worlds/gemma_bot.wbt` and `worlds/gemabot_review_plan.wbt` get it.
