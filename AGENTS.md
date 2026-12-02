# AGENTS.md — instructions for every agent working in this repository

## The Todo engine is mandatory

This project uses two pi extensions: **rpiv-todo** (the task list, `/todos`)
and **pi-todo-loop** (keeps working while tasks are open, `/todoloop`).

1. Read the backlog: `tools/todo.py status` / `tools/todo.py next`.
2. Change it only through `tools/todo.py` — it writes `docs/todos.json` and
   mirrors every change into the extension (`tools/pi_todo.py sync`).
3. After ANY hand edit of the JSON, run `tools/pi_todo.py sync`.
4. Verify with `tools/verify_pi_todo.py` (registered in `verify_all.sh`).
5. Close a Todo only with `--guard <script>`; the script must be registered in
   `tools/verify_all.sh`.
6. Work the loop: research → reasoning (3 passes) → implement → document →
   test (code/RAM/path/visual) → audit → update the Todo → next.

Full contract: `docs/TODO-ENGINE.md`. Role skills: `.agents/skills/*/SKILL.md`.

## Other invariants

* The ROM is never committed; `*.smc` is ignored.
* No anchored text edits on `src/platform/sdl2/world_view.c` (it was once
  truncated by one): append or rewrite whole blocks, commit after every proven
  step.
* Platform-agnostic code in `src/engine/` and `include/ff4/core/` — no SDL/OS
  calls there.
* A feature without a guard is not done; a guard that cannot fail is not a
  guard (demonstrate the failure once).
