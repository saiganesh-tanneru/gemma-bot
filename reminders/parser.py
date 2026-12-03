"""Deterministic offline natural-language parser for reminder commands (English + Tanglish)."""

from datetime import datetime, timedelta, timezone
import re
from typing import Any, Dict, Optional

_WEEKDAYS = {
    "monday": 0, "mon": 0,
    "tuesday": 1, "tue": 1, "tues": 1,
    "wednesday": 2, "wed": 2,
    "thursday": 3, "thu": 3, "thurs": 3,
    "friday": 4, "fri": 4,
    "saturday": 5, "sat": 5,
    "sunday": 6, "sun": 6,
}

_UNIT_SECONDS = {
    "s": 1, "sec": 1, "secs": 1, "second": 1, "seconds": 1,
    "m": 60, "min": 60, "mins": 60, "minute": 60, "minutes": 60,
    "nimisham": 60, "nimishalu": 60, "nimishallo": 60,
    "h": 3600, "hr": 3600, "hrs": 3600, "hour": 3600, "hours": 3600,
    "ganta": 3600, "gantalu": 3600, "gantallo": 3600,
    "d": 86400, "day": 86400, "days": 86400,
}

_DISMISS_RE = re.compile(
    r"\b(?:dismiss|acknowledge|stop|clear|silence|turn\s+off)\s+(?:the\s+|this\s+|current\s+)?reminder\b"
    r"|\b(?:i\s+got\s+it|reminder\s+done|dismiss)\b",
    re.IGNORECASE,
)

_SNOOZE_RE = re.compile(
    r"\b(?:snooze(?:\s+(?:the\s+)?reminder)?|remind\s+me\s+again)\b"
    r"(?:\s+(?:for|in))?\s*(?:(\d+(?:\.\d+)?)\s*(s|sec|secs|seconds?|m|min|mins|minutes?|h|hr|hrs|hours?|nimishallo|nimishalu))?",
    re.IGNORECASE,
)

_LIST_RE = re.compile(
    r"\b(?:list|show|check|what\s+are|do\s+i\s+have|any|upcoming)\s+(?:my\s+|all\s+)?reminders?\b"
    r"|\bmy\s+reminders?\b",
    re.IGNORECASE,
)

_CANCEL_RE = re.compile(
    r"\b(?:cancel|delete|remove)\s+(?:the\s+|my\s+)?(?:(all)\s+)?reminders?(?:\s+(?:for|about|to|called))?\s*(.*)$"
    r"|\b(?:cancel|delete|remove)\s+(?:the\s+|my\s+)?(.+?)\s+reminder\b",
    re.IGNORECASE,
)

_REMINDER_TRIGGER_RE = re.compile(
    r"\b(?:remind\s+me|set\s+(?:a\s+|an\s+)?reminder|add\s+(?:a\s+|an\s+)?reminder|create\s+(?:a\s+|an\s+)?reminder|gurthu\s+chey(?:i)?|reminder\s+pettu)\b",
    re.IGNORECASE,
)

_DURATION_RE = re.compile(
    r"\b(?:(?:in|after|for)\s+)?(?:(half\s+an\s+hour|a\s+minute|an\s+hour)|(\d+(?:\.\d+)?)\s*(s|sec|secs|seconds?|m|min|mins|minutes?|h|hr|hrs|hours?|d|days?|nimishallo|nimishalu|nimisham|gantallo|gantalu|ganta))\b",
    re.IGNORECASE,
)

_RECUR_EVERY_INTERVAL_RE = re.compile(
    r"\bevery\s+(\d+)\s*(s|sec|secs|seconds?|m|min|mins|minutes?|h|hr|hrs|hours?)\b",
    re.IGNORECASE,
)
_RECUR_DAILY_RE = re.compile(r"\b(?:every\s+day|daily)\b", re.IGNORECASE)
_RECUR_WEEKDAYS_RE = re.compile(r"\b(?:every\s+weekday|weekdays)\b", re.IGNORECASE)
_RECUR_WEEKLY_RE = re.compile(
    r"\bevery\s+(monday|mon|tuesday|tue|tues|wednesday|wed|thursday|thu|thurs|friday|fri|saturday|sat|sunday|sun|week)\b",
    re.IGNORECASE,
)

_DAY_OFFSET_RE = re.compile(r"\b(today|tomorrow|tonight|repu|day\s+after\s+tomorrow)\b", re.IGNORECASE)
_CLOCK_TIME_RE = re.compile(
    r"\b(?:(?:at|for|ki)\s+)?(\d{1,2})(?::(\d{2}))?\s*(am|pm|a\.m\.|p\.m\.)?\b",
    re.IGNORECASE,
)
_EXPLICIT_CLOCK_RE = re.compile(
    r"\b(?:at|for|ki)\s+(\d{1,2})(?::(\d{2}))?\s*(am|pm|a\.m\.|p\.m\.)?\b"
    r"|\b(\d{1,2}):(\d{2})\s*(am|pm|a\.m\.|p\.m\.)?\b"
    r"|\b(\d{1,2})\s*(am|pm|a\.m\.|p\.m\.)\b",
    re.IGNORECASE,
)


def _now_local(now_dt: Optional[datetime] = None) -> datetime:
    if now_dt is not None:
        if now_dt.tzinfo is None:
            return now_dt.replace(tzinfo=datetime.now().astimezone().tzinfo or timezone.utc)
        return now_dt
    return datetime.now().astimezone()


def format_due_human(due_at: float, now_ts: Optional[float] = None) -> str:
    """Formats a due timestamp into concise human-friendly local speech/UI text."""
    now = float(now_ts if now_ts is not None else datetime.now().astimezone().timestamp())
    tz = datetime.now().astimezone().tzinfo or timezone.utc
    now_dt = datetime.fromtimestamp(now, tz=tz)
    due_dt = datetime.fromtimestamp(float(due_at), tz=tz)
    delta_s = int(round(float(due_at) - now))

    if 0 <= delta_s < 60:
        return f"in {max(1, delta_s)} seconds"
    if 60 <= delta_s < 3600:
        mins = round(delta_s / 60)
        return f"in {mins} minute{'s' if mins != 1 else ''}"

    time_str = due_dt.strftime("%I:%M %p").lstrip("0")
    if due_dt.date() == now_dt.date():
        return f"at {time_str}"
    if due_dt.date() == (now_dt.date() + timedelta(days=1)):
        return f"tomorrow at {time_str}"
    return due_dt.strftime("%b %d at ") + time_str


def _clean_title(raw: str) -> str:
    text = str(raw or "").strip()
    text = re.sub(
        r"^(?:hey\s+chintu[\s,]+|chintu[\s,]+|gemma[\s,]+)?(?:please\s+)?(?:remind\s+me|set\s+(?:a\s+|an\s+)?reminder|add\s+(?:a\s+|an\s+)?reminder|create\s+(?:a\s+|an\s+)?reminder|reminder\s+pettu|gurthu\s+chey(?:i)?)\b[\s,:-]*",
        "",
        text,
        flags=re.IGNORECASE,
    )
    text = re.sub(r"\b(?:nannu|gurthu\s+chey(?:i)?|pettu)\b", "", text, flags=re.IGNORECASE)
    text = re.sub(r"^(?:to|about|for|that|at|on)\s+", "", text.strip(), flags=re.IGNORECASE)
    text = re.sub(r"\s+(?:to|for|at|in|on)\s*$", "", text.strip(), flags=re.IGNORECASE)
    text = " ".join(text.strip(" .,!?\"'").split())
    return text[:140] if text else "Reminder"


def _format_created_speech(title: str, when_str: str) -> str:
    if title == "Reminder":
        return f"Got it, I've set a reminder {when_str}."
    return f"Got it, I'll remind you to {title} {when_str}."


def _parse_clock_hour_minute(match: re.Match, day_hint: Optional[str]) -> Optional[tuple]:
    groups = match.groups()
    if groups[0] is not None:
        h_s, m_s, ampm = groups[0], groups[1], groups[2]
    elif groups[3] is not None:
        h_s, m_s, ampm = groups[3], groups[4], groups[5]
    else:
        h_s, m_s, ampm = groups[6], None, groups[7]

    hour = int(h_s)
    minute = int(m_s) if m_s is not None else 0
    if minute > 59:
        return None

    if ampm:
        ap = ampm.lower().replace(".", "")
        if hour < 1 or hour > 12:
            return None
        if ap == "am":
            hour = 0 if hour == 12 else hour
        elif ap == "pm":
            hour = 12 if hour == 12 else hour + 12
    else:
        if hour > 23:
            return None
        if day_hint == "tonight" and 1 <= hour <= 11:
            hour += 12
    return hour, minute


def parse_reminder_command(text: str, now_dt: Optional[datetime] = None) -> Optional[Dict[str, Any]]:
    """Parses offline natural-language reminder create/list/cancel/snooze/dismiss commands."""
    raw = " ".join(str(text or "").strip().split())
    if not raw:
        return None

    now = _now_local(now_dt)
    now_ts = now.timestamp()

    if _DISMISS_RE.search(raw):
        return {
            "action": "reminder_dismiss",
            "mood": "HAPPY",
            "gesture": "nod",
            "speech": "Reminder dismissed.",
        }

    m_snooze = _SNOOZE_RE.search(raw)
    if m_snooze:
        qty = float(m_snooze.group(1)) if m_snooze.group(1) else 5.0
        unit = (m_snooze.group(2) or "m").lower()
        delay_s = max(5.0, qty * _UNIT_SECONDS.get(unit, 60))
        mins = max(1, round(delay_s / 60))
        label = f"{int(delay_s)} seconds" if delay_s < 60 else f"{mins} minute{'s' if mins != 1 else ''}"
        return {
            "action": "reminder_snooze",
            "delay_s": delay_s,
            "mood": "HAPPY",
            "gesture": "nod",
            "speech": f"Snoozed for {label}.",
        }

    if _LIST_RE.search(raw):
        return {
            "action": "reminder_list",
            "mood": "THINKING",
            "gesture": "curious",
        }

    m_cancel = _CANCEL_RE.search(raw)
    if m_cancel:
        all_flag = m_cancel.group(1)
        tail_q = m_cancel.group(2) or m_cancel.group(3) or ""
        query = "all" if all_flag else tail_q.strip(" .,!?\"'")
        return {
            "action": "reminder_cancel",
            "query": query,
            "mood": "NEUTRAL",
            "gesture": "nod",
        }

    if not _REMINDER_TRIGGER_RE.search(raw):
        return None

    working = raw
    recurrence = "none"
    target_weekday: Optional[int] = None

    m_every_iv = _RECUR_EVERY_INTERVAL_RE.search(working)
    if m_every_iv:
        iv_s = max(5, int(m_every_iv.group(1)) * _UNIT_SECONDS[m_every_iv.group(2).lower()])
        recurrence = f"interval:{iv_s}"
        due_dt = now + timedelta(seconds=iv_s)
        working = working[: m_every_iv.start()] + " " + working[m_every_iv.end() :]
        title = _clean_title(working)
        return {
            "action": "reminder_create",
            "title": title,
            "due_at": due_dt.timestamp(),
            "recurrence": recurrence,
            "mood": "HAPPY",
            "gesture": "nod",
            "speech": f"Got it, I'll remind you to {title} every {m_every_iv.group(1)} {m_every_iv.group(2)}.",
        }

    if _RECUR_WEEKDAYS_RE.search(working):
        recurrence = "weekdays"
        working = _RECUR_WEEKDAYS_RE.sub(" ", working)
    elif _RECUR_DAILY_RE.search(working):
        recurrence = "daily"
        working = _RECUR_DAILY_RE.sub(" ", working)
    else:
        m_wk = _RECUR_WEEKLY_RE.search(working)
        if m_wk:
            recurrence = "weekly"
            day_tok = m_wk.group(1).lower()
            target_weekday = _WEEKDAYS.get(day_tok)
            working = working[: m_wk.start()] + " " + working[m_wk.end() :]

    # Relative duration check ("in 15 minutes", "in half an hour", "10 nimishallo")
    m_dur = _DURATION_RE.search(working)
    has_in_or_unit = False
    if m_dur:
        # Ensure we don't accidentally match bare clock hour without unit (already requires unit in _DURATION_RE)
        has_in_or_unit = True
    if has_in_or_unit and m_dur is not None:
        phrase_unit = (m_dur.group(1) or "").lower()
        if "half" in phrase_unit:
            delay_s = 1800.0
        elif "hour" in phrase_unit:
            delay_s = 3600.0
        elif "minute" in phrase_unit:
            delay_s = 60.0
        else:
            qty = float(m_dur.group(2))
            unit = m_dur.group(3).lower()
            delay_s = max(1.0, qty * _UNIT_SECONDS[unit])

        due_ts = now_ts + delay_s
        working = working[: m_dur.start()] + " " + working[m_dur.end() :]
        title = _clean_title(working)
        when_str = format_due_human(due_ts, now_ts=now_ts)
        return {
            "action": "reminder_create",
            "title": title,
            "due_at": due_ts,
            "recurrence": recurrence,
            "mood": "HAPPY",
            "gesture": "nod",
            "speech": _format_created_speech(title, when_str),
        }

    # Day hint + clock time ("tomorrow at 9am", "at 5:30 pm", "tonight at 8")
    day_hint: Optional[str] = None
    day_offset = 0
    m_day = _DAY_OFFSET_RE.search(working)
    if m_day:
        tok = " ".join(m_day.group(1).lower().split())
        if tok in ("tomorrow", "repu"):
            day_offset = 1
            day_hint = "tomorrow"
        elif tok == "day after tomorrow":
            day_offset = 2
            day_hint = "tomorrow"
        elif tok == "tonight":
            day_hint = "tonight"
        else:
            day_hint = "today"
        working = working[: m_day.start()] + " " + working[m_day.end() :]

    m_clk = _EXPLICIT_CLOCK_RE.search(working)
    if m_clk:
        hm = _parse_clock_hour_minute(m_clk, day_hint)
        if hm is not None:
            hour, minute = hm
            base_date = now.date() + timedelta(days=day_offset)
            if target_weekday is not None:
                days_ahead = (target_weekday - base_date.weekday()) % 7
                base_date = base_date + timedelta(days=days_ahead)
            due_dt = datetime(
                base_date.year, base_date.month, base_date.day, hour, minute, 0, tzinfo=now.tzinfo
            )
            if due_dt <= now and day_offset == 0:
                due_dt = due_dt + timedelta(days=7 if target_weekday is not None else 1)
            if recurrence == "weekdays":
                while due_dt.weekday() >= 5:
                    due_dt = due_dt + timedelta(days=1)

            working = working[: m_clk.start()] + " " + working[m_clk.end() :]
            title = _clean_title(working)
            due_ts = due_dt.timestamp()
            when_str = format_due_human(due_ts, now_ts=now_ts)
            return {
                "action": "reminder_create",
                "title": title,
                "due_at": due_ts,
                "recurrence": recurrence,
                "mood": "HAPPY",
                "gesture": "nod",
                "speech": _format_created_speech(title, when_str),
            }

    return None
