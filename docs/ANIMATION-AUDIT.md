# Animation audit (frame-by-frame vs the emulator)

Method: the debug ROM (`third_party/ff4`, `SKIP_INTRO`) boots into any map
(`DEBUG_START_MAP/X/Y`, `tools/emu_warp.py`).  `tools/retro_dump` captures
consecutive snes9x frames; the region of interest is hashed per frame to get
the real cadence, which is then compared with the engine.

## Measured so far

* **Player walk** — pinned from `field/move.asm @a884` and
  `field/sprite.asm @b20f`: `$7b` increments **once per moving frame** and the
  pose is `($7b >> 3) & 3`, i.e. a pose change every **8 moving frames**
  (7.5 Hz), with the `$06` 1-px body dip lasting one pose.  The engine now uses
  `phase = (walk_anim >> 3) & 3`, `walk_anim` advancing only on successful
  steps; the previous 2-px cadence flickered at 30 Hz (the "jerky" report).
* **Movement rates** — `PlayerSpeedTbl = 0,1,2,1,3,3,3` (vehicle id) indexes
  `PlayerMoveRateTbl = 1,2,4,8` px/frame, added to the `$5a`/`$5c` scroll
  accumulators at 60 fps; the map cell changes when the low nibble wraps
  (`MapSizeMask`).  On foot = 1 px/frame, which is what the engine does.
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

## Camera (fixed)

`update_camera_sm()` used `ax & ~15` - a CELL-quantized camera - so the
background jumped one 16-px tile while the sprite slid inside the cell. That
is the "the animation happens and then the sprite is in the next tile" report.
The camera now follows the actor's pixel position (`cam = ax`), the way the
SNES scroll registers (`$5a`/`$5c`) do.  Measured at 1:1 zoom: the background
shifts exactly **1 px every frame** while walking (4 consecutive frame pairs),
and `[pos]` traces show `ay` advancing 1 px/frame.
