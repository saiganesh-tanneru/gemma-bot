"""Stage 1 verification tests for offline reminders & Chintu Face Playground integration."""

from datetime import datetime
import json
from pathlib import Path
import sys
import urllib.request

import pytest

REPO_ROOT = Path(__file__).resolve().parent.parent
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from controllers.chintu_controller.audio_cues import NullAudioCuePlayer, synthesize_sfx_wav
from controllers.chintu_controller.face_renderer import FaceRenderer, RecordingDisplayTarget
from controllers.chintu_controller.hardware import LocalWakeWordDetector
from controllers.chintu_controller.run_playground import StandalonePlaygroundRuntime
from controllers.chintu_controller.server import CHINTU_COMMAND_QUEUE, CHINTU_STATUS, start_chintu_server
from controllers.chintu_controller.wake_engine import ChintuState, ChintuStateMachine
from reminders import ReminderScheduler, ReminderStore, parse_reminder_command


def _run_until_idle(machine: ChintuStateMachine, max_seconds: float = 20.0, dt: float = 0.02):
    for _ in range(int(round(max_seconds / dt))):
        machine.step(dt)
        if machine.state == ChintuState.IDLE_AWAKE:
            return
    raise AssertionError(f"Did not reach IDLE_AWAKE within {max_seconds}s")


def test_offline_reminder_parser_english_and_tanglish():
    fixed_now = datetime(2026, 11, 28, 11, 0, 0).astimezone()

    p1 = parse_reminder_command("remind me in 15 minutes to drink water", now_dt=fixed_now)
    assert p1 is not None
    assert p1["action"] == "reminder_create"
    assert p1["title"] == "drink water"
    assert p1["due_at"] == pytest.approx(fixed_now.timestamp() + 900, abs=1.0)

    # Past clock time today rolls over to tomorrow
    p2 = parse_reminder_command("remind me at 9am to take vitamins", now_dt=fixed_now)
    assert p2 is not None
    assert p2["action"] == "reminder_create"
    assert p2["title"] == "take vitamins"
    due_dt = datetime.fromtimestamp(p2["due_at"], tz=fixed_now.tzinfo)
    assert due_dt.day == 29 and due_dt.hour == 9 and due_dt.minute == 0

    # Recurring daily
    p3 = parse_reminder_command("set a reminder every day at 8:30 pm to stretch", now_dt=fixed_now)
    assert p3 is not None
    assert p3["recurrence"] == "daily"
    assert p3["title"] == "stretch"

    # Tanglish relative
    p4 = parse_reminder_command("nannu 10 nimishallo check tea gurthu chey", now_dt=fixed_now)
    assert p4 is not None
    assert p4["action"] == "reminder_create"
    assert p4["due_at"] == pytest.approx(fixed_now.timestamp() + 600, abs=1.0)

    # Management commands
    assert parse_reminder_command("what are my reminders", now_dt=fixed_now)["action"] == "reminder_list"
    assert parse_reminder_command("snooze 10 minutes", now_dt=fixed_now)["delay_s"] == 600.0
    assert parse_reminder_command("dismiss reminder", now_dt=fixed_now)["action"] == "reminder_dismiss"
    c = parse_reminder_command("cancel the drink water reminder", now_dt=fixed_now)
    assert c["action"] == "reminder_cancel" and "drink water" in c["query"].lower()
    c2 = parse_reminder_command("cancel my drink water reminder", now_dt=fixed_now)
    assert c2["action"] == "reminder_cancel" and c2["query"].lower() == "drink water"

    # Generic untitled reminder produces natural phrasing
    p5 = parse_reminder_command("remind me in 5 minutes", now_dt=fixed_now)
    assert p5 is not None and p5["title"] == "Reminder"
    assert "to Reminder" not in p5["speech"]

    # LocalWakeWordDetector integration
    assert LocalWakeWordDetector.classify_text("remind me in 5s to stretch") == "reminder_create"
    assert LocalWakeWordDetector.classify_text("list reminders") == "reminder_list"


def test_sqlite_persistence_and_recurring_rollover(tmp_path):
    db_file = tmp_path / "reminders.db"
    now = 1_700_000_000.0

    store1 = ReminderStore(db_path=db_file)
    rec = store1.create("Standup", due_at=now + 30.0, recurrence="daily", source="playground", now_ts=now)
    store1.close()

    # Re-open from disk (simulating offline restart)
    store2 = ReminderStore(db_path=db_file)
    loaded = store2.get(rec.id)
    assert loaded is not None
    assert loaded.title == "Standup"
    assert loaded.recurrence == "daily"

    assert store2.due_reminders(now_ts=now + 10.0) == []
    due = store2.due_reminders(now_ts=now + 31.0)
    assert [r.id for r in due] == [rec.id]

    store2.mark_ringing(rec.id, now_ts=now + 31.0)
    dismissed = store2.dismiss(rec.id, now_ts=now + 32.0)
    assert dismissed is not None
    assert dismissed.status == "pending"
    assert dismissed.due_at > now + 80000.0
    store2.close()


def test_chintu_reminder_wakes_from_sleep_renders_banner_and_head_touch_dismisses(tmp_path):
    fake_now = [1_700_000_000.0]
    store = ReminderStore(db_path=tmp_path / "chintu.db")
    scheduler = ReminderScheduler(store=store, now_fn=lambda: fake_now[0], poll_interval_s=0.0)
    audio = NullAudioCuePlayer()
    machine = ChintuStateMachine(audio_player=audio, cold_startup=False, reminder_scheduler=scheduler)

    # Create reminder while SLEEPing
    assert machine.trigger_wake_phrase("remind me in 5 seconds to drink water") is True
    assert machine.state == ChintuState.SLEEP

    # Advance wall clock past due time -> wakes Chintu with bell, strictly 2 wake cues during ritual
    fake_now[0] += 6.0
    f_stir = machine.step(0.05)
    assert machine.state == ChintuState.STIR
    assert f_stir.bell_alpha == 1.0

    _run_until_idle(machine)
    # After reaching IDLE_AWAKE, pending wake reminder triggers ringing banner + chime
    f_ring = machine.step(0.05)
    assert f_ring.reminder_ringing is True
    assert f_ring.reminder_label == "drink water"
    assert f_ring.bell_alpha == 1.0
    assert any(e.cue_name == "reaction_reminder_chime" for e in audio.events)

    # Render to 410x502 AMOLED target and ensure 'S'/'s' glyphs are distinct from '5'
    from controllers.chintu_controller.face_renderer import _PIXEL_FONT_3X5
    assert _PIXEL_FONT_3X5["S"] != _PIXEL_FONT_3X5["5"]
    assert _PIXEL_FONT_3X5["s"] != _PIXEL_FONT_3X5["5"]
    target = RecordingDisplayTarget()
    renderer = FaceRenderer(target=target, disp_w=410, disp_h=502)
    renderer.render(f_ring)
    assert len(target.ops) > 10

    # Rapid tap snoozes active reminder; single tap dismisses
    assert machine.trigger_tap(is_rapid=True) is True
    f_snoozed = machine.step(0.05)
    assert f_snoozed.reminder_ringing is False
    assert store.list()[0].status == "snoozed"

    # Trigger again when clock advances 5 minutes, then single-tap dismisses
    fake_now[0] += 301.0
    f_ring2 = machine.step(0.05)
    assert f_ring2.reminder_ringing is True
    assert machine.trigger_tap(is_rapid=False) is True
    f_done = machine.step(0.05)
    assert f_done.reminder_ringing is False
    assert store.list() == []
    store.close()


def test_playground_http_reminders_crud_and_sfx(tmp_path):
    CHINTU_COMMAND_QUEUE.queue.clear()
    fake_now = [1_700_000_000.0]
    store = ReminderStore(db_path=tmp_path / "pg.db")
    scheduler = ReminderScheduler(store=store, now_fn=lambda: fake_now[0], poll_interval_s=0.0)
    rt = StandalonePlaygroundRuntime(start_server=False, audio_player=NullAudioCuePlayer(), cold_startup=False)
    rt.machine.reminder_scheduler = scheduler

    from controllers.chintu_controller.server import set_active_reminder_scheduler
    set_active_reminder_scheduler(scheduler)

    srv = start_chintu_server(port=0, host="127.0.0.1")
    assert srv is not None
    port = srv.server_address[1]
    try:
        # Create via POST /reminders
        req = urllib.request.Request(
            f"http://127.0.0.1:{port}/reminders",
            data=json.dumps({"title": "Take break", "in_s": 5}).encode("utf-8"),
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=2.0) as resp:
            assert resp.status == 201
            created = json.loads(resp.read().decode("utf-8"))
        rid = created["reminder"]["id"]
        assert created["reminder"]["title"] == "Take break"

        # Verify SFX endpoint for reminder_chime
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/assets/sfx/reminder_chime.wav", timeout=2.0) as resp:
            assert resp.status == 200
            wav_data = resp.read()
        assert wav_data[:4] == b"RIFF"
        assert len(synthesize_sfx_wav("reminder_chime")) > 100

        # Step Playground runtime -> due triggers ringing in CHINTU_STATUS
        fake_now[0] += 6.0
        rt.machine.trigger_tap()
        _run_until_idle(rt.machine)
        rt.step_once()
        assert CHINTU_STATUS["active_reminder"] is not None
        assert CHINTU_STATUS["frame"]["reminder_ringing"] is True

        # Dismiss via PATCH /reminders/<id>
        patch_req = urllib.request.Request(
            f"http://127.0.0.1:{port}/reminders/{rid}",
            data=json.dumps({"action": "dismiss"}).encode("utf-8"),
            headers={"Content-Type": "application/json"},
            method="PATCH",
        )
        with urllib.request.urlopen(patch_req, timeout=2.0) as resp:
            assert resp.status == 200
        rt.step_once()
        assert CHINTU_STATUS["active_reminder"] is None
        assert CHINTU_STATUS["frame"]["reminder_ringing"] is False
    finally:
        srv.shutdown()
        srv.server_close()
        set_active_reminder_scheduler(None)
        store.close()
