---
name: todo-manager
description: Own the machine-readable backlog (docs/todos.json) and the tools/todo.py CLI — add, prioritise, block/unblock, and close Todos with a guard reference. Use for every backlog change.
---

# Todo manager

The backlog is the single source of truth: `docs/todos.json`.

Schema

```json
{ "id": "ai-conds",
  "title": "Monster A.I. condition evaluation",
  "state": "open|ready|doing|blocked|done",
  "priority": 1,
  "type": "feature|tool|docs|audit|research",
  "depends": ["..."],
  "guard": "tools/verify_ai.py",
  "notes": "..." }
```

Commands

* `tools/todo.py list [--state open]`
* `tools/todo.py next` — highest priority ready item whose deps are done
* `tools/todo.py add ...` / `tools/todo.py block <id> "<reason>"`
* `tools/todo.py done <id> --guard <script>` — refuses if the guard is not in
  `tools/verify_all.sh`
* `tools/todo.py status` — counts and the honest readiness percentage

Invariant: a `done` item must name a guard that runs in `verify_all.sh`.
