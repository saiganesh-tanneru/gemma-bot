import asyncio
from enum import Enum
import json
import logging
import os
import sys
import time
from typing import Dict, List, Optional, Set

from fastapi import WebSocket, WebSocketDisconnect
import httpx
import numpy as np

import config
from reminders import ReminderScheduler, ReminderStore
from voice_server.pipeline.chunker import SentenceChunker
from voice_server.pipeline.directives import DirectiveTagExtractor, extract_user_robot_action
from voice_server.pipeline.llm import SarvamStreamingClient
from voice_server.pipeline.stt import SpeechToText
from voice_server.pipeline.tts import VoicePipelineTTS
from voice_server.pipeline.vad import SileroVAD, VoiceActivityDetector

logger = logging.getLogger(__name__)


class EventBroadcaster:
    """Pub/sub hub forwarding live voice session events to bridge clients (/ws/events)."""

    def __init__(self):
        self._subscribers: Set[asyncio.Queue] = set()

    @property
    def subscriber_count(self) -> int:
        return len(self._subscribers)

    def subscribe(self) -> asyncio.Queue:
        q: asyncio.Queue = asyncio.Queue(maxsize=128)
        self._subscribers.add(q)
        return q

    def unsubscribe(self, q: asyncio.Queue) -> None:
        self._subscribers.discard(q)

    async def publish(self, event: dict) -> None:
        for q in list(self._subscribers):
            try:
                if q.full():
                    q.get_nowait()
                q.put_nowait(event)
            except Exception:
                pass


async def _notify_robot(payload: dict) -> None:
    """Fallback direct HTTP notification to Gemma-Bot controller when no bridge is attached."""
    headers = {"Content-Type": "application/json"}
    if config.BOT_AUTH_TOKEN:
        headers["X-Bot-Token"] = config.BOT_AUTH_TOKEN
    try:
        async with httpx.AsyncClient(timeout=0.5) as client:
            await client.post(config.BOT_COMMAND_URL, json=payload, headers=headers)
    except Exception as exc:
        logger.debug("Direct robot notify failed (%s): %s", config.BOT_COMMAND_URL, exc)


class SessionState(str, Enum):
    IDLE = "IDLE"
    LISTENING = "LISTENING"
    TRANSCRIBING = "TRANSCRIBING"
    THINKING = "THINKING"
    SPEAKING = "SPEAKING"
    INTERRUPTED = "INTERRUPTED"


class VoiceSession:
    """Manages a full-duplex browser voice conversation session over WebSocket."""

    def __init__(
        self,
        websocket: WebSocket,
        vad_model: SileroVAD,
        stt: SpeechToText,
        tts: VoicePipelineTTS,
        llm: SarvamStreamingClient,
        broadcaster: Optional[EventBroadcaster] = None,
        reminder_scheduler: Optional[ReminderScheduler] = None,
    ):
        self.ws = websocket
        self.vad_model = vad_model
        self.stt = stt
        self.tts = tts
        self.llm = llm
        self.broadcaster = broadcaster
        if reminder_scheduler is not None:
            self.reminder_scheduler = reminder_scheduler
        else:
            in_pytest = "pytest" in sys.modules or bool(os.getenv("PYTEST_CURRENT_TEST"))
            self.reminder_scheduler = ReminderScheduler(
                store=ReminderStore(db_path=":memory:") if in_pytest else ReminderStore()
            )

        self.state: SessionState = SessionState.IDLE
        self.detector = VoiceActivityDetector(
            vad_model=self.vad_model,
            sample_rate=config.VOICE_AUDIO_SAMPLE_RATE,
            chunk_samples=config.VOICE_AUDIO_CHUNK_SAMPLES,
            speech_threshold=config.VOICE_VAD_THRESHOLD,
            silence_duration_ms=config.VOICE_VAD_SILENCE_MS,
        )
        self.chunker = SentenceChunker()
        self.conversation_history: List[Dict[str, str]] = []
        self.chunks_received_count = 0
        self.active_generation_task: Optional[asyncio.Task] = None
        self.is_active = False
        self.turn_action: Dict[str, object] = {}

        self.utterance_end_time: float = 0.0
        self.stt_latency_ms: float = 0.0
        self.llm_ttft_ms: float = 0.0
        self.tts_first_chunk_ms: float = 0.0
        self.total_e2e_ms: float = 0.0

    async def _emit_event(self, payload: dict) -> None:
        if self.broadcaster is not None:
            await self.broadcaster.publish(payload)

    def _has_bridge_subscribers(self) -> bool:
        return self.broadcaster is not None and self.broadcaster.subscriber_count > 0

    async def set_state(self, new_state: SessionState, extra: Optional[dict] = None) -> None:
        if self.state != new_state:
            self.state = new_state
            event = {"type": "state_change", "state": new_state.value}
            if extra:
                event.update(extra)
            await self.send_json(event)
            await self._emit_event(event)

            # Avoid duplicating bridge commands if gemma_talk_bridge.py is subscribed
            if not self._has_bridge_subscribers():
                if new_state == SessionState.LISTENING:
                    asyncio.create_task(
                        _notify_robot({"state": "LISTENING", "mood": "NEUTRAL", "gaze": "center", "look_at": [0.0, -0.05]})
                    )
                elif new_state in (SessionState.TRANSCRIBING, SessionState.THINKING):
                    asyncio.create_task(
                        _notify_robot({"state": "THINKING", "mood": "THINKING", "gesture": "curious"})
                    )
                elif new_state == SessionState.SPEAKING:
                    payload = {"state": "SPEAKING", "mood": event.get("mood", "HAPPY")}
                    if "gesture" in event:
                        if event["gesture"]:
                            payload["gesture"] = event["gesture"]
                    else:
                        payload["gesture"] = "nod"
                    asyncio.create_task(_notify_robot(payload))
                elif new_state == SessionState.INTERRUPTED:
                    asyncio.create_task(
                        _notify_robot({"state": "INTERRUPTED", "interrupt": True, "mood": "SURPRISED"})
                    )

    async def send_json(self, payload: dict) -> None:
        try:
            await self.ws.send_json(payload)
        except Exception as exc:
            logger.debug("Failed to send JSON: %s", exc)

    async def send_audio_bytes(self, data: bytes) -> None:
        try:
            await self.ws.send_bytes(data)
        except Exception as exc:
            logger.debug("Failed to send audio bytes: %s", exc)

    async def handle_barge_in(self) -> None:
        logger.info("BARGE-IN DETECTED: cancelling generation and flushing playback.")
        if self.active_generation_task and not self.active_generation_task.done():
            self.active_generation_task.cancel()
            try:
                await self.active_generation_task
            except asyncio.CancelledError:
                pass
            self.active_generation_task = None

        self.chunker.reset()
        flush_event = {"type": "flush"}
        await self.send_json(flush_event)
        await self._emit_event(flush_event)

        await self.set_state(SessionState.INTERRUPTED)
        await asyncio.sleep(0.05)
        await self.set_state(SessionState.LISTENING)

    async def process_utterance(self, audio_data) -> None:
        self.utterance_end_time = time.perf_counter()
        await self.set_state(SessionState.TRANSCRIBING)
        t_stt_start = time.perf_counter()
        transcript, detected_lang, _ = await self.stt.transcribe(audio_data, language=config.VOICE_WHISPER_LANGUAGE)
        self.stt_latency_ms = (time.perf_counter() - t_stt_start) * 1000.0

        if not transcript or not transcript.strip():
            await self.set_state(SessionState.LISTENING)
            return

        transcript_event = {
            "type": "transcript",
            "role": "user",
            "text": transcript,
            "language": detected_lang,
        }
        await self.send_json(transcript_event)
        await self._emit_event(transcript_event)

        self.turn_action = extract_user_robot_action(transcript)
        self._pending_transcript = transcript

        self.conversation_history.append({"role": "user", "content": transcript})
        if len(self.conversation_history) > 6:
            self.conversation_history = self.conversation_history[-6:]

        self.active_generation_task = asyncio.create_task(self._generate_and_stream_response())

    async def _emit_robot_action(self, action: Dict[str, object]) -> None:
        if not action:
            return
        await self._emit_event({"type": "robot_action", **action})
        if not self._has_bridge_subscribers():
            asyncio.create_task(_notify_robot(dict(action)))

    async def _dispatch_sentence(
        self,
        clean_sentence: str,
        first_audio_sent: bool,
        turn_mood: str,
        has_explicit_gesture: bool,
    ) -> bool:
        await self.send_json({"type": "transcript", "role": "assistant", "text": clean_sentence})
        await self._emit_event({"type": "llm_sentence", "text": clean_sentence, "mood": turn_mood})
        if not self._has_bridge_subscribers():
            asyncio.create_task(_notify_robot({"speech": clean_sentence, "mood": turn_mood, "audio": False}))

        t_tts_start = time.perf_counter()
        pcm_bytes = await self.tts.synthesize_sentence(clean_sentence)
        tts_duration_ms = (time.perf_counter() - t_tts_start) * 1000.0

        if not first_audio_sent:
            first_audio_sent = True
            self.tts_first_chunk_ms = tts_duration_ms
            self.total_e2e_ms = (time.perf_counter() - self.utterance_end_time) * 1000.0
            speaking_extra: Dict[str, object] = {"mood": turn_mood}
            if has_explicit_gesture:
                speaking_extra["gesture"] = None
            await self.set_state(SessionState.SPEAKING, extra=speaking_extra)
            await self.send_json(
                {
                    "type": "telemetry",
                    "stt_ms": round(self.stt_latency_ms, 1),
                    "ttft_ms": round(self.llm_ttft_ms, 1),
                    "tts_first_chunk_ms": round(self.tts_first_chunk_ms, 1),
                    "total_e2e_ms": round(self.total_e2e_ms, 1),
                }
            )
        if pcm_bytes:
            await self.send_audio_bytes(pcm_bytes)
        return first_audio_sent

    async def notify_reminder_due(self, reminder_dict: dict) -> None:
        """Pushes a due-reminder alert to the connected browser client and speaks offline/online."""
        await self.send_json({"type": "reminder_due", "reminder": reminder_dict})
        title = str(reminder_dict.get("title") or "Reminder")
        if self.state in (SessionState.IDLE, SessionState.LISTENING) and self.tts is not None:
            self.utterance_end_time = time.perf_counter()
            await self._emit_robot_action({"mood": "SURPRISED", "gesture": "perk_up"})
            await self.send_json({"type": "transcript", "role": "assistant", "text": f"Reminder: {title}."})
            await self._emit_event({"type": "llm_sentence", "text": f"Reminder: {title}.", "mood": "SURPRISED"})
            pcm_bytes = await self.tts.synthesize_sentence(f"Reminder: {title}.")
            if pcm_bytes:
                await self.set_state(SessionState.SPEAKING, extra={"mood": "SURPRISED", "gesture": "perk_up"})
                await self.send_audio_bytes(pcm_bytes)
            else:
                await self.set_state(SessionState.LISTENING)

    def _apply_reminder_directives(self, items: list) -> None:
        for fields in items:
            op = str(fields.get("op") or "create").lower().strip()
            if op in ("create", "set", "add"):
                title = str(fields.get("title") or "Reminder")
                delay_s = float(fields["delay_s"]) if fields.get("delay_s") else None
                recurrence = str(fields.get("recurrence") or "none")
                self.reminder_scheduler.create(title=title, in_s=delay_s, recurrence=recurrence, source="voice")
            elif op == "snooze":
                self.reminder_scheduler.snooze(delay_s=float(fields.get("delay_s") or 300.0))
            elif op == "dismiss":
                self.reminder_scheduler.dismiss()

    async def _generate_and_stream_response(self) -> None:
        full_assistant_reply: List[str] = []
        directive_extractor = DirectiveTagExtractor()
        try:
            await self.set_state(SessionState.THINKING)

            # Offline-first local router: intercept reminder commands before cloud LLM
            latest_user = getattr(self, "_pending_transcript", "") or (
                self.conversation_history[-1]["content"] if self.conversation_history else ""
            )
            self._pending_transcript = ""
            local_rem = self.reminder_scheduler.execute_phrase(latest_user, source="voice")
            if local_rem is not None:
                rem_action = {
                    k: local_rem[k] for k in ("mood", "gesture") if k in local_rem and local_rem[k]
                }
                if rem_action:
                    self.turn_action.update(rem_action)
                    await self._emit_robot_action(self.turn_action)
                reply_text = str(local_rem.get("speech") or "Done.")
                turn_mood = str(self.turn_action.get("mood") or "HAPPY")
                has_explicit_gesture = bool(self.turn_action.get("gesture"))
                first_audio_sent = await self._dispatch_sentence(
                    reply_text, False, turn_mood, has_explicit_gesture
                )
                self.conversation_history.append({"role": "assistant", "content": reply_text})
                snap = self.reminder_scheduler.status_snapshot()
                await self.send_json({"type": "reminder_update", **snap})
                await self._emit_event({"type": "reminder_update", **snap})
                await self.send_json({"type": "turn_complete"})
                if not first_audio_sent:
                    await self.set_state(SessionState.LISTENING)
                return

            if self.turn_action:
                await self._emit_robot_action(self.turn_action)
            self.chunker.reset()
            t_llm_start = time.perf_counter()
            first_token_received = False
            first_audio_sent = False

            async for token in self.llm.stream_response(
                messages=self.conversation_history,
                system_prompt=config.VOICE_SYSTEM_PROMPT,
            ):
                if not first_token_received:
                    first_token_received = True
                    self.llm_ttft_ms = (time.perf_counter() - t_llm_start) * 1000.0

                clean_tok = directive_extractor.feed(token)
                if directive_extractor.has_new_directives():
                    directive_extractor.mark_emitted()
                    self.turn_action.update(directive_extractor.directives)
                    await self._emit_robot_action(self.turn_action)

                if not clean_tok:
                    continue

                full_assistant_reply.append(clean_tok)
                turn_mood = str(self.turn_action.get("mood") or "HAPPY")
                has_explicit_gesture = bool(self.turn_action.get("gesture"))
                for sentence in self.chunker.add_token(clean_tok):
                    clean_sentence = SarvamStreamingClient.clean_voice_text(sentence)
                    if clean_sentence:
                        first_audio_sent = await self._dispatch_sentence(
                            clean_sentence, first_audio_sent, turn_mood, has_explicit_gesture
                        )

            tail = directive_extractor.flush()
            if directive_extractor.has_new_directives():
                directive_extractor.mark_emitted()
                self.turn_action.update(directive_extractor.directives)
                await self._emit_robot_action(self.turn_action)
            if tail:
                full_assistant_reply.append(tail)
                for sentence in self.chunker.add_token(tail):
                    clean_sentence = SarvamStreamingClient.clean_voice_text(sentence)
                    if clean_sentence:
                        turn_mood = str(self.turn_action.get("mood") or "HAPPY")
                        has_explicit_gesture = bool(self.turn_action.get("gesture"))
                        first_audio_sent = await self._dispatch_sentence(
                            clean_sentence, first_audio_sent, turn_mood, has_explicit_gesture
                        )

            turn_mood = str(self.turn_action.get("mood") or "HAPPY")
            has_explicit_gesture = bool(self.turn_action.get("gesture"))
            for remaining in self.chunker.flush():
                clean_sentence = SarvamStreamingClient.clean_voice_text(remaining)
                if clean_sentence:
                    first_audio_sent = await self._dispatch_sentence(
                        clean_sentence, first_audio_sent, turn_mood, has_explicit_gesture
                    )

            complete_reply = "".join(full_assistant_reply).strip()
            if complete_reply:
                clean_reply = SarvamStreamingClient.clean_voice_text(complete_reply)
                self.conversation_history.append({"role": "assistant", "content": clean_reply})

            if directive_extractor.reminder_directives:
                self._apply_reminder_directives(directive_extractor.reminder_directives)
                snap = self.reminder_scheduler.status_snapshot()
                await self.send_json({"type": "reminder_update", **snap})
                await self._emit_event({"type": "reminder_update", **snap})

            await self.send_json({"type": "turn_complete"})
            if not first_audio_sent:
                await self.set_state(SessionState.LISTENING)
        except asyncio.CancelledError:
            if full_assistant_reply:
                partial = SarvamStreamingClient.clean_voice_text("".join(full_assistant_reply))
                if partial:
                    self.conversation_history.append({"role": "assistant", "content": partial})
            raise
        except Exception as exc:
            logger.error("Error in response generation: %s", exc, exc_info=True)
            await self.set_state(SessionState.LISTENING)
        finally:
            self.active_generation_task = None
            self.turn_action = {}

    async def run(self) -> None:
        self.is_active = True
        await self.set_state(SessionState.LISTENING)
        try:
            while self.is_active:
                message = await self.ws.receive()
                if message.get("type") == "websocket.disconnect":
                    break

                if "bytes" in message and message["bytes"]:
                    pcm_chunk = message["bytes"]
                    self.chunks_received_count += 1
                    is_speaking = self.state in (SessionState.SPEAKING, SessionState.THINKING)
                    utterance, barge_in = self.detector.process(chunk_pcm16=pcm_chunk, is_assistant_speaking=is_speaking)
                    if barge_in:
                        await self.handle_barge_in()
                    if utterance is not None:
                        await self.process_utterance(utterance)
                elif "text" in message and message["text"]:
                    text_msg = message["text"]
                    if text_msg.startswith("{"):
                        try:
                            msg_obj = json.loads(text_msg)
                            if msg_obj.get("type") == "playback_ended" and self.state == SessionState.SPEAKING:
                                await self.set_state(SessionState.LISTENING)
                            elif msg_obj.get("type") == "stop":
                                self.is_active = False
                                break
                        except Exception:
                            pass
        except WebSocketDisconnect:
            logger.info("Voice WebSocket client disconnected.")
        finally:
            self.is_active = False
            if self.active_generation_task and not self.active_generation_task.done():
                self.active_generation_task.cancel()
            self.detector.reset()
