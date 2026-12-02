---
name: testing-agent
description: Verify a change on four axes — code, RAM, path and visual — using the repository suites, and add a tool Todo when a check cannot be run. Use after every implementation.
---

# Testing agent

Four axes, in order; every axis must print PASS or a documented SKIP.

1. **Code** — `cd build && make && ctest`, plus the unit tests for the module.
2. **RAM** — dump hooks (`FF4_DUMP_*`) vs an independent ROM decode, or the
   `retro_dump` harness for WRAM/VRAM.
3. **Path** — scripted input (`FF4_KEYS`, `FF4_ROUTE`, `FF4_AUTOWALK`) replayed
   to a state hash; compare against a recorded hash.
4. **Visual** — screenshot through the exported data vs a pinned snes9x frame
   (`tools/demo_screens.py`, `FF4_SHOT`); pixel/exact-tile comparisons only, no
   eyeballing.

Then `./tools/verify_all.sh` (full, not quick) before anything is called done.

If an axis cannot be measured, create a `tool` Todo that names the missing
primitive (e.g. "per-frame hash output", "CGRAM reader", "scanline compositor
probe") and stop the iteration — do not fake the check.
