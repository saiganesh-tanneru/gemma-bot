---
tags:
  - tasks
  - index
status: active
---

# Tasks

Back to [[00-Index]].

Store feature plans, bug investigations, and multi-step implementation checklists here.

## Active Tasks
- [[Tasks/esp32-s3-emotion-and-solar-port|ESP32-S3 Emotion Engine & Solar Hardware Port]] — Webots/Python Emotion Engine & CAD sync complete; hardware C++ & solar PCB remaining.
- [[Tasks/offline-reminders|Offline-Capable Reminders (Playground First → Full Stack)]] — Persistent SQLite reminders, Playground UI/AMOLED banner, and full-stack offline fallbacks.

## Naming Convention
`short-task-slug.md`

## Note Template
```markdown
---
tags:
  - task
status: planned # planned | in-progress | blocked | done
---

# Task Title

## Goal
Clear outcome and scope.

## Checklist
- [ ] Step 1
- [ ] Step 2

## Notes & Links
- Related: [[Architecture/System-Overview]]
```
