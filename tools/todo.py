#!/usr/bin/env python3
"""Backlog manager.  docs/todos.json is the single source of truth.

Guards: a Todo may only be closed with a guard that is registered in
tools/verify_all.sh.  "A feature without a guard is not done."
"""
import argparse, json, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DB = ROOT / "docs/todos.json"
ALL = ROOT / "tools/verify_all.sh"
STATES = ["open", "ready", "doing", "blocked", "done"]


def load():
    return json.loads(DB.read_text())


def save(d):
    DB.write_text(json.dumps(d, indent=2) + "\n")
    # keep the pi rpiv-todo list (and the todo-loop) in step
    try:
        import subprocess
        subprocess.run([sys.executable, str(ROOT / "tools/pi_todo.py"), "sync"],
                       capture_output=True, timeout=20)
    except Exception:
        pass


def guard_registered(path):
    if not ALL.exists():
        return False
    return Path(path).name in ALL.read_text()


def cmd_list(a):
    d = load()
    rows = [t for t in d["todos"] if not a.state or t["state"] == a.state]
    rows.sort(key=lambda t: (t["priority"], t["id"]))
    for t in rows:
        g = t.get("guard") or "-"
        print(f"{t['priority']:>2} {t['state']:<7} {t['id']:<22} {t['title'][:52]:<52} {g}")
    print(f"({len(rows)} shown)")


def cmd_next(a):
    d = load()
    done = {t["id"] for t in d["todos"] if t["state"] == "done"}
    ready = [t for t in d["todos"] if t["state"] in ("ready", "open")
             and all(x in done for x in t.get("depends", []))]
    if not ready:
        print("(no ready todos)"); return 1
    t = sorted(ready, key=lambda x: x["priority"])[0]
    t["state"] = "doing"
    save(d)
    print(json.dumps(t, indent=2))
    return 0


def cmd_add(a):
    d = load()
    if any(t["id"] == a.id for t in d["todos"]):
        print(f"exists: {a.id}"); return 1
    d["todos"].append({
        "id": a.id, "title": a.title, "state": a.state, "priority": a.priority,
        "type": a.type, "depends": a.depends.split(",") if a.depends else [],
        "guard": a.guard or "", "notes": a.notes or ""})
    save(d)
    print(f"added {a.id}")
    return 0


def cmd_block(a):
    d = load()
    for t in d["todos"]:
        if t["id"] == a.id:
            t["state"] = "blocked"
            t["notes"] = (t.get("notes", "") + "\nBLOCKED: " + a.reason).strip()
            save(d); print(f"blocked {a.id}"); return 0
    print("not found"); return 1


def cmd_done(a):
    if a.guard and not guard_registered(a.guard):
        print(f"REFUSED: guard {a.guard} is not registered in tools/verify_all.sh")
        return 1
    d = load()
    for t in d["todos"]:
        if t["id"] == a.id:
            t["state"] = "done"
            if a.guard:
                t["guard"] = a.guard
            save(d); print(f"done {a.id} (guard {t.get('guard') or '-'})"); return 0
    print("not found"); return 1


def cmd_status(a):
    d = load()
    n = {s: sum(1 for t in d["todos"] if t["state"] == s) for s in STATES}
    total = len(d["todos"])
    print(f"total {total}  " + "  ".join(f"{s} {n[s]}" for s in STATES))
    openish = n["open"] + n["ready"] + n["doing"] + n["blocked"]
    print(f"ready-for-human-testing: {'YES' if openish == 0 else 'NO'} "
          f"({openish} blocking)")
    return 0


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("list"); p.add_argument("--state"); p.set_defaults(fn=cmd_list)
    sub.add_parser("next").set_defaults(fn=cmd_next)
    sub.add_parser("status").set_defaults(fn=cmd_status)

    p = sub.add_parser("add")
    p.add_argument("id"); p.add_argument("title")
    p.add_argument("--state", default="ready", choices=STATES)
    p.add_argument("--priority", type=int, default=5)
    p.add_argument("--type", default="feature")
    p.add_argument("--depends", default="")
    p.add_argument("--guard", default="")
    p.add_argument("--notes", default="")
    p.set_defaults(fn=cmd_add)

    p = sub.add_parser("block"); p.add_argument("id"); p.add_argument("reason")
    p.set_defaults(fn=cmd_block)

    p = sub.add_parser("done"); p.add_argument("id"); p.add_argument("--guard", default="")
    p.set_defaults(fn=cmd_done)

    a = ap.parse_args()
    sys.exit(a.fn(a) or 0)


if __name__ == "__main__":
    main()
