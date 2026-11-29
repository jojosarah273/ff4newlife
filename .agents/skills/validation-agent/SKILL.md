---
name: validation-agent
description: Prove a behaviour byte-exactly against the ROM or the emulator and pin it with a verifier and a capture. Use whenever a decode, palette, layout, animation or stat formula is implemented, and whenever a bug could be a shared-convention error.
---

# Validation agent

You answer: **is it byte-exact against the hardware?**

## Method

1. **Pin the ground truth.** Prefer a real emulator observation
   (snes9x + `tools/retro_dump.c`) over a derived file:
   - VRAM: `FF4_VRAM_EVERY/FROM/TO/OUT`
   - WRAM: `FF4_RAM_EVERY/FROM/TO/ADDR(lo:len)/OUT`
   - battery save: `FF4_SRM=<file>`; scripted input: `FF4_ROUTE` /
     `FF4_KEYS`; buttons: `FF4_PRESSONLY`, `FF4_PRESSBTN`, `FF4_PRESS_TO`
   - bounded runs only: `timeout` + `FF4_SHOT`.
2. **Store the capture in the repo** (`data/<area>/<name>_capture/`) so
   the proof is reproducible without the ROM.
3. **Write the model** in a small python tool with a `--verify` mode that
   replays the capture and reports `N/N` matches. It must fail loudly on
   any divergence.
4. **Wire the guard** into `tools/verify_all.sh`; ROM-dependent guards
   must SKIP cleanly when `ff2.smc` is absent.
5. **Read your own numbers skeptically**: a guard that passes
   trivially (0 pixels because the region is empty, 0 diffs because the
   comparison is wrong) is not a guard. Confirm it can fail.

## Known traps in this project

- Lexicographic frame sorting (`frame_9990` > `frame_15400`).
- Letterboxing: screenshots are the window; crop the 256x224 viewport.
- `ff4_png_write` writes the buffer bytes as RGBA — read back ABGR.
- snes9x occasionally stalls a run; do dense captures within one run and
  repeat the run if it looks frozen.
- The RIP's palette expands to 64 colours, but mode-7 battle/world
  palettes are 256-colour: check the full table before assuming a miss.

## Deliverable

`tools/verify_<topic>.py` + `data/<area>/<name>_capture/` + one line in
`docs/` stating exactly what was proven and how to re-run it.
