import asyncio
from contextlib import asynccontextmanager
import logging
import os
import sys
from typing import Optional, Set

from fastapi import FastAPI, HTTPException, WebSocket, WebSocketDisconnect
from fastapi.middleware.cors import CORSMiddleware
from pydantic import BaseModel

import config
from reminders import ReminderScheduler, ReminderStore
from voice_server.pipeline.llm import SarvamStreamingClient
from voice_server.pipeline.stt import SpeechToText
from voice_server.pipeline.tts import VoicePipelineTTS
from voice_server.pipeline.vad import SileroVAD
from voice_server.session import EventBroadcaster, VoiceSession
from voice_server.warmup import run_warmup

logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(name)s: %(message)s",
)
logger = logging.getLogger("gemma-bot-voice")

vad_model: Optional[SileroVAD] = None
stt_model: Optional[SpeechToText] = None
tts_model: Optional[VoicePipelineTTS] = None
llm_client: Optional[SarvamStreamingClient] = None
event_broadcaster = EventBroadcaster()
_in_pytest = "pytest" in sys.modules or bool(os.getenv("PYTEST_CURRENT_TEST"))
reminder_scheduler = ReminderScheduler(
    store=ReminderStore(db_path=":memory:") if _in_pytest else ReminderStore()
)
active_sessions: Set[VoiceSession] = set()
_reminder_poll_task: Optional[asyncio.Task] = None


class ReminderCreateRequest(BaseModel):
    title: Optional[str] = None
    in_s: Optional[float] = None
    due_at: Optional[float] = None
    recurrence: str = "none"
    phrase: Optional[str] = None
    source: str = "voice_ui"


class ReminderPatchRequest(BaseModel):
    action: str = "dismiss"
    delay_s: float = 300.0


async def _reminder_poll_loop() -> None:
    while True:
        try:
            due = reminder_scheduler.tick()
            for rec in due:
                rec_dict = rec.to_dict(now_ts=reminder_scheduler.now_fn())
                snap = reminder_scheduler.status_snapshot()
                await event_broadcaster.publish({"type": "reminder_due", "reminder": rec_dict, **snap})
                for sess in list(active_sessions):
                    await sess.notify_reminder_due(rec_dict)
        except asyncio.CancelledError:
            raise
        except Exception as exc:
            logger.debug("Reminder poll loop error: %s", exc)
        await asyncio.sleep(0.5)


@asynccontextmanager
async def lifespan(app: FastAPI):
    global vad_model, stt_model, tts_model, llm_client

    logger.info("Initializing Gemma-Bot Voice Server (Sarvam AI)...")
    vad_path = config.VOICE_MODELS_DIR / "silero_vad.onnx"
    vad_model = SileroVAD(vad_path) if vad_path.is_file() else None
    if vad_model is None:
        logger.warning("Silero VAD model not found at %s; VAD disabled until model is placed.", vad_path)

    stt_model = SpeechToText(
        engine=config.VOICE_STT_ENGINE,
        indic_lang=config.VOICE_INDIC_LANG,
        model_size=config.VOICE_WHISPER_MODEL,
        device=config.VOICE_WHISPER_DEVICE,
        compute_type=config.VOICE_WHISPER_COMPUTE_TYPE,
        cpu_threads=config.VOICE_WHISPER_CPU_THREADS,
    )
    tts_model = VoicePipelineTTS()
    llm_client = SarvamStreamingClient()

    await run_warmup(vad_model, stt_model, tts_model)
    global _reminder_poll_task
    _reminder_poll_task = asyncio.create_task(_reminder_poll_loop())
    yield

    logger.info("Shutting down Gemma-Bot Voice Server...")
    if _reminder_poll_task and not _reminder_poll_task.done():
        _reminder_poll_task.cancel()
        try:
            await _reminder_poll_task
        except asyncio.CancelledError:
            pass
    if llm_client:
        await llm_client.close()
    if tts_model:
        await tts_model.close()
    if stt_model:
        await stt_model.close()


app = FastAPI(title="Gemma-Bot Sarvam Voice Server", lifespan=lifespan)

app.add_middleware(
    CORSMiddleware,
    allow_origins=["*"],
    allow_credentials=True,
    allow_methods=["*"],
    allow_headers=["*"],
)


@app.get("/health")
async def health():
    return {
        "status": "healthy",
        "llm_provider": "sarvam",
        "llm_model": config.SARVAM_LLM_MODEL,
        "stt_engine": config.VOICE_STT_ENGINE,
        "indic_lang": config.VOICE_INDIC_LANG,
        "tts_engine": config.VOICE_TTS_ENGINE,
        "sample_rate_in": config.VOICE_AUDIO_SAMPLE_RATE,
        "sample_rate_out": config.VOICE_TTS_SAMPLE_RATE,
        "offline_reminder_capable": True,
    }


@app.get("/api/reminders")
async def list_reminders():
    return reminder_scheduler.status_snapshot()


@app.post("/api/reminders")
async def create_reminder(req: ReminderCreateRequest):
    if req.phrase:
        res = reminder_scheduler.execute_phrase(req.phrase, source=req.source)
        if res is None:
            raise HTTPException(status_code=400, detail="Could not parse reminder phrase")
        snap = reminder_scheduler.status_snapshot()
        await event_broadcaster.publish({"type": "reminder_update", **snap})
        return {**res, **snap}
    rec = reminder_scheduler.create(
        title=req.title or "Reminder",
        in_s=req.in_s,
        due_at=req.due_at,
        recurrence=req.recurrence,
        source=req.source,
    )
    snap = reminder_scheduler.status_snapshot()
    await event_broadcaster.publish({"type": "reminder_update", **snap})
    return {"reminder": rec.to_dict(now_ts=reminder_scheduler.now_fn()), **snap}


@app.patch("/api/reminders/{reminder_id}")
async def update_reminder(reminder_id: str, req: ReminderPatchRequest):
    action = req.action.lower().strip()
    if action == "snooze":
        updated = reminder_scheduler.snooze(reminder_id, delay_s=req.delay_s)
    elif action == "dismiss":
        updated = reminder_scheduler.dismiss(reminder_id)
    else:
        raise HTTPException(status_code=400, detail=f"Unknown action {action!r}")
    if updated is None:
        raise HTTPException(status_code=404, detail="Reminder not found")
    snap = reminder_scheduler.status_snapshot()
    await event_broadcaster.publish({"type": "reminder_update", **snap})
    return {"reminder": updated.to_dict(now_ts=reminder_scheduler.now_fn()), **snap}


@app.delete("/api/reminders/{reminder_id}")
async def delete_reminder(reminder_id: str):
    updated = reminder_scheduler.cancel(reminder_id)
    if updated is None:
        raise HTTPException(status_code=404, detail="Reminder not found")
    snap = reminder_scheduler.status_snapshot()
    await event_broadcaster.publish({"type": "reminder_update", **snap})
    return {"reminder": updated.to_dict(now_ts=reminder_scheduler.now_fn()), **snap}


@app.websocket("/ws")
async def websocket_endpoint(websocket: WebSocket):
    await websocket.accept()
    session = VoiceSession(
        websocket=websocket,
        vad_model=vad_model,
        stt=stt_model,
        tts=tts_model,
        llm=llm_client,
        broadcaster=event_broadcaster,
        reminder_scheduler=reminder_scheduler,
    )
    active_sessions.add(session)
    try:
        await session.send_json({"type": "reminder_update", **reminder_scheduler.status_snapshot()})
        await session.run()
    finally:
        active_sessions.discard(session)


@app.websocket("/ws/events")
async def events_endpoint(websocket: WebSocket):
    """Event stream endpoint consumed by gemma_talk_bridge.py for physical robot sync."""
    await websocket.accept()
    queue = event_broadcaster.subscribe()

    async def _watch_disconnect():
        while True:
            msg = await websocket.receive()
            if msg.get("type") == "websocket.disconnect":
                return

    disconnect_task = asyncio.create_task(_watch_disconnect())
    try:
        while not disconnect_task.done():
            get_task = asyncio.create_task(queue.get())
            done, _ = await asyncio.wait(
                {get_task, disconnect_task},
                return_when=asyncio.FIRST_COMPLETED,
            )
            if disconnect_task in done:
                get_task.cancel()
                break
            event = get_task.result()
            await websocket.send_json(event)
    except WebSocketDisconnect:
        logger.info("Bridge event listener disconnected.")
    except asyncio.CancelledError:
        pass
    finally:
        disconnect_task.cancel()
        event_broadcaster.unsubscribe(queue)


if __name__ == "__main__":
    import uvicorn

    uvicorn.run(
        "voice_server.main:app",
        host=config.VOICE_SERVER_HOST,
        port=config.VOICE_SERVER_PORT,
        reload=False,
    )
