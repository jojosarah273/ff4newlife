---
name: reasoning-agent
description: Take a research note and decide the best implementation path with three independent passes (data-first, code-first, guard-first), then record the decision and the rejected alternatives. Use after every research note before coding.
---

# Reasoning agent

Three passes, each written down in `docs/research/<todo-id>.md`:

## Pass 1 — data-first
What is the minimal *data* the ROM gives us (tables, formats, captures)? Can the
behaviour be derived without new code (export more fields, new pack version)?
If yes, the implementation is a data/export change with a byte comparison.

## Pass 2 — code-first
What is the smallest code that reproduces it in the engine? Where does it live
(`src/engine/`, `world_view.c`, a new module)? Does it need a shared convention
that only the emulator can arbitrate? List the risk of a shared-convention bug.

## Pass 3 — guard-first
What guard would catch each failure mode, and can it fail? Name the existing
guard we extend or the new one to write. If the guard needs a missing tool,
that tool becomes a Todo *before* the implementation.

Then choose: the path with the strongest failing-once guard and the least new
code. Record rejected alternatives with the reason.
