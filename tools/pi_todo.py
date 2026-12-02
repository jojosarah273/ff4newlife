#!/usr/bin/env python3
"""Bridge between docs/todos.json and the pi rpiv-todo extension.

rpiv-todo stores its list as a `custom` session entry:

    {"type":"custom","customType":"rpiv-todo-state",
     "data":{"tasks":[{"id","subject","status","description",...}],"nextId"}}

and @dumbmice/pi-todo-loop keeps the agent running while tasks are pending.
This tool mirrors our backlog into that entry (`sync`) and back (`pull`), so
the human sees the same list in /todos and the loop sees our open work.

  tools/pi_todo.py sync     docs/todos.json -> session entry
  tools/pi_todo.py pull     latest session entry -> docs/todos.json states
  tools/pi_todo.py show     print the latest session entry's tasks
"""
import json, os, sys, time, uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DB = ROOT / "docs/todos.json"
STATE = "rpiv-todo-state"
MAP_OUT = {"done": "completed", "doing": "in_progress",
           "open": "pending", "ready": "pending", "blocked": "pending"}
MAP_IN = {"completed": "done", "in_progress": "doing",
          "pending": "ready", "deleted": "open"}


def session_path():
    p = os.environ.get("PI_SESSION_FILE")
    if not p or not Path(p).exists():
        return None
    return Path(p)


def entries(path):
    out = []
    with open(path) as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            try:
                out.append(json.loads(line))
            except json.JSONDecodeError:
                continue
    return out


def latest_state(path):
    last = None
    for e in entries(path):
        if e.get("type") == "custom" and e.get("customType") == STATE:
            last = e
    return last


def to_tasks(db):
    tasks, next_id = [], 1
    for i, t in enumerate(db["todos"]):
        tid = i + 1
        next_id = tid + 1
        desc = t.get("notes", "")
        if t.get("guard"):
            desc = (desc + f"  [guard: {t['guard']}]").strip()
        tasks.append({
            "id": tid,
            "subject": t["title"],
            "status": MAP_OUT.get(t["state"], "pending"),
            "description": desc,
            "activeForm": t["title"],
            "metadata": {"todo_id": t["id"], "priority": t.get("priority", 5),
                         "type": t.get("type", "feature"),
                         "depends": t.get("depends", [])},
        })
    return {"tasks": tasks, "nextId": next_id}


def cmd_sync():
    path = session_path()
    if not path:
        print("[pi-todo] no PI_SESSION_FILE (not in a pi session); skipped")
        return 0
    data = to_tasks(json.loads(DB.read_text()))
    cur = latest_state(path)
    if cur and cur.get("data") == data:
        print("[pi-todo] already in sync"); return 0
    all_e = entries(path)
    parent = all_e[-1].get("id") if all_e else None
    entry = {"type": "custom", "customType": STATE, "data": data,
             "id": uuid.uuid4().hex[:8], "parentId": parent,
             "timestamp": time.strftime("%Y-%m-%dT%H:%M:%S.000Z", time.gmtime())}
    with open(path, "a") as f:
        f.write(json.dumps(entry) + "\n")
    n = len(data["tasks"])
    print(f"[pi-todo] synced {n} tasks into the session ({sum(1 for t in data['tasks'] if t['status']!='completed')} open)")
    return 0


def cmd_pull():
    path = session_path()
    if not path:
        print("[pi-todo] no session"); return 1
    st = latest_state(path)
    if not st:
        print("[pi-todo] no todo state in this session"); return 1
    db = json.loads(DB.read_text())
    by_title = {t["title"]: t for t in db["todos"]}
    changed = 0
    for task in st["data"]["tasks"]:
        t = by_title.get(task["subject"])
        if not t:
            continue
        new = MAP_IN.get(task["status"], t["state"])
        if new != t["state"]:
            t["state"] = new
            changed += 1
    DB.write_text(json.dumps(db, indent=2) + "\n")
    print(f"[pi-todo] pulled {changed} state changes from the session")
    return 0


def cmd_show():
    path = session_path()
    st = latest_state(path) if path else None
    if not st:
        print("(no session state)"); return 1
    for t in st["data"]["tasks"]:
        print(f"{t['id']:>3} {t['status']:<11} {t['subject'][:60]}")
    return 0


if __name__ == "__main__":
    cmd = sys.argv[1] if len(sys.argv) > 1 else "show"
    sys.exit({"sync": cmd_sync, "pull": cmd_pull, "show": cmd_show}[cmd]())
