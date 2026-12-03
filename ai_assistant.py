#!/usr/bin/env python3
"""
Gemma-Bot AI Command Interface
------------------------------
Send natural language prompts or structured JSON commands to Gemma-Bot in Webots.

Usage:
  # Quick single commands:
  python3 ai_assistant.py "nod yes and smile"
  python3 ai_assistant.py "look left and act surprised"
  python3 ai_assistant.py "tell me a joke"
  python3 ai_assistant.py "go to sleep"
  
  # Interactive conversation mode:
  python3 ai_assistant.py -i
  
  # Direct JSON command:
  python3 ai_assistant.py --json '{"mood": "LOVE", "gesture": "wiggle", "speech": "I love robotics!"}'
"""

import sys
import os
import json
import time
import urllib.request
import urllib.error
import argparse

import config
from intent_parser import create_intent_parser, parse_keyword_intent
from reminders import ReminderScheduler, ReminderStore, format_due_human

SERVER_URL = config.BOT_BASE_URL

def _auth_headers(extra=None):
    headers = dict(extra or {})
    if config.BOT_AUTH_TOKEN:
        headers["X-Bot-Token"] = config.BOT_AUTH_TOKEN
    return headers


def send_command(cmd_dict):
    """Sends a JSON command dict to Gemma-Bot in Webots."""
    url = f"{SERVER_URL}/command"
    data = json.dumps(cmd_dict).encode("utf-8")
    req = urllib.request.Request(url, data=data, headers=_auth_headers({"Content-Type": "application/json"}))
    try:
        with urllib.request.urlopen(req, timeout=config.CLI_COMMAND_TIMEOUT_SECONDS) as resp:
            return json.loads(resp.read().decode("utf-8"))
    except urllib.error.URLError as e:
        print(f"❌ Connection error: Could not reach Gemma-Bot at {SERVER_URL}.")
        print("   Make sure Webots is running with the 'gemma_bot.wbt' world loaded!")
        return None

def get_robot_status():
    """Gets the current status of Gemma-Bot from Webots."""
    url = f"{SERVER_URL}/status"
    req = urllib.request.Request(url, headers=_auth_headers())
    try:
        with urllib.request.urlopen(req, timeout=config.CLI_STATUS_TIMEOUT_SECONDS) as resp:
            return json.loads(resp.read().decode("utf-8"))
    except Exception:
        return None

def parse_natural_language_intent(prompt, parser=None):
    """
    Translates natural language instructions (English, Telugu, Tanglish) into validated
    Gemma-Bot commands using the configured LLM provider with keyword fallback.
    """
    active_parser = parser or create_intent_parser()
    return active_parser.parse(prompt)


def execute_reminder_intent(cmd, store=None, now_ts=None):
    """Executes a parsed reminder_* intent via controller HTTP if reachable, else offline SQLite."""
    action = cmd.get("action", "")
    if not str(action).startswith("reminder_"):
        return None

    rem = dict(cmd.get("reminder") or {})
    # Prefer live controller /reminders endpoint when running
    if store is None:
        try:
            if action == "reminder_list":
                req = urllib.request.Request(f"{SERVER_URL}/reminders", headers=_auth_headers())
                with urllib.request.urlopen(req, timeout=config.CLI_STATUS_TIMEOUT_SECONDS) as resp:
                    return json.loads(resp.read().decode("utf-8"))
            if action == "reminder_create":
                body = {
                    "title": rem.get("title") or "Reminder",
                    "in_s": rem.get("delay_s"),
                    "due_at": rem.get("due_at"),
                    "recurrence": rem.get("recurrence") or "none",
                    "source": "cli",
                }
                req = urllib.request.Request(
                    f"{SERVER_URL}/reminders",
                    data=json.dumps(body).encode("utf-8"),
                    headers=_auth_headers({"Content-Type": "application/json"}),
                    method="POST",
                )
                with urllib.request.urlopen(req, timeout=config.CLI_COMMAND_TIMEOUT_SECONDS) as resp:
                    return json.loads(resp.read().decode("utf-8"))
            if action in ("reminder_snooze", "reminder_dismiss", "reminder_cancel"):
                list_req = urllib.request.Request(f"{SERVER_URL}/reminders", headers=_auth_headers())
                with urllib.request.urlopen(list_req, timeout=config.CLI_STATUS_TIMEOUT_SECONDS) as resp:
                    snap = json.loads(resp.read().decode("utf-8"))
                items = snap.get("reminders") or []
                active = snap.get("active_reminder")
                if action == "reminder_dismiss":
                    target_id = active["id"] if active else (items[0]["id"] if items else None)
                    if target_id:
                        req = urllib.request.Request(
                            f"{SERVER_URL}/reminders/{target_id}",
                            data=json.dumps({"action": "dismiss"}).encode("utf-8"),
                            headers=_auth_headers({"Content-Type": "application/json"}),
                            method="PATCH",
                        )
                        with urllib.request.urlopen(req, timeout=config.CLI_COMMAND_TIMEOUT_SECONDS) as resp:
                            return json.loads(resp.read().decode("utf-8"))
                    return {"action": action, "speech": "No reminder is ringing right now.", **snap}
                if action == "reminder_snooze":
                    target_id = active["id"] if active else (items[0]["id"] if items else None)
                    if target_id:
                        req = urllib.request.Request(
                            f"{SERVER_URL}/reminders/{target_id}",
                            data=json.dumps({"action": "snooze", "delay_s": float(rem.get("delay_s") or 300.0)}).encode("utf-8"),
                            headers=_auth_headers({"Content-Type": "application/json"}),
                            method="PATCH",
                        )
                        with urllib.request.urlopen(req, timeout=config.CLI_COMMAND_TIMEOUT_SECONDS) as resp:
                            return json.loads(resp.read().decode("utf-8"))
                    return {"action": action, "speech": "There is no active reminder to snooze.", **snap}
                if action == "reminder_cancel":
                    q = str(rem.get("query") or "").strip().lower()
                    matches = items if q in ("all", "everything", "*") else ([r for r in items if q in r["title"].lower()] if q else items[:1])
                    cancelled = []
                    for r in matches:
                        del_req = urllib.request.Request(
                            f"{SERVER_URL}/reminders/{r['id']}",
                            headers=_auth_headers(),
                            method="DELETE",
                        )
                        with urllib.request.urlopen(del_req, timeout=config.CLI_COMMAND_TIMEOUT_SECONDS) as resp:
                            cancelled.append(json.loads(resp.read().decode("utf-8")).get("reminder"))
                    return {"action": action, "cancelled": cancelled, "speech": f"Cancelled {len(cancelled)} reminder(s)."}
        except Exception:
            pass

    active_store = store or ReminderStore()
    owns_store = store is None
    sched = ReminderScheduler(
        store=active_store,
        now_fn=(lambda: float(now_ts)) if now_ts is not None else time.time,
    )
    try:
        if action == "reminder_create":
            rec = sched.create(
                title=str(rem.get("title") or "Reminder"),
                in_s=rem.get("delay_s"),
                due_at=rem.get("due_at"),
                recurrence=str(rem.get("recurrence") or "none"),
                source="cli",
            )
            now = sched.now_fn()
            return {
                "action": action,
                "reminder": rec.to_dict(now_ts=now),
                "speech": cmd.get("speech") or f"Reminder set: {rec.title} ({format_due_human(rec.effective_due_at, now_ts=now)}).",
                **sched.status_snapshot(),
            }
        if action == "reminder_list":
            items = sched.list_active(include_done=False)
            now = sched.now_fn()
            return {
                "action": action,
                "reminders": [r.to_dict(now_ts=now) for r in items],
                "speech": "You have no active reminders." if not items else f"{len(items)} active reminder(s).",
            }
        if action == "reminder_snooze":
            updated = sched.snooze(delay_s=float(rem.get("delay_s") or 300.0))
            return {"action": action, "reminder": updated.to_dict() if updated else None, "speech": cmd.get("speech") or "Snoozed."}
        if action == "reminder_dismiss":
            updated = sched.dismiss()
            return {"action": action, "reminder": updated.to_dict() if updated else None, "speech": cmd.get("speech") or "Dismissed."}
        if action == "reminder_cancel":
            cancelled = active_store.cancel_by_query(str(rem.get("query") or ""))
            return {"action": action, "cancelled": [r.to_dict() for r in cancelled], "speech": f"Cancelled {len(cancelled)} reminder(s)."}
    finally:
        if owns_store:
            active_store.close()
    return None

def main():
    parser = argparse.ArgumentParser(description="Gemma-Bot AI Command Interface")
    parser.add_argument("prompt", nargs="*", help="Natural language command (e.g. 'nod yes and smile')")
    parser.add_argument("-i", "--interactive", action="store_true", help="Start interactive AI chat shell")
    parser.add_argument("--json", type=str, help="Send raw JSON command directly")
    parser.add_argument("--status", action="store_true", help="Print current Gemma-Bot status")
    parser.add_argument("--reminders", action="store_true", help="List persisted offline/online reminders")
    args = parser.parse_args()

    if args.reminders:
        res = execute_reminder_intent({"action": "reminder_list"}) or {}
        items = res.get("reminders") or []
        if not items:
            print("No active reminders.")
        else:
            for r in items:
                print(f"  • [{r['id']}] {r['title']} ({r['status']}, {r.get('effective_due_iso')})")
        return

    if args.status:
        st = get_robot_status()
        if st:
            print("🤖 Gemma-Bot Status:")
            for k, v in st.items():
                print(f"  • {k}: {v}")
        else:
            print("❌ Gemma-Bot is offline. Start the simulation in Webots first.")
        return

    if args.json:
        try:
            cmd = json.loads(args.json)
            res = send_command(cmd)
            if res:
                print(f"✅ Executed JSON command: {cmd}")
        except Exception as e:
            print(f"Invalid JSON: {e}")
        return

    if args.interactive:
        print("=" * 60)
        print("🤖 Gemma-Bot Interactive AI Shell")
        print("Type commands like:")
        print("  - 'nod yes and smile'")
        print("  - 'shake your head no'")
        print("  - 'look left and act surprised'")
        print("  - 'tell me a joke'")
        print("  - 'go to sleep'")
        print("Type 'exit' or 'quit' to stop.")
        print("=" * 60)
        while True:
            try:
                line = input("\n👤 You: ").strip()
                if not line:
                    continue
                if line.lower() in ("exit", "quit", "q"):
                    break
                cmd = parse_natural_language_intent(line)
                if str(cmd.get("action", "")).startswith("reminder_"):
                    r_res = execute_reminder_intent(cmd)
                    if r_res and r_res.get("speech"):
                        cmd["speech"] = r_res["speech"]
                    send_command({k: v for k, v in cmd.items() if k in ("mood", "gesture", "speech")})
                    print(f"🤖 Gemma-Bot: \"{cmd.get('speech', '')}\"")
                    continue
                res = send_command(cmd)
                if res:
                    sp = cmd.get("speech", "")
                    if sp:
                        print(f"🤖 Gemma-Bot: \"{sp}\" [Mood: {cmd.get('mood')}, Gesture: {cmd.get('gesture')}]")
                    else:
                        print(f"🤖 Gemma-Bot: [Mood: {cmd.get('mood')}, Gesture: {cmd.get('gesture')}, Gaze: {cmd.get('gaze')}]")
            except (KeyboardInterrupt, EOFError):
                print("\nExiting.")
                break
        return

    # Single prompt via command line arguments
    if args.prompt:
        user_prompt = " ".join(args.prompt)
        cmd = parse_natural_language_intent(user_prompt)
        if str(cmd.get("action", "")).startswith("reminder_"):
            r_res = execute_reminder_intent(cmd)
            if r_res and r_res.get("speech"):
                cmd["speech"] = r_res["speech"]
            send_command({k: v for k, v in cmd.items() if k in ("mood", "gesture", "speech")})
            print(f"🤖 Gemma-Bot: \"{cmd.get('speech', '')}\"")
            return
        res = send_command(cmd)
        if res:
            sp = cmd.get("speech", "")
            if sp:
                print(f"🤖 Gemma-Bot: \"{sp}\" [Mood: {cmd.get('mood')}, Gesture: {cmd.get('gesture')}]")
            else:
                print(f"🤖 Gemma-Bot: [Mood: {cmd.get('mood')}, Gesture: {cmd.get('gesture')}, Gaze: {cmd.get('gaze')}]")
    else:
        parser.print_help()

if __name__ == "__main__":
    main()
