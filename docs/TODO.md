# TODO

The machine-readable backlog is `docs/todos.json` (`tools/todo.py list|next|status`).
This page keeps the narrative version. — current plan (audited)

This file is the coordinator's live plan.  A milestone is done only when
its guard exists, is external to the engine, and has been seen to fail.
Everything below was audited against the code on the date of the last
commit.

## State of the union

| area | state | guard |
|---|---|---|
| field rendering (383 maps, groups, animation, bridges, small rooms) | done | `submap_view`, `layout_group`, `field_animation`, `bridge_z` |
| world rendering + water shimmer | done (mode-7 composer open) | `world_water`, `water_models` |
| warps / triggers / exits / map stack | done | `warp_audit`, `play` |
| talk, message box, chests, on-enter scripts | done | `play`, `message_box` |
| menu engine (item/magic/equip/status) | equip DONE; item use open | `ctest`, `play` |
| character stats (base + equipment) | done | `char_stats` |
| level-up / EXP growth | done | `levelup` |
| battle loop (encounters, ATB, commands, victory) | done | `battle_scene` |
| monster stats | done | `monster_stats` |
| NPC collision + talk-facing | done | `play` |
| NPC switch visibility (`CheckNPCSwitch`) | done | `npc_switch` |
| menu equip actions | done | `ctest` |
| save / load | done | `play` |
| whole-game build + loop | done | `full_game` |
| shop buy/sell | done | `ctest`, `play` |
| spell lists (class table) | done | `spells` |
| battle magic UI | done | `battle_scene` |
| save v2 (story state) | done | `play` |
| event battle/shop/inn | done | `play` (shop) |
| story opening (event 16) | runs (WAIT/map/diag) | opt-in `FF4_OPENING` |

## Next milestones, in order

1. **Menu item use (consumables)** — `itemConsumable` effect byte →
   heal/status/revive, with the target selection.  Source:
   `battle/item.asm` (or `menu/item.asm`) + the effect table.  Guard: use
   a potion through `ff4_menu_input` and check HP/status/inventory, then
   verify the ammunition count decrement; compare the healed amount to an
   independent ROM model (power + variance).
2. ~~NPC switch visibility~~ **DONE.** `CheckNPCSwitch @c3ef`:
   visible = bit (gfx_id & 7) of `npc_switches[(gfx_id>>3) +
   0x20*($1701)]`, with the boot table `InitNPCSwitch` (64 bytes).
   The `.npc` files now carry the graphic id (9th field); the engine
   applies the rule (775 visible / 448 hidden).  Guard
   `tools/verify_npc_switch.py`: 1223/1223 records match an independent
   ROM decode (table found byte-identically), demonstrated failing by
   ignoring the switch.  The sprite sweep's reference applies the same
   rule (223 testable NPCs, 0 mismatched).
3. **Battle art** — RESOLVED to a root cause: the savestate chunk format
   is parsed (lengths are decimal), the live CGRAM is in the PPU chunk
   and does NOT contain the screen's colours: the battle display is
   post-**colour-math**.  The 512-byte RAM block holding them is the
   game's staged palette.  Finishing battle art therefore requires
   implementing the battle colour-math/HDMA gradient (the next
   milestone), not more palette probing.  All captures + the chunk
   parser are pinned in `docs/RESEARCH-BATTLE-ART.md`.
4. **Mode-7 world composer** — the underground water palette and the
   `$2400→screen` packing (`docs/WATER-ANIM.md`).
5. **Core/platform split** — move the playable state machine from
   `world_view.c` into `src/engine/field_scene.c`; the SDL host and a
   null/Android host then drive one `tick(input)`.
6. **Battle depth** — magic commands are wired and guarded.  Remaining:
   monster AI scripts (`battle/ai.asm`): `monsterScript[id]` is a
   60-byte condition script and `monsterAction` the action scripts; the
   engine's picker is still a stub (first action only).  The rip blobs
   show 2-byte condition entries + 0xFF terminators; the next probe is
   to decode a known monster's script against its observed behaviour.
7. **Opening sequence on the real renderer** — title art decode
   (`docs/RESEARCH-TITLE.md`), then event 16 through the event VM.
8. **Modern amenities** — arbitrary resolutions (done: window scaling),
   touch controls, Android host (the FREEENTERPRISE_APP pipeline).

## Standing rules

- The emulator/ROM is the arbiter; a guard must pin one side to it.
- Demonstrate each new guard failing once.
- Revert rather than ship unverified; log the next experiment.
- Bounded runs only; no ROM or secrets in git.
- Commit and push every proven step.
