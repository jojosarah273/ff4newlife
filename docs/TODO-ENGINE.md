# The Todo engine (pi extensions) — contract for every agent

Two pi extensions are installed:

* **@juicesharp/rpiv-todo** (`todo` tool + `/todos`) keeps the session task
  list.
* **@dumbmice/pi-todo-loop** (`/todoloop`) keeps the agent working while that
  list has open tasks, and stops when it is clear.

## Rules (MUST follow, including after a compaction)

1. `docs/todos.json` is this project's source of truth. Change it ONLY through
   `tools/todo.py` (`add`, `done`, `block`, `next`, `status`), which writes the
   JSON **and** mirrors it into the extension.
2. Every change must end with a successful `tools/pi_todo.py sync`.
   `tools/todo.py` does this automatically; if you edited the JSON by hand, run
   it yourself.
3. Verify with `tools/verify_pi_todo.py` (also in `./tools/verify_all.sh`).
   It fails when a Todo is missing from the extension list, stale, or has a
   drifting status.
4. Close a Todo only with a guard: `tools/todo.py done <id> --guard <script>`
   refuses a guard that is not registered in `tools/verify_all.sh`.
5. New issue found while testing → `tools/todo.py add ...` immediately, then
   keep working through `tools/todo.py next` until `status` reports
   `ready-for-human-testing: YES`.

## How the mirror works

`tools/pi_todo.py` appends a `custom` entry of type `rpiv-todo-state` to the
pi session file (`$PI_SESSION_FILE`):

```json
{"type":"custom","customType":"rpiv-todo-state",
 "data":{"tasks":[{"id":1,"subject":"…","status":"pending",
                   "metadata":{"todo_id":"ai-wiring", …}}],"nextId":20},
 "id":"…","parentId":"…","timestamp":"…"}
```

This is the same envelope `rpiv-todo` writes from the `todo` tool, so `/todos`,
the overlay and the replay path read it. `tools/pi_todo.py pull` copies status
changes made through the `todo` tool back into `docs/todos.json`.

## When there is no session

`PI_SESSION_FILE` is unset outside pi (CI, a fresh clone): `sync` prints a
notice and the guard prints `SKIP`. Never fail a build for a missing session.
