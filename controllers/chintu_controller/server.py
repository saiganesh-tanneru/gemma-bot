"""Local-first HTTP command & Face Playground server for Chintu by Sarworks."""

import hmac
import http.server
import json
import os
from pathlib import Path
import queue
import threading
from typing import Any, Dict, Optional

from controllers.chintu_controller.audio_cues import (
    BABY_YAWN_WAV_PATH,
    SFX_KINDS,
    synthesize_sfx_wav,
    synthesize_stir_chirp_wav,
)
from reminders import ReminderScheduler

_LOOPBACK_HOSTS = {"127.0.0.1", "localhost", "::1"}
_PLAYGROUND_HTML_PATH = Path(__file__).resolve().parent / "playground.html"

_ACTIVE_REMINDER_SCHEDULER: Optional[ReminderScheduler] = None


def set_active_reminder_scheduler(scheduler: Optional[ReminderScheduler]) -> None:
    """Binds the live ReminderScheduler so /reminders HTTP endpoints share state with the loop."""
    global _ACTIVE_REMINDER_SCHEDULER
    _ACTIVE_REMINDER_SCHEDULER = scheduler


def get_active_reminder_scheduler() -> ReminderScheduler:
    global _ACTIVE_REMINDER_SCHEDULER
    if _ACTIVE_REMINDER_SCHEDULER is None:
        _ACTIVE_REMINDER_SCHEDULER = ReminderScheduler()
    return _ACTIVE_REMINDER_SCHEDULER

CHINTU_COMMAND_QUEUE: "queue.Queue[Dict[str, Any]]" = queue.Queue()
CHINTU_STATUS: Dict[str, Any] = {
    "product": "Chintu",
    "manufacturer": "Sarworks",
    "state": "SLEEP",
    "mood": "SLEEPY",
    "pan_deg": 0.0,
    "tilt_deg": -12.0,
    "is_charging": False,
    "is_docked": True,
    "servos_attached": True,
    "energy": 100.0,
    "boredom": 0.0,
    "bond": 0.0,
    "wake_count": 0,
    "last_wake_duration_s": None,
    "yawn_wav_duration_s": None,
    "tts_calls_during_wake": 0,
    "host_audio": False,
    "last_audio_cue": None,
    "weather": None,
    "weather_ambient": False,
    "weather_unit": "C",
    "weather_fetching": False,
    "weather_error": None,
    "active_reminder": None,
    "next_reminder": None,
    "reminders": [],
    "last_reminder_reply": "",
    "preview": None,
    "tag_log": [],
    "frame": {},
}


class ChintuHTTPServer(http.server.ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, server_address, RequestHandlerClass, auth_token: str = "", max_body_bytes: int = 16384):
        self.auth_token = auth_token
        self.max_body_bytes = max_body_bytes
        super().__init__(server_address, RequestHandlerClass)


class ChintuRequestHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, format, *args):
        pass

    def _send_bytes(self, status_code: int, content_type: str, body: bytes) -> None:
        self.send_response(status_code)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)
        self.wfile.flush()

    def _send_json(self, status_code: int, payload: Dict[str, Any]) -> None:
        self._send_bytes(status_code, "application/json", json.dumps(payload).encode("utf-8"))

    def _check_auth(self) -> bool:
        expected = getattr(self.server, "auth_token", "")
        if not expected:
            return True
        provided = self.headers.get("X-Bot-Token", "")
        if not hmac.compare_digest(provided.encode("utf-8"), expected.encode("utf-8")):
            self._send_json(401, {"error": "Unauthorized"})
            return False
        return True

    def do_GET(self):
        if self.path in ("/", "/playground", "/playground.html"):
            if _PLAYGROUND_HTML_PATH.is_file():
                self._send_bytes(200, "text/html; charset=utf-8", _PLAYGROUND_HTML_PATH.read_bytes())
            else:
                self._send_json(404, {"error": "Playground HTML not found"})
            return

        if self.path == "/assets/chintu-baby-yawn.wav":
            if BABY_YAWN_WAV_PATH.is_file():
                self._send_bytes(200, "audio/wav", BABY_YAWN_WAV_PATH.read_bytes())
            else:
                self._send_json(404, {"error": "Baby yawn WAV missing"})
            return

        if self.path == "/assets/stir-chirp.wav":
            self._send_bytes(200, "audio/wav", synthesize_stir_chirp_wav())
            return

        if self.path.startswith("/assets/sfx/") and self.path.endswith(".wav"):
            kind = self.path[len("/assets/sfx/") : -4]
            if kind in SFX_KINDS:
                self._send_bytes(200, "audio/wav", synthesize_sfx_wav(kind))
                return
            self._send_json(404, {"error": f"Unknown SFX kind {kind!r}"})
            return

        if self.path == "/status":
            if not self._check_auth():
                return
            self._send_json(200, dict(CHINTU_STATUS))
            return

        if self.path == "/reminders":
            if not self._check_auth():
                return
            sched = get_active_reminder_scheduler()
            self._send_json(200, sched.status_snapshot())
            return

        self._send_bytes(200, "text/plain; charset=utf-8", b"Chintu by Sarworks Controller Active\n")

    def _read_json_body(self) -> Optional[Dict[str, Any]]:
        raw_len = self.headers.get("Content-Length")
        if raw_len is None:
            self._send_json(400, {"error": "Missing Content-Length header"})
            return None
        try:
            content_length = int(raw_len)
        except ValueError:
            self._send_json(400, {"error": "Invalid Content-Length header"})
            return None
        if content_length < 0:
            self._send_json(400, {"error": "Negative Content-Length header"})
            return None
        max_bytes = getattr(self.server, "max_body_bytes", 16384)
        if content_length > max_bytes:
            self._send_json(413, {"error": f"Payload exceeds {max_bytes} byte limit"})
            return None

        body = self.rfile.read(content_length).decode("utf-8", errors="replace")
        try:
            parsed = json.loads(body) if body.strip() else {}
            if not isinstance(parsed, dict):
                raise ValueError("Payload must be a JSON object")
            return parsed
        except Exception as exc:
            self._send_json(400, {"error": str(exc)})
            return None

    def do_POST(self):
        if self.path == "/reminders":
            if not self._check_auth():
                return
            parsed = self._read_json_body()
            if parsed is None:
                return
            sched = get_active_reminder_scheduler()
            if parsed.get("phrase"):
                res = sched.execute_phrase(str(parsed["phrase"]), source=str(parsed.get("source") or "playground"))
                if res is None:
                    self._send_json(400, {"error": "Could not parse reminder phrase"})
                    return
                CHINTU_COMMAND_QUEUE.put({"reminder_sync": True, "last_reminder_reply": res.get("speech", "")})
                self._send_json(201, {**res, **sched.status_snapshot()})
                return

            title = str(parsed.get("title") or "Reminder").strip()
            in_s = float(parsed["in_s"]) if parsed.get("in_s") is not None else None
            due_at = float(parsed["due_at"]) if parsed.get("due_at") is not None else None
            recurrence = str(parsed.get("recurrence") or "none")
            source = str(parsed.get("source") or "playground")
            rec = sched.create(title=title, in_s=in_s, due_at=due_at, recurrence=recurrence, source=source)
            CHINTU_COMMAND_QUEUE.put({"reminder_sync": True, "last_reminder_reply": f"Reminder set: {rec.title}."})
            self._send_json(201, {"reminder": rec.to_dict(now_ts=sched.now_fn()), **sched.status_snapshot()})
            return

        if self.path != "/command":
            self.send_response(404)
            self.end_headers()
            return
        if not self._check_auth():
            return

        parsed = self._read_json_body()
        if parsed is None:
            return

        CHINTU_COMMAND_QUEUE.put(parsed)
        self._send_json(200, {"status": "received", "command": parsed})

    def do_PATCH(self):
        if not self.path.startswith("/reminders/"):
            self.send_response(404)
            self.end_headers()
            return
        if not self._check_auth():
            return
        rid = self.path[len("/reminders/") :].strip("/")
        parsed = self._read_json_body()
        if parsed is None:
            return
        sched = get_active_reminder_scheduler()
        action = str(parsed.get("action") or "dismiss").lower().strip()
        if action == "snooze":
            delay_s = float(parsed.get("delay_s") or parsed.get("snooze_s") or 300.0)
            updated = sched.snooze(rid, delay_s=delay_s)
        elif action == "dismiss":
            updated = sched.dismiss(rid)
        else:
            self._send_json(400, {"error": f"Unknown action {action!r}"})
            return
        if updated is None:
            self._send_json(404, {"error": f"Reminder {rid!r} not found"})
            return
        CHINTU_COMMAND_QUEUE.put({"reminder_sync": True})
        self._send_json(200, {"reminder": updated.to_dict(now_ts=sched.now_fn()), **sched.status_snapshot()})

    def do_DELETE(self):
        if not self.path.startswith("/reminders/"):
            self.send_response(404)
            self.end_headers()
            return
        if not self._check_auth():
            return
        rid = self.path[len("/reminders/") :].strip("/")
        sched = get_active_reminder_scheduler()
        updated = sched.cancel(rid)
        if updated is None:
            self._send_json(404, {"error": f"Reminder {rid!r} not found"})
            return
        CHINTU_COMMAND_QUEUE.put({"reminder_sync": True})
        self._send_json(200, {"reminder": updated.to_dict(now_ts=sched.now_fn()), **sched.status_snapshot()})


def start_chintu_server(
    port: Optional[int] = None,
    host: Optional[str] = None,
    auth_token: Optional[str] = None,
) -> Optional[ChintuHTTPServer]:
    bind_host = host or os.environ.get("CHINTU_HOST", "127.0.0.1")
    bind_port = int(port if port is not None else os.environ.get("CHINTU_PORT", "8765"))
    token = os.environ.get("CHINTU_TOKEN", "") if auth_token is None else auth_token
    if bind_host not in _LOOPBACK_HOSTS and not token:
        raise ValueError(f"Refusing to bind non-loopback host {bind_host!r} without CHINTU_TOKEN")
    try:
        srv = ChintuHTTPServer((bind_host, bind_port), ChintuRequestHandler, auth_token=token)
        t = threading.Thread(target=srv.serve_forever, daemon=True)
        t.start()
        return srv
    except Exception as exc:
        print(f"[Chintu Server] Warning: Could not bind {bind_host}:{bind_port}: {exc}")
        return None
