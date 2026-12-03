"""Persistent SQLite-backed store for offline and online reminders."""

from dataclasses import dataclass
from datetime import datetime, timedelta, timezone
from pathlib import Path
import sqlite3
import threading
import time
from typing import Any, Dict, List, Optional
import uuid

import config

VALID_STATUSES = frozenset({"pending", "ringing", "snoozed", "done", "cancelled"})


def _local_tz():
    return datetime.now().astimezone().tzinfo or timezone.utc


def _epoch_to_iso(ts: Optional[float]) -> Optional[str]:
    if ts is None:
        return None
    return datetime.fromtimestamp(float(ts), tz=_local_tz()).isoformat(timespec="seconds")


def compute_next_recurrence(due_at: float, recurrence: str, now_ts: Optional[float] = None) -> Optional[float]:
    """Computes the next epoch timestamp for a recurring reminder strictly after now_ts."""
    rec = str(recurrence or "none").strip().lower()
    if not rec or rec == "none":
        return None

    ref = float(now_ts if now_ts is not None else time.time())
    tz = _local_tz()

    if rec.startswith("interval:"):
        try:
            step_s = max(1.0, float(rec.split(":", 1)[1]))
        except ValueError:
            return None
        nxt = float(due_at) + step_s
        if nxt <= ref:
            missed_steps = int((ref - float(due_at)) // step_s) + 1
            nxt = float(due_at) + missed_steps * step_s
        return nxt

    dt = datetime.fromtimestamp(float(due_at), tz=tz)
    if rec == "daily":
        while dt.timestamp() <= ref:
            dt = dt + timedelta(days=1)
        return dt.timestamp()

    if rec == "weekdays":
        while dt.timestamp() <= ref or dt.weekday() >= 5:
            dt = dt + timedelta(days=1)
        return dt.timestamp()

    if rec == "weekly":
        while dt.timestamp() <= ref:
            dt = dt + timedelta(days=7)
        return dt.timestamp()

    return None


@dataclass
class ReminderRecord:
    """Single persisted reminder item."""

    id: str
    title: str
    due_at: float
    recurrence: str = "none"
    status: str = "pending"
    snooze_until: Optional[float] = None
    created_at: float = 0.0
    updated_at: float = 0.0
    source: str = "playground"

    @property
    def effective_due_at(self) -> float:
        if self.status == "snoozed" and self.snooze_until is not None:
            return float(self.snooze_until)
        return float(self.due_at)

    def remaining_seconds(self, now_ts: Optional[float] = None) -> float:
        ref = float(now_ts if now_ts is not None else time.time())
        return round(self.effective_due_at - ref, 1)

    def to_dict(self, now_ts: Optional[float] = None) -> Dict[str, Any]:
        eff = self.effective_due_at
        return {
            "id": self.id,
            "title": self.title,
            "due_at": round(self.due_at, 3),
            "due_iso": _epoch_to_iso(self.due_at),
            "effective_due_at": round(eff, 3),
            "effective_due_iso": _epoch_to_iso(eff),
            "remaining_s": self.remaining_seconds(now_ts=now_ts),
            "recurrence": self.recurrence,
            "status": self.status,
            "snooze_until": round(self.snooze_until, 3) if self.snooze_until is not None else None,
            "created_at": round(self.created_at, 3),
            "updated_at": round(self.updated_at, 3),
            "source": self.source,
        }


class ReminderStore:
    """Thread-safe SQLite reminder repository working identically online and offline."""

    def __init__(self, db_path: Optional[Path] = None) -> None:
        raw_path = config.REMINDERS_DB_PATH if db_path is None else db_path
        self._is_memory = str(raw_path) == ":memory:"
        self.db_path = Path(raw_path) if not self._is_memory else Path(":memory:")
        self._lock = threading.RLock()

        if not self._is_memory:
            self.db_path.parent.mkdir(parents=True, exist_ok=True)
            self._conn = sqlite3.connect(str(self.db_path), check_same_thread=False)
        else:
            self._conn = sqlite3.connect(":memory:", check_same_thread=False)

        self._conn.row_factory = sqlite3.Row
        with self._lock:
            if not self._is_memory:
                self._conn.execute("PRAGMA journal_mode=WAL;")
                self._conn.execute("PRAGMA busy_timeout=3000;")
            self._conn.execute(
                """
                CREATE TABLE IF NOT EXISTS reminders (
                    id TEXT PRIMARY KEY,
                    title TEXT NOT NULL,
                    due_at REAL NOT NULL,
                    recurrence TEXT NOT NULL DEFAULT 'none',
                    status TEXT NOT NULL DEFAULT 'pending',
                    snooze_until REAL,
                    created_at REAL NOT NULL,
                    updated_at REAL NOT NULL,
                    source TEXT NOT NULL DEFAULT 'playground'
                )
                """
            )
            self._conn.execute(
                "CREATE INDEX IF NOT EXISTS idx_reminders_status_due ON reminders(status, due_at, snooze_until)"
            )
            self._conn.commit()

    def close(self) -> None:
        with self._lock:
            self._conn.close()

    @staticmethod
    def _row_to_record(row: sqlite3.Row) -> ReminderRecord:
        return ReminderRecord(
            id=str(row["id"]),
            title=str(row["title"]),
            due_at=float(row["due_at"]),
            recurrence=str(row["recurrence"] or "none"),
            status=str(row["status"]),
            snooze_until=float(row["snooze_until"]) if row["snooze_until"] is not None else None,
            created_at=float(row["created_at"]),
            updated_at=float(row["updated_at"]),
            source=str(row["source"] or "playground"),
        )

    def create(
        self,
        title: str,
        due_at: float,
        recurrence: str = "none",
        source: str = "playground",
        now_ts: Optional[float] = None,
        reminder_id: Optional[str] = None,
    ) -> ReminderRecord:
        clean_title = " ".join(str(title or "Reminder").strip().split())[:140] or "Reminder"
        clean_rec = str(recurrence or "none").strip().lower() or "none"
        now = float(now_ts if now_ts is not None else time.time())
        rid = reminder_id or uuid.uuid4().hex[:10]
        rec = ReminderRecord(
            id=rid,
            title=clean_title,
            due_at=float(due_at),
            recurrence=clean_rec,
            status="pending",
            snooze_until=None,
            created_at=now,
            updated_at=now,
            source=str(source or "playground"),
        )
        with self._lock:
            self._conn.execute(
                """
                INSERT INTO reminders (id, title, due_at, recurrence, status, snooze_until, created_at, updated_at, source)
                VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)
                """,
                (
                    rec.id,
                    rec.title,
                    rec.due_at,
                    rec.recurrence,
                    rec.status,
                    rec.snooze_until,
                    rec.created_at,
                    rec.updated_at,
                    rec.source,
                ),
            )
            self._conn.commit()
        return rec

    def get(self, reminder_id: str) -> Optional[ReminderRecord]:
        with self._lock:
            row = self._conn.execute("SELECT * FROM reminders WHERE id = ?", (str(reminder_id),)).fetchone()
            return self._row_to_record(row) if row is not None else None

    def list(self, include_done: bool = False, limit: int = 50) -> List[ReminderRecord]:
        with self._lock:
            if include_done:
                rows = self._conn.execute(
                    """
                    SELECT * FROM reminders
                    ORDER BY CASE status WHEN 'ringing' THEN 0 WHEN 'snoozed' THEN 1 WHEN 'pending' THEN 2 ELSE 3 END,
                             COALESCE(snooze_until, due_at) ASC
                    LIMIT ?
                    """,
                    (int(limit),),
                ).fetchall()
            else:
                rows = self._conn.execute(
                    """
                    SELECT * FROM reminders
                    WHERE status IN ('pending', 'snoozed', 'ringing')
                    ORDER BY CASE status WHEN 'ringing' THEN 0 ELSE 1 END,
                             COALESCE(snooze_until, due_at) ASC
                    LIMIT ?
                    """,
                    (int(limit),),
                ).fetchall()
            return [self._row_to_record(r) for r in rows]

    def due_reminders(self, now_ts: Optional[float] = None) -> List[ReminderRecord]:
        now = float(now_ts if now_ts is not None else time.time())
        with self._lock:
            rows = self._conn.execute(
                """
                SELECT * FROM reminders
                WHERE status IN ('pending', 'snoozed')
                  AND COALESCE(snooze_until, due_at) <= ?
                ORDER BY COALESCE(snooze_until, due_at) ASC
                """,
                (now,),
            ).fetchall()
            return [self._row_to_record(r) for r in rows]

    def active_ringing(self) -> List[ReminderRecord]:
        with self._lock:
            rows = self._conn.execute(
                "SELECT * FROM reminders WHERE status = 'ringing' ORDER BY updated_at ASC"
            ).fetchall()
            return [self._row_to_record(r) for r in rows]

    def next_pending(self, now_ts: Optional[float] = None) -> Optional[ReminderRecord]:
        with self._lock:
            row = self._conn.execute(
                """
                SELECT * FROM reminders
                WHERE status IN ('pending', 'snoozed')
                ORDER BY COALESCE(snooze_until, due_at) ASC
                LIMIT 1
                """
            ).fetchone()
            return self._row_to_record(row) if row is not None else None

    def mark_ringing(self, reminder_id: str, now_ts: Optional[float] = None) -> Optional[ReminderRecord]:
        now = float(now_ts if now_ts is not None else time.time())
        with self._lock:
            self._conn.execute(
                "UPDATE reminders SET status = 'ringing', updated_at = ? WHERE id = ?",
                (now, str(reminder_id)),
            )
            self._conn.commit()
            return self.get(reminder_id)

    def snooze(self, reminder_id: str, delay_s: float = 300.0, now_ts: Optional[float] = None) -> Optional[ReminderRecord]:
        now = float(now_ts if now_ts is not None else time.time())
        snooze_until = now + max(1.0, float(delay_s))
        with self._lock:
            cur = self._conn.execute(
                """
                UPDATE reminders
                SET status = 'snoozed', snooze_until = ?, updated_at = ?
                WHERE id = ? AND status IN ('pending', 'snoozed', 'ringing')
                """,
                (snooze_until, now, str(reminder_id)),
            )
            self._conn.commit()
            if cur.rowcount == 0:
                return None
            return self.get(reminder_id)

    def dismiss(self, reminder_id: str, now_ts: Optional[float] = None) -> Optional[ReminderRecord]:
        now = float(now_ts if now_ts is not None else time.time())
        with self._lock:
            rec = self.get(reminder_id)
            if rec is None:
                return None
            next_due = compute_next_recurrence(rec.due_at, rec.recurrence, now_ts=now)
            if next_due is not None:
                self._conn.execute(
                    """
                    UPDATE reminders
                    SET status = 'pending', due_at = ?, snooze_until = NULL, updated_at = ?
                    WHERE id = ?
                    """,
                    (next_due, now, rec.id),
                )
            else:
                self._conn.execute(
                    "UPDATE reminders SET status = 'done', snooze_until = NULL, updated_at = ? WHERE id = ?",
                    (now, rec.id),
                )
            self._conn.commit()
            return self.get(rec.id)

    def cancel(self, reminder_id: str, now_ts: Optional[float] = None) -> Optional[ReminderRecord]:
        now = float(now_ts if now_ts is not None else time.time())
        with self._lock:
            cur = self._conn.execute(
                "UPDATE reminders SET status = 'cancelled', snooze_until = NULL, updated_at = ? WHERE id = ?",
                (now, str(reminder_id)),
            )
            self._conn.commit()
            if cur.rowcount == 0:
                return None
            return self.get(reminder_id)

    def cancel_by_query(self, query: str, now_ts: Optional[float] = None) -> List[ReminderRecord]:
        q = str(query or "").strip().lower()
        now = float(now_ts if now_ts is not None else time.time())
        with self._lock:
            active = self.list(include_done=False, limit=200)
            if not active:
                return []
            if q in ("all", "everything", "*"):
                matches = active
            elif not q:
                matches = [active[0]]
            else:
                matches = [r for r in active if q in r.title.lower()]
            cancelled: List[ReminderRecord] = []
            for r in matches:
                updated = self.cancel(r.id, now_ts=now)
                if updated is not None:
                    cancelled.append(updated)
            return cancelled

    def missed_on_boot(self, now_ts: Optional[float] = None, grace_s: float = 60.0) -> List[ReminderRecord]:
        now = float(now_ts if now_ts is not None else time.time())
        cutoff = now - max(0.0, float(grace_s))
        with self._lock:
            rows = self._conn.execute(
                """
                SELECT * FROM reminders
                WHERE status IN ('pending', 'snoozed')
                  AND COALESCE(snooze_until, due_at) < ?
                ORDER BY COALESCE(snooze_until, due_at) ASC
                """,
                (cutoff,),
            ).fetchall()
            return [self._row_to_record(r) for r in rows]
