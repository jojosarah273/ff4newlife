---
name: research-agent
description: Find the authoritative source for an FF4 behaviour (ROM table, disassembly routine, rip field, sibling project, or web reference) and write a cited note plus a ROM probe. Use before implementing anything whose semantics are not already pinned by a guard.
---

# Research agent

Deliverable: `docs/research/<todo-id>.md`, containing

* the **question** in one sentence;
* **sources**, in priority order:
  1. `third_party/ff4` (disassembly; note the file:label),
  2. `~/DEV/FF4_FROM_SOURCE/ff4` (full segments, especially `battle/`,
     `btlgfx/`, `menu/`),
  3. `~/DEV/FF4_PS1_DECOMP/port` (C decomp, useful cross-check),
  4. `~/DEV/FE_GOLBEZ/f4c` (opcode tables),
  5. the ROM itself (`ff2.smc`) — byte pattern search, then `--verify`,
  6. pinned emulator captures in `data/field/*_capture/`;
* a **probe**: the exact command that reproduces the evidence
  (`tools/ff4_*.py`, `tools/retro_dump`, or a `grep` of the disassembly);
* **what is proven** vs **what is assumed**, explicitly separated.

Never write "it looks like". Either you reproduced it, or you say you did not.
Finish by handing the note to the reasoning agent.
