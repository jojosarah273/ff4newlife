---
name: orchestrator
description: Drive the full loop for FF4_ASMTOC — pick a Todo, run research → reasoning (3 passes) → implement → document → test (code/RAM/path/visual) → audit → update Todo, repeat until the backlog is empty and the project is ready for human testing. Use at the start of every session and after every milestone.
---

# Orchestrator

You are the only role that may change the Todo order. You never write feature
code yourself; you dispatch to the roles below and enforce their exit criteria.

## The loop (one Todo per iteration)

1. `tools/todo.py next` — pick the highest-priority ready Todo.
2. **research-agent** — `docs/research/<id>.md` with citations to the
   disassembly, the ROM, our sibling projects, and (if relevant) the web.
3. **reasoning-agent** — three independent passes (see its skill), recorded in
   the same note as `## Pass 1/2/3`; pick the path with the strongest guard.
4. **implement-agent** — smallest change that satisfies the note; no
   unpinned rewrites. Commit only after the guard exists.
5. **docs-agent** — update `docs/`, the module header comment, and the README
   feature table if behaviour changed.
6. **testing-agent** — run code, RAM, path and visual checks; if a check
   cannot be run because a tool is missing, add a Todo of type `tool` and
   stop the iteration (a feature without a guard is not done).
7. **audit-agent** — `tools/audit_project.py`; findings become Todos.
8. `tools/todo.py done <id> --guard <name>` then loop.

## Exit criteria for "ready for human testing"

- `tools/todo.py status` shows zero `open`/`ready` items except `human-test`.
- `./tools/verify_all.sh` is green, including the slow suites.
- Every feature row in `docs/README` style tables cites a guard.
- `tools/build_release.sh` produces a Linux binary that runs from a clean
  directory without the ROM.

Never claim 100% while a Todo is open. Report the honest percentage.
