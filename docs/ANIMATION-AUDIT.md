# Animation audit (frame-by-frame vs the emulator)

Method: the debug ROM (`third_party/ff4`, `SKIP_INTRO`) boots into any map
(`DEBUG_START_MAP/X/Y`, `tools/emu_warp.py`).  `tools/retro_dump` captures
consecutive snes9x frames; the region of interest is hashed per frame to get
the real cadence, which is then compared with the engine.

## Measured so far

* **Player walk** — snes9x frames 420–480 at Baron show a 4-phase leg cycle
  advancing with movement.  The engine now uses `phase = (move_phase >> 2) & 3`
  (distance-locked) with the 1-px body bob on the middle phases; verified by
  three distinct actor frames in six captures.
* **World ocean** — an ocean block at (99,83) changes on ~42 of 120 captured
  frames, run lengths mostly 1–2 frames, i.e. far faster than the 4-phase /
  8-frame model the engine uses.  This is the "water is completely wrong"
  report; `water-world-cadence` tracks the fix.

## To measure (each becomes a pinned cadence + guard)

| system | counter / rule to extract | status |
|---|---|---|
| world ocean + lava shimmer | `TfrBGAnimGfx` slots, per-slot period | measured, wrong |
| field water | `UpdateWaterAnim` tables | todo |
| cave water | `UpdateCaveWaterGfx` + `CaveWaterTbl` | earlier 99/99 byte model |
| torches / smoke | `BGAnimTbl` rows | todo |
| NPC walk/step | NPC movement counter | todo |
| battle idle/attack | monster scripts | todo |
| menu cursor blink | frame counter | todo |

Every row needs: emulator capture, extracted rule, engine implementation, and
a guard that fails when the cadence is off by one frame.
