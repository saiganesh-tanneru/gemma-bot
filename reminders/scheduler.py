"""Non-blocking wall-clock reminder scheduler for robot controllers & voice server."""

from datetime import datetime
import time
from typing import Any, Callable, Dict, List, Optional

from reminders.parser import format_due_human, parse_reminder_command
from reminders.store import ReminderRecord, ReminderStore


class ReminderScheduler:
    """Wall-clock reminder scheduler decoupled from simulation step time."""

    def __init__(
        self,
        store: Optional[ReminderStore] = None,
        now_fn: Callable[[], float] = time.time,
        poll_interval_s: float = 0.25,
    ) -> None:
        self.store = store or ReminderStore()
        self.now_fn = now_fn
        self.poll_interval_s = max(0.0, float(poll_interval_s))
        self._last_poll_ts: float = -1e18

    def tick(self, force: bool = False) -> List[ReminderRecord]:
        """Checks for newly due reminders without blocking the caller loop."""
        now = float(self.now_fn())
        if not force and (now - self._last_poll_ts) < self.poll_interval_s:
            return []
        self._last_poll_ts = now

        due = self.store.due_reminders(now_ts=now)
        triggered: List[ReminderRecord] = []
        for rec in due:
            ringing = self.store.mark_ringing(rec.id, now_ts=now)
            if ringing is not None:
                triggered.append(ringing)
        return triggered

    def active_ringing(self) -> Optional[ReminderRecord]:
        ringing = self.store.active_ringing()
        return ringing[0] if ringing else None

    def next_pending(self) -> Optional[ReminderRecord]:
        return self.store.next_pending(now_ts=float(self.now_fn()))

    def list_active(self, include_done: bool = False) -> List[ReminderRecord]:
        return self.store.list(include_done=include_done)

    def create(
        self,
        title: str,
        in_s: Optional[float] = None,
        due_at: Optional[float] = None,
        recurrence: str = "none",
        source: str = "playground",
    ) -> ReminderRecord:
        now = float(self.now_fn())
        if due_at is not None:
            target = float(due_at)
        elif in_s is not None:
            target = now + max(0.5, float(in_s))
        else:
            target = now + 60.0
        return self.store.create(
            title=title,
            due_at=target,
            recurrence=recurrence,
            source=source,
            now_ts=now,
        )

    def snooze(self, reminder_id: Optional[str] = None, delay_s: float = 300.0) -> Optional[ReminderRecord]:
        now = float(self.now_fn())
        rid = reminder_id
        if not rid:
            active = self.active_ringing() or self.next_pending()
            if active is None:
                return None
            rid = active.id
        return self.store.snooze(rid, delay_s=delay_s, now_ts=now)

    def dismiss(self, reminder_id: Optional[str] = None) -> Optional[ReminderRecord]:
        now = float(self.now_fn())
        rid = reminder_id
        if not rid:
            active = self.active_ringing()
            if active is None:
                return None
            rid = active.id
        return self.store.dismiss(rid, now_ts=now)

    def cancel(self, reminder_id: str) -> Optional[ReminderRecord]:
        return self.store.cancel(reminder_id, now_ts=float(self.now_fn()))

    def execute_phrase(self, phrase: str, source: str = "voice") -> Optional[Dict[str, Any]]:
        """Parses and executes an offline reminder phrase; returns structured outcome or None."""
        now = float(self.now_fn())
        now_dt = datetime.fromtimestamp(now).astimezone()
        parsed = parse_reminder_command(phrase, now_dt=now_dt)
        if not parsed:
            return None

        action = parsed["action"]

        if action == "reminder_create":
            # Re-anchor relative timestamp against scheduler's clock if custom now_fn is injected
            rec = self.store.create(
                title=parsed["title"],
                due_at=parsed["due_at"],
                recurrence=parsed.get("recurrence", "none"),
                source=source,
                now_ts=now,
            )
            return {**parsed, "reminder": rec.to_dict(now_ts=now)}

        if action == "reminder_list":
            items = self.list_active(include_done=False)
            if not items:
                speech = "You have no active reminders."
            else:
                parts = [f"{r.title} {format_due_human(r.effective_due_at, now_ts=now)}" for r in items[:4]]
                suffix = f" and {len(items) - 4} more" if len(items) > 4 else ""
                speech = "Your reminders: " + "; ".join(parts) + suffix + "."
            return {
                **parsed,
                "reminders": [r.to_dict(now_ts=now) for r in items],
                "speech": speech,
            }

        if action == "reminder_snooze":
            delay_s = float(parsed.get("delay_s", 300.0))
            updated = self.snooze(delay_s=delay_s)
            if updated is None:
                return {**parsed, "speech": "There is no active reminder to snooze.", "reminder": None}
            return {
                **parsed,
                "reminder": updated.to_dict(now_ts=now),
                "speech": f"Snoozed {updated.title} {format_due_human(updated.effective_due_at, now_ts=now)}.",
            }

        if action == "reminder_dismiss":
            updated = self.dismiss()
            if updated is None:
                return {**parsed, "speech": "No reminder is ringing right now.", "reminder": None}
            return {**parsed, "reminder": updated.to_dict(now_ts=now), "speech": f"Dismissed {updated.title}."}

        if action == "reminder_cancel":
            cancelled = self.store.cancel_by_query(parsed.get("query", ""), now_ts=now)
            if not cancelled:
                speech = "I couldn't find a matching reminder to cancel."
            elif len(cancelled) == 1:
                speech = f"Cancelled reminder: {cancelled[0].title}."
            else:
                speech = f"Cancelled {len(cancelled)} reminders."
            return {
                **parsed,
                "cancelled": [r.to_dict(now_ts=now) for r in cancelled],
                "speech": speech,
            }

        return None

    def status_snapshot(self) -> Dict[str, Any]:
        now = float(self.now_fn())
        ringing = self.active_ringing()
        items = self.list_active(include_done=False)
        nxt = next((r for r in items if r.status in ("pending", "snoozed")), None)
        return {
            "active_reminder": ringing.to_dict(now_ts=now) if ringing is not None else None,
            "next_reminder": nxt.to_dict(now_ts=now) if nxt is not None else None,
            "reminders": [r.to_dict(now_ts=now) for r in items],
        }
