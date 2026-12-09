# Gemma wake state diagram

```mermaid
stateDiagram-v2
  [*] --> BOOT_SLEEP: power on
  BOOT_SLEEP --> STIR: 1 s, not charging
  BOOT_SLEEP --> CHARGING_SLEEP: 1 s, VBUS present
  SLEEP --> STIR: pat / wake word / alarm
  CHARGING_SLEEP --> STIR: pat / wake word / alarm / unplug
  STIR --> FLUTTER: 1.4 s
  FLUTTER --> YAWN: 2.2 s
  YAWN --> LOOK_AROUND: 1.980 s yawn file
  LOOK_AROUND --> FOUND_YOU: 3.4 s
  FOUND_YOU --> IDLE_AWAKE: 3.3 s, not charging
  FOUND_YOU --> CHARGING_SLEEP: 3.3 s, charging latched
  IDLE_AWAKE --> DROWSY: sleep command / energy 0 / 30 min quiet
  IDLE_AWAKE --> CHARGING_SLEEP: plug in
  DROWSY --> CHARGING_SLEEP: plug in
  DROWSY --> SLEEP: yawn file, then bow
  DROWSY --> CHARGING_SLEEP: yawn file, then bow, if charging
  SLEEP --> CHARGING_SLEEP: plug in
  DROWSY --> STIR: pat / wake word / alarm
```

A trigger that lands in STIR, FLUTTER, YAWN, LOOK_AROUND or FOUND_YOU is ignored. Plugging in never enters STIR. Servos detach 20 s after SLEEP or CHARGING_SLEEP and stay detached.

The on-device "Chintu" detector posts that same wake-word trigger, including from CHARGING_SLEEP. Listening does not attach the servos. It is off during the five acts, because the speaker owns the I2S clocks, and a detection that was already queued is ignored. Wi-Fi joins and OTA are also held off for those acts. OTA additionally requires IDLE_AWAKE or DIZZY, and power from VBUS or the charger. Charging-sleep is still sleep, so a docked head does not update until she is awake.
