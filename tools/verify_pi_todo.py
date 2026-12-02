#!/usr/bin/env python3
"""Guard: every backlog Todo is present and valid in the pi rpiv-todo state.

Mirrors the extension's own validation (state/replay.ts isTaskDetails):
tasks[] with integer id, string subject, status in {pending,in_progress,
completed,deleted}, and integer nextId.  Compares against docs/todos.json so
the extension list can never drift from the backlog.

SKIP when there is no pi session (fresh clone / CI).
"""
import json, os, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
STATES = {"pending", "in_progress", "completed", "deleted"}
MAP_OUT = {"done": "completed", "doing": "in_progress",
           "open": "pending", "ready": "pending", "blocked": "pending"}


def main():
    sp = os.environ.get("PI_SESSION_FILE")
    if len(sys.argv) > 1 and sys.argv[1] == "--file":
        sp = sys.argv[2]
    if not sp or not Path(sp).exists():
        print("[pi-todo] SKIP (no pi session file)"); return 0
    last = None
    for line in open(sp):
        try:
            e = json.loads(line)
        except json.JSONDecodeError:
            continue
        if e.get("type") == "custom" and e.get("customType") == "rpiv-todo-state":
            last = e
    if not last:
        print("[pi-todo] FAIL no rpiv-todo-state entry in the session"); return 1
    tasks = last.get("data", {}).get("tasks")
    nid = last.get("data", {}).get("nextId")
    if not isinstance(tasks, list) or not isinstance(nid, int):
        print("[pi-todo] FAIL malformed state entry"); return 1
    bad = 0
    for t in tasks:
        if not (isinstance(t.get("id"), int) and isinstance(t.get("subject"), str)
                and t.get("status") in STATES):
            bad += 1
            print(f"[pi-todo] FAIL invalid task {t!r}")
    db = json.loads((ROOT / "docs/todos.json").read_text())["todos"]
    want = {t["id"] for t in db}
    got = {t.get("metadata", {}).get("todo_id") for t in tasks}
    missing, extra = want - got, got - want
    for m in sorted(missing):
        print(f"[pi-todo] FAIL missing todo in the extension list: {m}"); bad += 1
    for x in sorted(g for g in extra if g):
        print(f"[pi-todo] FAIL stale todo in the extension list: {x}"); bad += 1
    byid = {t["id"]: t for t in db}
    for t in tasks:
        tid = t.get("metadata", {}).get("todo_id")
        if tid in byid and t["status"] != MAP_OUT.get(byid[tid]["state"], "pending"):
            print(f"[pi-todo] FAIL status drift: {tid} {t['status']} != {byid[tid]['state']}")
            bad += 1
    print(f"[pi-todo] {len(tasks)} tasks in the extension list, "
          f"{sum(1 for t in tasks if t['status'] != 'completed')} open, "
          f"{'OK' if not bad else 'FAILED'}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
