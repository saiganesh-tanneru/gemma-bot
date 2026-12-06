# Rehearsal log — checks (a) to (e)

Timing model: `firmware/gemma-wakes-up/host/test_ritual`, 10 ms steps, seed fixed.
Yawn asset: `assets/gemma-baby-yawn.wav`, 87318 frames, 44100 Hz mono s16, **1.980 s**, sha256 `60a2bdd22163e6edaafb10056d570c3e8ab596134baf4a6f5554d38be91f7b6a`. Not re-trimmed.

Ritual wall time from the first STIR sample to IDLE: **12280 ms**.
That is 1.400 + 2.200 + 1.980 + 3.400 + 3.300. Inside 12.9 s ± 1 s (11.9–13.9). The yawn was not compressed. Cold power-on shows the sleep face for 1000 ms before STIR, and that second is not part of the 12280 ms ritual.

Speech events in every run: **0**. No TTS, no greeting string, no second audio path for the yawn.

| Act | Start (s) | Length (s) | Sound | Tag |
|---|---:|---:|---|---|
| Stir | 0.000 | 1.400 | E5 then G5 chirp, −14 dB | `[BOT: mood=sleepy]` |
| Flutter | 1.400 | 2.200 | none | `[BOT: mood=sleepy, gesture=blink_slow]` |
| Yawn | 3.600 | 1.980 | the wav, in full | `[BOT: mood=sleepy, gesture=yawn]` |
| Look | 5.580 | 3.400 | none | — |
| Found you | 8.980 | 3.300 | none | nod at 0.5 s, `[BOT: mood=content]` at 1.7 s, bond +1 |

Look-around peak servo rate in the model: **214 deg/s**. The score asks for pan −50° → +50° in 0.7 s (smoothstep). That leg is what produces the peak. Average on that leg is about 143 deg/s. The shorter 0° → −50° leg peaks near 107 deg/s. The "~90 deg/s" note and the explicit 0.7 s legs cannot both be met for a 100° move, so the scored 0.7 s was kept. Tilt moves in the wake stay well under 90 deg/s.

## (a) Cold power-on

Model: boot sleep 1000 ms, then the ritual, end `IDLE_AWAKE` at t = 13280 ms from power-on. Bond 1, energy 100, boredom 0, chirp cues 1, yawn cues 1, tags in the order above.

Needs the board: the AMOLED frame, the speaker, and the servo sweep. On USB-C the AXP2101 sees VBUS, which this firmware treats as docked, so a tethered board stays in charging-sleep unless the console says `charge 0` (or the head is on the cell with no VBUS).

## (b) Pat from ordinary sleep

Model: from `SLEEP`, `pat` enters `STIR` in the same call (0 ms, inside the 200 ms limit) and plays the chirp. A pat during `YAWN` increments the ignored count and the ritual still ends with a single yawn cue and bond +1.

Needs the board: FT3168 touch-down on the glass.

## (c) Wake from charging-sleep

Model, all three, from `CHARGING_SLEEP`:

- `pat` → `STIR`
- `wake` (the wake-word stub) → `STIR`
- `charge 0` (unplug) → `STIR`

`clap` while asleep does not leave charging-sleep. A wake that starts while the charge flag is still set returns to charging-sleep at the end, bond still +1, no extra chirp from the plug itself.

Needs the board: a real undock (VBUS falling for ≥ 100 ms) versus the serial hook. USB-C and the pogo VBUS pin are the same net, so a laptop cable looks like the dock.

## (d) Plug in while awake or drowsy

Model: `charge 1` from `IDLE_AWAKE` goes straight to `CHARGING_SLEEP`. Yawn cues and chirp cues do not increase. Speech stays 0. The same plug during `YAWN` does not restart the ritual; when Found You ends she enters charging-sleep and the bond from that wake stays +1. Plug during drowsy cuts the descent and does not start STIR.

Needs the board: 5 V on the VBUS pad from the body, and a listen to confirm the speaker stays quiet.

## (e) Down to drowsy, then sleep

Model: `sleep` from idle enters `DROWSY` (5180 ms: 1.2 s blink, 1.980 s yawn file, 2.0 s bow to −12°). End state `SLEEP` if not charging, `CHARGING_SLEEP` if charging. One extra yawn cue, speech 0. Servos read detached at 20 s after sleep entry and still detached 10 s after that (30 s after she sleeps).

Three wakes in a row (cold, pat, alarm), with the drowsy path between them, finished at bond 3 and 0 speech events. Yawn cues were 5: three ritual yawns plus two solo drowsy yawns. All of them are the wav cue, not a synthesised yawn.

Needs the board: an ear at arm's length 30 s after sleep, to confirm the PWM pins are quiet. The model only knows the detach flag.

## Wake word, provisioning, OTA

Host model, `firmware/gemma-wakes-up/host/test_radio`:

- The saved "Chintu" clip scores at or above the shipped threshold. The "gemma" clip does not. Threshold 0 fires on the Chintu clip. Threshold 1001 does not.
- Feeding that detection into `GEMMA_TRIG_WAKE` from `CHARGING_SLEEP` enters `STIR` with zero speech events, and the same trigger during `YAWN` increments the ignored count and leaves the act running. Docked, the ritual still ends in charging-sleep.
- Unprovisioned stays in advertising and does not join. Credentials request one join. The ritual flag suppresses the join and, if she was online, schedules the rejoin for after the ritual. Failures back off 1 s, 2 s, then up to 60 s. `wifi reset` returns to advertising.
- OTA is allowed only for `IDLE_AWAKE` and `DIZZY` when power is present. Boot, sleep, charging-sleep, drowsy, and every ritual act are refused, including when VBUS is present. Battery idle is refused. `charge 0` does not clear a real VBUS sample. A manifest must be https and carry a 64-digit sha256. `1.2.9` is older than `1.2.10`. An image is healthy only after 15 s with init ok and no fault.

Needs the board: an ES7210 capture (address and chip id in the boot log), a spoken "Chintu" and the score line, the ESP BLE Provisioning app against the printed pop, a real join, and a manifest fetch plus rollback. The host never opens a socket and never hears the mics.

## Not claimed

No phone photo of the panel, no listener on the ES8311, no servo current measurement, no over-the-air update on hardware. Face PNGs in `docs/previews/` are the host rasteriser of the designer's table, clipped to the r=114 rounded panel. The wake-word scores above are on synthetic clips, not on the watch microphones.
