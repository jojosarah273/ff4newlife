# TODO — field scene

Ordered. Everything at the top of a section is blocked on the item above it.

## 0. Recovery: COMPLETE · Playable layer: DONE (see docs/AUDIT.md)

The truncation incident is fully recovered (all guards green, sprite sweep
338/338).  The playable layer now joins the verified game stack to the
ROM-faithful renderer:

- **done** walk / warps / exits, talk (real NPC lines, paged), chests
  (real items via the 0xFE records), on-enter event scripts through the
  verified event VM (0xFF records), the real menu engine, save/load,
  scripted-input testing through real SDL events (`FF4_KEYS`).
  Guard: `tools/verify_play.py`.  Demo: `./demo.sh`.
- **battle loop + UI: DONE** (guard `verify_battle_scene.py`).
  **Monster stats: FIXED** — the rip's stat fields are indices into the
  stat-group table; the loader resolves them and
  `verify_monster_stats.py` matches 224/224 against the ROM.
- **next 1 — battle art fidelity (IN PROGRESS).** A real battle capture
  is pinned (`data/field/battle_capture/`, deterministic) and the layout
  is established (tiles $4010, tilemap $5800/$5c00, per-scanline HDMA).
  Direct pixel matching fails because the screen is colour-mathed;
  `docs/RESEARCH-BATTLE-ART.md` lists the next probes (shape matching,
  fitted gradient, CGRAM via a savestate parse).
- **NPC behaviour: started.** NPCs now **block the party** (the ROM's
  CheckPlayerMove tests the NPC map; our movement only checked tiles)
  and **face the player when spoken to** (opposite of the player's
  facing).  Both in `verify_play.py`, with the collision guard
  demonstrated failing first.  Remaining: random-walk AI
  (`MoveNPCs @c00c`), speed bits `$0901`, and the `$090a`/`$0edc`
  visibility switch rules (needs the switch table initialised, which
  depends on the game's boot event).
- **character stat pipeline: DONE & GUARDED.** `ff4_calc_stats` is a full
  recompute (the asm reloads CharProp and clears the mod block); it used
  to *accumulate* derived fields, so every menu equip change doubled
  defence.  `tools/verify_char_stats.py` recomputes the five modified
  stats from the rip's equipment rows + the ROM's `EquipStatTbl`
  independently, checks the derived defence/magic blocks and the clamp
  quirk, and the dump is taken after TWO calc calls (idempotence).
  Demonstrated failing first (def 54 vs 27), then 14/14 rows clean.
- **level-up / EXP: DONE & GUARDED.** `ff4_exp_apply_db` ports
  `LevelUp @f02e` + `LevelUpHPMP @f0cd`: the per-character LevelUpProp
  row (stat bits with the amount-7 "lowers by 1" quirk, HP/MP gains with
  the RNG variance and caps 9999/999) and the cumulative EXP thresholds.
  The battle win rewards now use it.  `tools/verify_levelup.py`: the 13
  tables are byte-identical in the ROM, and 740/740 level rows replay
  against an independent python model (RNG included).  Demonstrated
  failing first (HP 421 vs 409 with a wrong shift), then clean.
- **next 3 — the core/platform split.** Move the playable state machine
  out of `world_view.c` into `src/engine/field_scene.c` so the null
  platform, SDL and a future Android host drive the same tick.
- **next 4 — the mode-7 world composer** (underground water palette +
  the `$2400→screen` packing; docs/WATER-ANIM.md).
- **after that**: the remaining event actions (shop/inn/cinema), the
  opening sequence on the real renderer, then battle/AI depth.

## 1. ~~Animated tiles~~ **DONE**

Runtime: per-phase map composites `<id>.png + <id>.f1..f3.png` (185 maps),
swapped every 8 frames exactly like `TfrBGAnimGfx @cb5f`
(`phase = ($7a & 0x18) >> 3`).  Compositing per phase keeps BG2 under BG1 by
construction - the failed overlay approach is gone.  Animated *front* tiles
(waterfalls, ts3 t69 / ts5 t51-52) get phase-matched overhangs
`<id>.fover1..3.png`.  `FF4_NOANIM=1` pins phase 0 for comparisons.
Guards: `tools/verify_animation.py` (engine == composite per phase, changes
confined to animated cells, natural cadence, NOANIM control stable).

Remaining animation work is *world* water/lava (item 1a) and *palette*
animation (item 5).

## 1a. ~~World-map water~~ MEASURED - slower than expected, deferred

Dense VRAM sampling while STANDING on the world map (frames 1050-1470,
`FF4_VRAM_EVERY=2`) shows the truth: the water "wave" is a **dither
re-step - one visible rotation per ~256 frames per buffer** (the earlier
"sweeping wave, 15 entries/frame" was the intro flyover SCROLLING, not
water).  Mechanism confirmed: `LoadWaterGfx` caches the 8bpp water chunk
tiles (mode-7 tiles 0x100-0x103 at VRAM 0x4000, and 0xF4-0xF7 at 0x3D00),
`UpdateWaterAnim` rotates 8-byte runs per `WaterShiftX/Y`, `TfrWaterGfx`
re-uploads.  Byte-exact reproduction needs the runtime CHUNK COMPOSER (the
0x80/0x25 double-dither art the game builds at VRAM 0x4000+), which is part
of the native tile renderer (item 5).  The VISIBLE underground lava glow
(`UpdateLavaPal`) IS done - see `docs/ACCOMPLISHED.md` 7f.

## 1b. ~~The empty-layout maps~~ **DONE** (see `docs/ACCOMPLISHED.md` 7e)

BONUS, also done: the layout GROUPS.  `mapLayouts2` is the group-1
(underground/moon) layout table - `DecodeSubTilemap @feba` selects it via
`layoutMSB | $1701`, the same `$1701` as the trigger groups.  The engine now
renders `<id>.g1.*` automatically when entering from the underground/moon
(127 maps exported).  Group 0 is EMULATOR-PROVEN: the intro airship scene ==
map 381, 386/390 cells of its VRAM tilemap.  Guard:
`tools/verify_layout_group.py`.

The rip's mapLayouts1/2 are EMPTY for every layout whose data range crosses a
ROM bank boundary (63 of 384 ids, 27 maps affected, map 27 a live warp
target).  `tools/ff4_layout_rom.py` decodes the `sub_tilemap` segment straight
from the ROM (`SubTilemapPtrs` @17/8000, ff4-map RLE: value = byte&0x7f,
count = next+1), matches the rip byte-for-byte on all 308 non-empty entries,
and fills the gaps -> `data/layout_rom.json`, used by the exporter
automatically.  Also: `mapLayouts2` is the GROUP-1 layout table (ids 0..127,
base 18/8000, selected by layoutMSB or entering from underground/moon) - the
engine still renders group-0 layouts everywhere, which is wrong for
underground towns; wiring group selection is part of item 3 (NPC/entry
variants).

## 2. Arrival events

Trigger records carry an `event` id (e.g. Baron `(16,31)` → event 102). Today it
is only logged. It must start `triggerScript[event]` through the event VM so
first-visit scenes and scripted map changes happen.

Acceptance: warping into Baron town runs event 16; the intro sequence advances.

---

## 3. Per-cell priority (`pri`)

The overhang layer is currently a pre-baked PNG from the sub-sprite `front` bit.
Replace with the tilemap priority bit (`0x2000`) tracked **per cell and per
layer**, so bridges, archways and roofs occlude exactly where the game does.

Acceptance: walk under a bridge and an archway; the sprite is hidden only while
the priority cell covers it.

---

## 4. NPC visibility and scripts

* `CheckNPCSwitch` gating (`switch0`/`switch1` vs the NPC switch table
  `initNPCSwitch`) — today only two hardcoded story NPCs are filtered.
* The per-NPC draw flag `$090a` / per-cell table `$0edc` (this is also what
  decides hidden/behind-sprite NPCs).
* `npcScript[npc]` on talk, instead of the static `mapDialog` line.
* The alternate NPC set selected by `$0fe5` bit 7 / `$1701` (gfx id + 256).

Acceptance: NPCs appear/disappear exactly as the story advances; talking runs
multi-page and conditional scripts.

---

## 5. Palette animation

`LavaAnimPal` / `TowerAnimBluePal` cycle CGRAM entries. Needs the same treatment
as tile animation: locate, verify, and drive from the frame counter.

---

## 6. Gameplay loop

| item | state |
|---|---|
| random encounters (`mapBattleProbability`, `TriggerRateTbl`) | logic exists in `field_engine.c`, not wired to the viewer |
| battle handoff and return to the same cell | not wired |
| menu reachable from the field (`menu_engine`) | not wired |
| save / load `FF4_GameState` | none |
| new game from ROM (`CharProp`, `CharInitEquip`, switches) | party still hardcoded in `sdl_main.c` |

---

## 7. Harness (do before the big items)

Note: the current per-map sprite sweep is occasionally flaky because it relies on
a screenshot fired N frames after the map transition (`FF4_SHOT_DELAY=20` now).
A real harness with state hashes would remove that class of noise.

`tools/field_harness.py` — tape-driven headless runs with a fixed seed, state
hash per frame and golden comparisons. Warps, collision, NPC cadence and the
message box all have ad-hoc checks now; a single harness would make every future
change provable instead of eyeballed.

---

## Done in this pass (warps + small-map rendering)

* **Duplicate tiles over sub-maps — FIXED.** The `.over.png` (and the opt-in
  anim) overlays were blitted with the *unclipped* source rectangle.  Centring
  a small room makes the camera negative, so the overlay slid relative to the
  map: the room's `front` sub-tiles appeared painted a second time, slightly
  offset (Baron's shops and houses).  The overlay art itself is pixel-identical
  to the map where it is opaque (verified: 8448/8448 px equal), so it was purely
  a positioning bug.  All overlays now use the same clipped rect as the map.
  Guard: `python3 tools/verify_submap_view.py` compares the engine viewport
  against the PNG composite for walkable cells, ignoring sprite pixels.
* **Small maps are centred** on their content box with black around them, in
  classic and expanded view (`docs/TODO.md` item was "per-cell priority").
* **Warps**: `MapTriggers2` is trigger *group 1* for maps 0..127 (not maps
  256..383) — 27 maps had no warps at all without it; the map stack is now
  pushed on world->submap and pops back onto the world; chest (`0xFE`) and
  script (`0xFF`) records are no longer treated as warps.
  Guard: `python3 tools/ff4_warp_audit.py` (byte-level ROM decode, reachability).
