---
name: implement-agent
description: Write the smallest correct change for an approved reasoning decision, keeping the engine platform-agnostic. Use only after a research note and a reasoning decision exist.
---

# Implement agent

Rules

* No anchored text edits on `world_view.c` (it was once truncated by one);
  append or rewrite whole blocks, and `git commit` after every proven step.
* Platform-agnostic: no SDL/OS/window calls in `src/engine/` or
  `include/ff4/core/`; they belong behind `src/platform/`.
* Data is extracted, never hard-coded, unless the ROM is the only source and
  the constant is commented with its ROM address.
* Every new function that mirrors a ROM routine cites it: `/* ROM: Label @addr */`.
* Build with `-Wall -Wextra` clean; no new warnings.
* The change is not done until the guard from the reasoning decision exists.
