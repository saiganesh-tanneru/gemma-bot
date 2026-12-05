"""Webots-side parity with the Chintu Face Playground.

The controller module is stubbed the same way as the other Webots tests.
These checks do not open the Webots GUI.
"""

import hashlib
import importlib
import os
import sys
import time
import types
from pathlib import Path
from unittest.mock import MagicMock

import pytest

REPO_ROOT = Path(__file__).resolve().parent.parent
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from controllers.chintu_controller.audio_cues import (
    BABY_YAWN_WAV_PATH,
    SystemAudioCuePlayer,
    WebotsSpeakerAudioCuePlayer,
    create_audio_cue_player,
)
from controllers.chintu_controller.face_renderer import COLOR_EYE_BRIGHT, FaceRenderer, RecordingDisplayTarget
from controllers.chintu_controller.hardware import ChargingSensor
from controllers.chintu_controller.server import (
    CHINTU_COMMAND_QUEUE,
    CHINTU_STATUS,
    set_active_reminder_scheduler,
)
from controllers.chintu_controller.wake_engine import ChintuState, ChintuStateMachine
from controllers.chintu_controller.weather import WeatherService
from reminders import ReminderScheduler, ReminderStore


def _advance(machine: ChintuStateMachine, seconds: float, dt: float = 0.02) -> None:
    steps = max(1, int(round(seconds / dt)))
    for _ in range(steps):
        machine.step(dt)


def _run_until(machine: ChintuStateMachine, state: ChintuState, max_seconds: float = 20.0, dt: float = 0.02) -> None:
    for _ in range(int(round(max_seconds / dt))):
        machine.step(dt)
        if machine.state == state:
            return
    raise AssertionError(f"Did not reach {state.value} within {max_seconds}s (stuck in {machine.state.value})")


def _cue_names(audio) -> list:
    return [event.cue_name for event in audio.events]


def test_plug_during_wake_ritual_settles_into_charging_sleep_without_a_new_cue():
    audio = WebotsSpeakerAudioCuePlayer(_FakeSpeaker())
    sensor = ChargingSensor()
    machine = ChintuStateMachine(audio_player=audio, charging_sensor=sensor, cold_startup=False)
    assert machine.trigger_tap() is True
    _run_until(machine, ChintuState.YAWN)
    _advance(machine, 0.8)
    assert "baby_yawn" in _cue_names(audio)
    before = _cue_names(audio)
    yawn_hash = hashlib.sha256(BABY_YAWN_WAV_PATH.read_bytes()).hexdigest()

    sensor.set_manual_override(True)
    machine.step(0.02)
    assert machine.state == ChintuState.YAWN
    assert machine._charge_latched_in_ritual is True
    assert _cue_names(audio) == before
    assert machine.trigger_tap() is False
    assert machine.trigger_wake_phrase("wake Chintu up") is False
    assert machine.trigger_wake_phrase("hey Chintu") is False
    assert machine.tts_call_count_during_wake == 0

    _run_until(machine, ChintuState.CHARGING_SLEEP)
    assert machine.state == ChintuState.CHARGING_SLEEP
    assert machine.wake_count == 1
    assert machine.meters.bond == pytest.approx(1.0)
    assert _cue_names(audio) == before
    assert machine.tts_call_count_during_wake == 0
    assert machine.servos.attached is True
    assert BABY_YAWN_WAV_PATH in [Path(path) for path in audio.played_paths]
    assert hashlib.sha256(BABY_YAWN_WAV_PATH.read_bytes()).hexdigest() == yawn_hash
    _advance(machine, 20.5)
    assert machine.servos.attached is False
    assert machine.state == ChintuState.CHARGING_SLEEP
    audio.close()
    assert BABY_YAWN_WAV_PATH.is_file()


def test_wake_that_starts_while_already_charging_still_reaches_idle():
    sensor = ChargingSensor()
    sensor.set_manual_override(True)
    machine = ChintuStateMachine(audio_player=WebotsSpeakerAudioCuePlayer(_FakeSpeaker()), charging_sensor=sensor, cold_startup=False)
    assert machine.state == ChintuState.CHARGING_SLEEP
    assert machine.trigger_tap() is True
    _run_until(machine, ChintuState.IDLE_AWAKE)
    assert machine.state == ChintuState.IDLE_AWAKE
    assert sensor.is_charging() is True
    assert machine._charge_latched_in_ritual is False


def test_unplug_during_a_latched_ritual_clears_the_latch_and_finishes_awake():
    sensor = ChargingSensor()
    machine = ChintuStateMachine(audio_player=WebotsSpeakerAudioCuePlayer(_FakeSpeaker()), charging_sensor=sensor, cold_startup=False)
    machine.trigger_tap()
    _run_until(machine, ChintuState.YAWN)
    sensor.set_manual_override(True)
    machine.step(0.02)
    assert machine._charge_latched_in_ritual is True
    sensor.set_manual_override(False)
    machine.step(0.02)
    assert machine._charge_latched_in_ritual is False
    assert machine.state == ChintuState.YAWN
    _run_until(machine, ChintuState.IDLE_AWAKE)
    assert machine.state == ChintuState.IDLE_AWAKE


def test_plug_during_drowsy_cuts_to_charging_sleep_without_a_yawn():
    audio = WebotsSpeakerAudioCuePlayer(_FakeSpeaker())
    sensor = ChargingSensor()
    machine = ChintuStateMachine(audio_player=audio, charging_sensor=sensor, cold_startup=False)
    machine.trigger_tap()
    _run_until(machine, ChintuState.IDLE_AWAKE)
    before = _cue_names(audio)
    assert machine.start_drowsy() is True
    sensor.set_manual_override(True)
    machine.step(0.02)
    assert machine.state == ChintuState.CHARGING_SLEEP
    assert machine.wake_count == 1
    assert _cue_names(audio) == before
    assert machine.tts_call_count_during_wake == 0


def test_landscape_oled_draws_weather_badge_props_and_reminder_pill():
    """The robot panel is 502x410, not the playground's 410x502 canvas."""
    from controllers.chintu_controller.face_renderer import FaceFrameState

    target = RecordingDisplayTarget()
    renderer = FaceRenderer(target=target, disp_w=502, disp_h=410)
    frame = FaceFrameState(
        face_mode="content_idle",
        mood="HAPPY",
        weather_condition="rainy",
        weather_intensity=1.0,
        weather_phase=1.2,
        weather_temp_label="17C",
        umbrella_alpha=1.0,
        reminder_label="Drink water",
        reminder_ringing=True,
        brightness=1.0,
    )
    renderer.render(frame)
    colors = {op[5] for op in target.ops if op[0] == "rect"}
    assert 0xE2E8F0 in colors  # umbrella shaft
    assert COLOR_EYE_BRIGHT in colors or any(op[5] for op in target.ops)
    low_rects = [op for op in target.ops if op[0] == "rect" and op[2] > 360]
    assert low_rects, "reminder pill should sit in the lower margin of the 410-tall panel"


class _FakeSpeaker:
    def __init__(self) -> None:
        self.calls = []

    def playSound(self, left, right, sound, volume, pitch, balance, loop):
        assert left is self and right is self
        assert loop is False
        assert isinstance(sound, str)
        assert os.path.isabs(sound)
        assert os.path.isfile(sound)
        assert sound.lower().endswith((".wav", ".mp3"))
        assert not isinstance(sound, (bytes, bytearray))
        self.calls.append(sound)


def test_speaker_plays_the_real_yawn_file_and_synthesized_cues():
    yawn_hash = hashlib.sha256(BABY_YAWN_WAV_PATH.read_bytes()).hexdigest()
    speaker = _FakeSpeaker()
    player = create_audio_cue_player(enabled=True, speaker=speaker)
    assert isinstance(player, WebotsSpeakerAudioCuePlayer)
    assert player.audible is True
    player.play_baby_yawn()
    player.play_stir_chirp()
    player.play_reaction_chirp("weather_rainy")
    player.play_reaction_chirp("reminder_chime")
    assert Path(speaker.calls[0]) == BABY_YAWN_WAV_PATH
    assert hashlib.sha256(BABY_YAWN_WAV_PATH.read_bytes()).hexdigest() == yawn_hash
    others = [Path(path) for path in speaker.calls[1:]]
    assert all(path != BABY_YAWN_WAV_PATH for path in others)
    for path in others:
        blob = path.read_bytes()
        assert blob[:4] == b"RIFF"
        assert blob != BABY_YAWN_WAV_PATH.read_bytes()
    player.close()
    assert BABY_YAWN_WAV_PATH.is_file()


def test_libcontroller_speaker_receives_the_absolute_yawn_path():
    """When the device tag is available, playback goes to the C API as UTF-8 bytes of the path."""
    import controllers.chintu_controller.audio_cues as cues

    cues._SPEAKER_CTYPES_READY = False
    captured = {}

    class _Fn:
        argtypes = None
        restype = None

        def __call__(self, left, right, sound, volume, pitch, balance, loop):
            captured["left"] = left
            captured["right"] = right
            captured["sound"] = sound
            captured["loop"] = loop

    previous = sys.modules.get("controller")
    previous_wb = sys.modules.get("controller.wb")
    package = types.ModuleType("controller")
    package.__path__ = []
    wb_mod = types.ModuleType("controller.wb")
    wb_mod.wb = types.SimpleNamespace(wb_speaker_play_sound=_Fn())
    sys.modules["controller"] = package
    sys.modules["controller.wb"] = wb_mod
    try:
        speaker = _FakeSpeaker()
        speaker._tag = 7
        player = WebotsSpeakerAudioCuePlayer(speaker)
        player.play_baby_yawn()
        assert captured["left"] == 7 and captured["right"] == 7
        assert captured["loop"] == 0
        heard = captured["sound"]
        assert isinstance(heard, (bytes, bytearray))
        assert heard.decode("utf-8") == str(BABY_YAWN_WAV_PATH.resolve())
        assert os.path.isfile(heard.decode("utf-8"))
        assert speaker.calls == []
    finally:
        cues._SPEAKER_CTYPES_READY = False
        if previous is None:
            sys.modules.pop("controller", None)
        else:
            sys.modules["controller"] = previous
        if previous_wb is None:
            sys.modules.pop("controller.wb", None)
        else:
            sys.modules["controller.wb"] = previous_wb


def test_sleep_blanket_pulls_up_and_is_down_by_the_end_of_stir():
    audio = WebotsSpeakerAudioCuePlayer(_FakeSpeaker())
    sensor = ChargingSensor()
    machine = ChintuStateMachine(audio_player=audio, charging_sensor=sensor, cold_startup=False)
    machine.trigger_tap()
    _run_until(machine, ChintuState.IDLE_AWAKE)
    before = _cue_names(audio)
    assert machine.trigger_wake_phrase("Chintu, go to sleep") is True
    _run_until(machine, ChintuState.SLEEP, max_seconds=12.0)
    early = machine.step(0.05)
    assert early.blanket_alpha == pytest.approx(0.05 / 0.8, abs=0.05)
    _advance(machine, 0.9)
    tucked = machine.step(0.02)
    assert machine.state == ChintuState.SLEEP
    assert tucked.blanket_alpha == 1.0
    assert _cue_names(audio) == before + ["baby_yawn"]
    assert machine.tts_call_count_during_wake == 0

    # Plug-in while awake bows into charging-sleep and tucks the same blanket.
    sensor.set_manual_override(False)
    awake = ChintuStateMachine(audio_player=WebotsSpeakerAudioCuePlayer(_FakeSpeaker()), charging_sensor=sensor, cold_startup=False)
    awake.trigger_tap()
    _run_until(awake, ChintuState.IDLE_AWAKE)
    sensor.set_manual_override(True)
    awake.step(0.02)
    assert awake.state == ChintuState.CHARGING_SLEEP
    rising = awake.step(0.2)
    assert 0.2 < rising.blanket_alpha < 0.6
    _advance(awake, 0.8)
    assert awake.step(0.02).blanket_alpha == 1.0

    # Mid-ritual plug settles into charging-sleep with the sheets coming up, then a wake drops them in Stir.
    ritual = ChintuStateMachine(audio_player=WebotsSpeakerAudioCuePlayer(_FakeSpeaker()), cold_startup=False)
    ritual.trigger_tap()
    _run_until(ritual, ChintuState.YAWN)
    ritual.charging.set_manual_override(True)
    _run_until(ritual, ChintuState.CHARGING_SLEEP)
    assert ritual.step(0.05).blanket_alpha < 0.2
    _advance(ritual, 1.0)
    assert ritual.step(0.02).blanket_alpha == 1.0
    tucked_frame = ritual.step(0.02)
    assert tucked_frame.blanket_alpha == 1.0
    target = RecordingDisplayTarget()
    FaceRenderer(target=target, disp_w=502, disp_h=410).render(tucked_frame)
    # Sleep brightness is 0.40, so the quilt color is scaled before it hits the panel.
    quilt = 0x264659
    b = tucked_frame.brightness
    scaled = (
        (int(((quilt >> 16) & 0xFF) * b) << 16)
        | (int(((quilt >> 8) & 0xFF) * b) << 8)
        | int((quilt & 0xFF) * b)
    )
    assert any(op[0] == "rect" and op[5] == scaled for op in target.ops)

    ritual.charging.set_manual_override(False)
    ritual.step(0.02)
    assert ritual.state == ChintuState.STIR
    opening = ritual.step(0.02)
    assert opening.blanket_alpha > 0.5
    _advance(ritual, 0.5)
    assert ritual.state == ChintuState.STIR
    assert ritual.step(0.02).blanket_alpha == 0.0
    _run_until(ritual, ChintuState.YAWN)
    yawn_frame = ritual.step(0.02)
    assert yawn_frame.blanket_alpha == 0.0
    assert any(event.cue_name == "baby_yawn" and event.file_path and os.path.samefile(event.file_path, BABY_YAWN_WAV_PATH) for event in ritual.audio.events)


def test_system_player_is_not_audible_without_a_host_tool(monkeypatch):
    monkeypatch.setattr("controllers.chintu_controller.audio_cues.shutil.which", lambda _name: None)
    player = SystemAudioCuePlayer()
    assert player.audible is False
    player.play_stir_chirp()
    player.close()


class _RecDisplay:
    def __init__(self) -> None:
        self.color = 0
        self.frames = [[]]

    def getWidth(self):
        return 502

    def getHeight(self):
        return 410

    def setOpacity(self, _alpha):
        return None

    def setColor(self, color):
        self.color = int(color)

    def fillRectangle(self, x, y, w, h):
        if int(x) == 0 and int(y) == 0 and int(w) == 502 and int(h) == 410:
            self.frames.append([])
        self.frames[-1].append((int(x), int(y), int(w), int(h), self.color))

    def drawText(self, _text, _x, _y):
        return None


class _Motor:
    def __init__(self) -> None:
        self.positions = []

    def setPosition(self, position):
        self.positions.append(float(position))

    def setVelocity(self, _velocity):
        return None


class _Keys:
    def __init__(self) -> None:
        self.pending = []

    def enable(self, _timestep):
        return None

    def getKey(self):
        if self.pending:
            return self.pending.pop(0)
        return -1

    def push(self, *keys):
        self.pending.extend(keys)


class _Touch:
    def enable(self, _timestep):
        return None

    def getValue(self):
        return 0.0


def _install_controller_stub(display, yaw, pitch, keys):
    module = types.ModuleType("controller")

    class _Supervisor:
        def getBasicTimeStep(self):
            return 16

        def getDevice(self, name):
            if name == "oled_display":
                return display
            if name == "head_yaw":
                return yaw
            if name == "head_pitch":
                return pitch
            if name == "head_touch":
                return _Touch()
            if name == "speaker":
                return None
            return MagicMock()

        def getKeyboard(self):
            return keys

        def step(self, _timestep):
            return -1

    module.Robot = module.Supervisor = _Supervisor
    module.Keyboard = _Keys
    sys.modules["controller"] = module


def _drain_queue() -> None:
    while not CHINTU_COMMAND_QUEUE.empty():
        CHINTU_COMMAND_QUEUE.get_nowait()


def _step(bot, seconds: float) -> None:
    dt = bot.timestep / 1000.0
    for _ in range(max(1, int(round(seconds / dt)))):
        bot.step_once()


def _step_until(bot, state: ChintuState, max_seconds: float = 20.0) -> None:
    dt = bot.timestep / 1000.0
    for _ in range(int(round(max_seconds / dt))):
        bot.step_once()
        if bot.machine.state == state:
            return
    raise AssertionError(f"Did not reach {state.value} (stuck in {bot.machine.state.value})")


def test_webots_companion_matches_playground_controls():
    _drain_queue()
    display = _RecDisplay()
    yaw = _Motor()
    pitch = _Motor()
    keys = _Keys()
    _install_controller_stub(display, yaw, pitch, keys)
    import controllers.chintu_controller.chintu_controller as cc

    cc = importlib.reload(cc)
    speaker = _FakeSpeaker()
    audio = WebotsSpeakerAudioCuePlayer(speaker)
    yawn_hash = hashlib.sha256(BABY_YAWN_WAV_PATH.read_bytes()).hexdigest()
    try:
        bot = cc.ChintuCompanion(start_server=False, audio_player=audio, cold_startup=True)
        assert bot.disp_w == 502 and bot.disp_h == 410
        assert "sunny" in cc.KEYBOARD_HELP and "[4]" in cc.KEYBOARD_HELP

        _step_until(bot, ChintuState.YAWN)
        _step(bot, 0.8)
        cues_at_plug = _cue_names(audio)
        assert "stir_chirp" in cues_at_plug and "baby_yawn" in cues_at_plug
        assert Path(speaker.calls[-1]) == BABY_YAWN_WAV_PATH

        CHINTU_COMMAND_QUEUE.put({"is_charging": True, "tap": True, "phrase": "wake Chintu up"})
        bot.step_once()
        assert bot.machine.state == ChintuState.YAWN
        assert bot.machine._charge_latched_in_ritual is True
        assert _cue_names(audio) == cues_at_plug
        _step_until(bot, ChintuState.CHARGING_SLEEP)
        assert bot.machine.wake_count == 1
        assert bot.machine.tts_call_count_during_wake == 0
        assert CHINTU_STATUS["is_charging"] is True
        assert CHINTU_STATUS["frame"]["is_charging"] is True
        assert bot.servo_rig.attached is True
        _step(bot, 20.2)
        assert bot.servo_rig.attached is False
        assert yaw.positions or pitch.positions

        CHINTU_COMMAND_QUEUE.put({"is_charging": False})
        _step_until(bot, ChintuState.IDLE_AWAKE, max_seconds=16.0)
        assert bot.machine.state == ChintuState.IDLE_AWAKE
        assert hashlib.sha256(BABY_YAWN_WAV_PATH.read_bytes()).hexdigest() == yawn_hash

        # Phrase, say-something, alarm, dock, shake, clap, face.
        CHINTU_COMMAND_QUEUE.put({"phrase": "tell me a story?"})
        bot.step_once()
        assert CHINTU_STATUS["frame"]["talk_open"] > 0.05
        assert any(name == "reaction_babble_curious" for name in _cue_names(audio))
        _step(bot, 2.0)

        CHINTU_COMMAND_QUEUE.put({"talk": "hello Chintu!"})
        bot.step_once()
        assert CHINTU_STATUS["frame"]["talk_open"] > 0.05
        _step(bot, 2.0)

        CHINTU_COMMAND_QUEUE.put({"alarm_in_s": 90})
        bot.step_once()
        assert CHINTU_STATUS["alarm_remaining_s"] == pytest.approx(90.0, abs=0.2)

        pans_before = len(yaw.positions)
        for condition, prop in (
            ("sunny", None),
            ("cloudy", None),
            ("rainy", "umbrella_alpha"),
            ("storm", None),
            ("snowy", "jacket_alpha"),
            ("windy", None),
            ("starry", "blanket_alpha"),
        ):
            CHINTU_COMMAND_QUEUE.put({"weather": condition})
            bot.step_once()
            assert CHINTU_STATUS["weather"]["condition"] == condition
            assert any(name == f"reaction_weather_{condition}" for name in _cue_names(audio))
            _step(bot, 2.5)
            frame = CHINTU_STATUS["frame"]
            assert frame["weather_condition"] == condition
            assert frame["weather_intensity"] > 0.5
            assert frame["weather_temp_label"]
            if prop is not None:
                assert frame[prop] > 0.3
            assert len(display.frames[-1]) > 30

        assert len(yaw.positions) > pans_before

        CHINTU_COMMAND_QUEUE.put({"weather_ambient": True, "weather_unit": "F"})
        _step(bot, 6.0)
        assert CHINTU_STATUS["weather_ambient"] is True
        assert CHINTU_STATUS["weather_unit"] == "F"
        assert CHINTU_STATUS["frame"]["weather_temp_label"].endswith("F")
        assert CHINTU_STATUS["frame"]["weather_intensity"] == pytest.approx(0.55, abs=0.01)
        colors = {op[4] for op in display.frames[-1]}
        assert len(colors) > 2

        CHINTU_COMMAND_QUEUE.put({"weather_clear": True})
        bot.step_once()
        assert CHINTU_STATUS["weather"] is None
        assert CHINTU_STATUS["frame"]["weather_condition"] == ""

        clock = {"t": 1_700_000_000.0}
        scheduler = ReminderScheduler(
            store=ReminderStore(db_path=":memory:"),
            now_fn=lambda: clock["t"],
            poll_interval_s=0.0,
        )
        bot.machine.reminder_scheduler = scheduler
        set_active_reminder_scheduler(scheduler)
        CHINTU_COMMAND_QUEUE.put({"reminder_create": {"title": "Drink water", "in_s": 1, "recurrence": "none"}})
        bot.step_once()
        assert any(item["title"] == "Drink water" for item in CHINTU_STATUS["reminders"])
        clock["t"] += 3.0
        bot.step_once()
        assert CHINTU_STATUS["frame"]["reminder_ringing"] is True
        assert "Drink water" in CHINTU_STATUS["frame"]["reminder_label"]
        assert any(name == "reaction_reminder_chime" for name in _cue_names(audio))
        assert any(op[1] > 360 for op in display.frames[-1])
        CHINTU_COMMAND_QUEUE.put({"reminder_snooze": {"delay_s": 300}})
        bot.step_once()
        assert CHINTU_STATUS["frame"]["reminder_ringing"] is False

        def _getter(url, _timeout):
            if "geocoding" in url:
                return {
                    "results": [
                        {
                            "name": "Hyderabad",
                            "country_code": "IN",
                            "latitude": 17.4,
                            "longitude": 78.5,
                        }
                    ]
                }
            return {
                "current": {
                    "temperature_2m": 31.0,
                    "apparent_temperature": 33.0,
                    "is_day": 1,
                    "weather_code": 0,
                    "wind_speed_10m": 8.0,
                }
            }

        bot.machine.weather_service = WeatherService(json_getter=_getter)
        CHINTU_COMMAND_QUEUE.put({"weather_city": "Hyderabad"})
        found_live = False
        for _ in range(40):
            bot.step_once()
            snap = bot.machine.weather_snapshot
            if snap is not None and snap.source == "live":
                found_live = True
                break
            time.sleep(0.01)
        assert found_live
        assert "Hyderabad" in CHINTU_STATUS["weather"]["city"]
        assert CHINTU_STATUS["frame"]["weather_condition"] == "sunny"

        for name in ("sleep", "stir", "flutter", "yawn", "look", "found_you", "content_idle"):
            CHINTU_COMMAND_QUEUE.put({"preview": name})
            bot.step_once()
            assert bot.machine.state == ChintuState.IDLE_AWAKE
            assert CHINTU_STATUS["preview"] == name
            assert CHINTU_STATUS["frame"]["face_mode"] == name
        CHINTU_COMMAND_QUEUE.put({"preview": "live"})
        bot.step_once()
        assert CHINTU_STATUS["preview"] is None
        assert bot.machine.state == ChintuState.IDLE_AWAKE

        keys.push(ord("4"))
        bot.step_once()
        assert CHINTU_STATUS["preview"] == "yawn"
        assert CHINTU_STATUS["frame"]["face_mode"] == "yawn"
        keys.push(ord("0"))
        bot.step_once()
        assert CHINTU_STATUS["preview"] is None
        keys.push(ord("Q"))
        bot.step_once()
        assert CHINTU_STATUS["weather"]["condition"] == "sunny"
        keys.push(ord("j"))
        bot.step_once()
        assert CHINTU_STATUS["weather_unit"] == "C"
        CHINTU_COMMAND_QUEUE.put({"weather_ambient": False})
        bot.step_once()
        keys.push(ord("m"))
        bot.step_once()
        assert CHINTU_STATUS["weather_ambient"] is True
        keys.push(ord("b"))
        bot.step_once()
        assert CHINTU_STATUS["weather"] is None
        keys.push(ord("g"))
        bot.step_once()
        assert bot.machine.alarm_remaining_s == pytest.approx(5.0, abs=0.2)
        keys.push(ord("d"))
        bot.step_once()
        assert CHINTU_STATUS["is_docked"] is False
        keys.push(ord("d"))
        bot.step_once()
        assert CHINTU_STATUS["is_docked"] is True

        CHINTU_COMMAND_QUEUE.put({"cold_startup": True})
        bot.step_once()
        assert any(item["title"] == "Drink water" for item in CHINTU_STATUS["reminders"])
        assert bot.machine.state in (ChintuState.SLEEP, ChintuState.CHARGING_SLEEP)
        assert CHINTU_STATUS["host_audio"] is True
    finally:
        audio.close()
        _drain_queue()
        sys.modules.pop("controller", None)
