"""Stage 2 verification tests for full-stack offline reminder fallbacks."""

import asyncio
import json
from pathlib import Path
import sys
import types
from unittest.mock import AsyncMock, MagicMock, patch

import httpx
import numpy as np
import pytest

REPO_ROOT = Path(__file__).resolve().parent.parent
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from ai_assistant import execute_reminder_intent, parse_natural_language_intent
from intent_parser import IntentParser, IntentProvider, validate_intent_json
from reminders import ReminderScheduler, ReminderStore


def test_intent_parser_reminder_schema_and_offline_fallback(tmp_path):
    # Online structured schema validates reminder_* actions cleanly
    raw = json.dumps({
        "action": "reminder_create",
        "mood": "HAPPY",
        "gesture": "nod",
        "speech": "I'll remind you to call mom at 5 PM.",
        "reminder": {"title": "call mom", "delay_seconds": 60, "recurrence": "none"},
    })
    parsed = validate_intent_json(raw)
    assert parsed["action"] == "reminder_create"
    assert parsed["reminder"]["title"] == "call mom"
    assert parsed["reminder"]["delay_s"] == 60.0

    # Offline fallback when provider errors (network down / timeout)
    class _OfflineProvider(IntentProvider):
        def parse_raw(self, text: str, timeout: float) -> str:
            raise TimeoutError("offline")

    parser = IntentParser(provider=_OfflineProvider(), timeout=0.5)
    res = parser.parse("remind me in 15 minutes to drink water")
    assert res["action"] == "reminder_create"
    assert res["reminder"]["title"] == "drink water"

    # CLI offline SQLite execution when controller HTTP is unreachable
    store = ReminderStore(db_path=tmp_path / "cli.db")
    out = execute_reminder_intent(res, store=store, now_ts=1_700_000_000.0)
    assert out is not None
    assert out["reminder"]["title"] == "drink water"

    listed = execute_reminder_intent({"action": "reminder_list"}, store=store, now_ts=1_700_000_010.0)
    assert len(listed["reminders"]) == 1
    store.close()


def test_voice_session_local_reminder_router_bypasses_cloud_llm(tmp_path):
    from voice_server.session import EventBroadcaster, SessionState, VoiceSession

    class _FakeWS:
        def __init__(self):
            self.sent_json = []
            self.sent_bytes = []

        async def send_json(self, payload):
            self.sent_json.append(payload)

        async def send_bytes(self, data):
            self.sent_bytes.append(data)

    class _DummyDetector:
        def reset(self):
            pass

    class _FailIfCalledLLM:
        async def stream_response(self, messages, system_prompt):
            raise AssertionError("Cloud LLM must not be called for offline reminder commands")
            yield ""

    class _MockOfflineTTS:
        def __init__(self):
            self.spoken = []

        async def synthesize_sentence(self, text):
            self.spoken.append(text)
            return b"\x01\x00" * 40

    async def _run():
        store = ReminderStore(db_path=tmp_path / "voice.db")
        sched = ReminderScheduler(store=store, now_fn=lambda: 1_700_000_000.0, poll_interval_s=0.0)
        ws = _FakeWS()
        tts = _MockOfflineTTS()
        broadcaster = EventBroadcaster()

        with patch("voice_server.session.VoiceActivityDetector", return_value=_DummyDetector()):
            session = VoiceSession(
                websocket=ws,
                vad_model=MagicMock(),
                stt=MagicMock(),
                tts=tts,
                llm=_FailIfCalledLLM(),
                broadcaster=broadcaster,
                reminder_scheduler=sched,
            )

        session._pending_transcript = "remind me in 10 minutes to check oven"
        session.conversation_history.append({"role": "user", "content": session._pending_transcript})
        await session._generate_and_stream_response()

        assert len(store.list()) == 1
        assert store.list()[0].title == "check oven"
        assert tts.spoken and "check oven" in tts.spoken[0].lower()
        assert any(m.get("type") == "reminder_update" for m in ws.sent_json)
        assert any(m.get("type") == "turn_complete" for m in ws.sent_json)
        assert session.state == SessionState.SPEAKING
        store.close()

    asyncio.run(_run())


def test_voice_pipeline_stt_tts_llm_offline_fallbacks():
    from voice_server.pipeline.directives import DirectiveTagExtractor
    from voice_server.pipeline.llm import SarvamStreamingClient
    from voice_server.pipeline.stt import SpeechToText
    from voice_server.pipeline.tts import VoicePipelineTTS

    # 1. DirectiveTagExtractor strips [REMINDER: ...] cleanly alongside [BOT: ...]
    ext = DirectiveTagExtractor()
    out = (
        ext.feed('[BOT: mood=HAPPY gesture=nod] [REMINDER: op=create title="tea" delay_s=60] ')
        + ext.feed("I set a reminder for tea.")
        + ext.flush()
    )
    assert out == "I set a reminder for tea."
    assert ext.directives == {"mood": "HAPPY", "gesture": "nod"}
    assert ext.reminder_directives == [{"op": "create", "title": "tea", "delay_s": "60"}]

    # 2. SarvamStreamingClient yields offline fallback instead of crashing when unreachable
    async def _run_llm():
        client = SarvamStreamingClient(api_key="dummy-key")
        with patch.object(client.client, "stream", side_effect=httpx.ConnectError("network down")):
            chunks = []
            async for tok in client.stream_response([{"role": "user", "content": "hello"}], "sys"):
                chunks.append(tok)
            await client.close()
        text = "".join(chunks)
        assert "Hello" in text or "offline mode" in text

    asyncio.run(_run_llm())

    # 3. Sarvam STT falls back to offline STT helper when Sarvam HTTP fails OR key is missing
    async def _run_stt():
        stt = SpeechToText(engine="sarvam", sarvam_api_key="dummy-key")
        audio = np.zeros(1600, dtype=np.float32)
        with patch.object(stt._http_client, "post", new=AsyncMock(side_effect=httpx.ConnectError("offline"))):
            with patch.object(stt, "_transcribe_fallback_sync", return_value=("remind me in 5s", "en", 0.99)) as fb:
                tr, lang, conf = await stt.transcribe(audio)
                await stt.close()
        assert fb.called
        assert tr == "remind me in 5s"
        assert lang == "en"

        stt_nokey = SpeechToText(engine="sarvam", sarvam_api_key="")
        with patch.object(stt_nokey, "_transcribe_fallback_sync", return_value=("list reminders", "en", 0.95)) as fb2:
            tr2, _, _ = await stt_nokey.transcribe(audio)
            await stt_nokey.close()
        assert fb2.called
        assert tr2 == "list reminders"

    asyncio.run(_run_stt())

    # 4. Sarvam TTS falls back to offline synthesizer when Sarvam HTTP fails
    async def _run_tts():
        tts = VoicePipelineTTS(engine="sarvam", sarvam_api_key="dummy-key")
        with patch.object(tts._http_client, "post", new=AsyncMock(side_effect=httpx.ConnectError("offline"))):
            with patch.object(tts, "_synthesize_kokoro_sync", return_value=b"\x02\x00" * 20) as fb_tts:
                with patch("shutil.which", return_value="/usr/bin/say"):
                    pcm = await tts.synthesize_sentence("Reminder: stretch")
                    await tts.close()
        assert fb_tts.called
        assert pcm == b"\x02\x00" * 20

    asyncio.run(_run_tts())


def test_gemma_bot_controller_reminder_and_offline_tts(tmp_path):
    controller_dir = REPO_ROOT / "controllers" / "gemma_bot_controller"
    if str(controller_dir) not in sys.path:
        sys.path.insert(0, str(controller_dir))

    from tts import SarvamTTS

    # Missing API key falls back offline instead of returning empty without trying
    with patch("shutil.which", side_effect=lambda cmd: "/usr/bin/espeak-ng" if cmd == "espeak-ng" else None):
        with patch("subprocess.Popen") as mock_popen:
            mock_proc = MagicMock()
            mock_proc.poll.return_value = None
            mock_popen.return_value = mock_proc
            with patch("sys.platform", "linux"):
                h = SarvamTTS(api_key="").speak("Reminder: water", play_audio=True)
                mock_popen.assert_called_once()
                assert mock_popen.call_args[0][0][0] == "/usr/bin/espeak-ng"
                h.stop()

    # GemmaBotCompanion polls ReminderScheduler and triggers speech
    c = types.ModuleType("controller")

    class _M:
        def setPosition(self, p):
            pass

        def setVelocity(self, v):
            pass

    class _D:
        def setOpacity(self, v):
            pass

        def setAlpha(self, v):
            pass

        def setColor(self, col):
            pass

        def fillRectangle(self, x, y, w, h):
            pass

        def drawText(self, t, x, y):
            pass

    class _K:
        LEFT, RIGHT, UP, DOWN = 314, 316, 315, 317

        def enable(self, t):
            pass

        def getKey(self):
            return -1

    class _T:
        def enable(self, t):
            pass

        def getValue(self):
            return 0.0

    class _S:
        def getBasicTimeStep(self):
            return 20

        def getDevice(self, n):
            if n == "oled_display":
                return _D()
            if n in ("head_yaw", "head_pitch"):
                return _M()
            if n == "head_touch":
                return _T()
            return MagicMock()

        def getKeyboard(self):
            return _K()

        def step(self, t):
            return -1

    c.Robot = c.Supervisor = _S
    c.Keyboard = _K
    sys.modules["controller"] = c

    import importlib
    import gemma_bot_controller as gbc
    from tts import NullTTS

    gbc = importlib.reload(gbc)
    fake_now = [1_700_000_000.0]
    store = ReminderStore(db_path=tmp_path / "gbc.db")
    sched = ReminderScheduler(store=store, now_fn=lambda: fake_now[0], poll_interval_s=0.0)
    sched.create("Take medicine", in_s=5.0)

    bot = gbc.GemmaBotCompanion(start_server=False, tts_provider=NullTTS(), reminder_scheduler=sched)
    fake_now[0] += 6.0
    bot.update_animation()
    assert bot.speech_text == "Reminder: Take medicine"
    assert bot.mood == "SURPRISED"
    store.close()


def test_voice_server_api_reminders_and_silent_proactive_notify(tmp_path):
    import voice_server.main as vm
    from voice_server.session import EventBroadcaster, SessionState, VoiceSession

    orig_sched = vm.reminder_scheduler
    store = ReminderStore(db_path=tmp_path / "vs.db")
    sched = ReminderScheduler(store=store, now_fn=lambda: 1_700_000_000.0, poll_interval_s=0.0)
    vm.reminder_scheduler = sched
    try:
        # Exercise actual FastAPI HTTP routes via ASGI transport (without full model warmup)
        async def _run_http():
            transport = httpx.ASGITransport(app=vm.app)
            async with httpx.AsyncClient(transport=transport, base_url="http://test") as client:
                r1 = await client.post("/api/reminders", json={"title": "Tea", "in_s": 15})
                assert r1.status_code == 200
                rid = r1.json()["reminder"]["id"]

                r2 = await client.get("/api/reminders")
                assert r2.status_code == 200
                assert any(r["id"] == rid for r in r2.json()["reminders"])

                r3 = await client.patch(f"/api/reminders/{rid}", json={"action": "snooze", "delay_s": 120})
                assert r3.status_code == 200
                assert r3.json()["reminder"]["status"] == "snoozed"

                r4 = await client.delete(f"/api/reminders/{rid}")
                assert r4.status_code == 200
                assert r4.json()["reminder"]["status"] == "cancelled"

        asyncio.run(_run_http())

        # Proactive notify with silent TTS does not stick in SPEAKING state
        class _FakeWS:
            def __init__(self):
                self.sent_json = []

            async def send_json(self, p):
                self.sent_json.append(p)

            async def send_bytes(self, d):
                pass

        class _SilentTTS:
            async def synthesize_sentence(self, text):
                return b""

        class _DummyDetector:
            def reset(self):
                pass

        async def _run_notify():
            with patch("voice_server.session.VoiceActivityDetector", return_value=_DummyDetector()):
                sess = VoiceSession(
                    websocket=_FakeWS(),
                    vad_model=MagicMock(),
                    stt=MagicMock(),
                    tts=_SilentTTS(),
                    llm=MagicMock(),
                    broadcaster=EventBroadcaster(),
                    reminder_scheduler=sched,
                )
            sess.state = SessionState.LISTENING
            await sess.notify_reminder_due({"id": "x", "title": "Tea"})
            assert sess.state == SessionState.LISTENING

        asyncio.run(_run_notify())
    finally:
        vm.reminder_scheduler = orig_sched
        store.close()
