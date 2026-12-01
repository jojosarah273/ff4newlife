# TODO — current plan (audited)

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
| save / load | done | `play` |

## Next milestones, in order

1. **Menu item use (consumables)** — `itemConsumable` effect byte →
   heal/status/revive, with the target selection.  Source:
   `battle/item.asm` (or `menu/item.asm`) + the effect table.  Guard: use
   a potion through `ff4_menu_input` and check HP/status/inventory, then
   verify the ammunition count decrement; compare the healed amount to an
   independent ROM model (power + variance).
2. **NPC switch visibility** — `CheckNPCSwitch @c3ef` reads
   `npc_switches[$12E0 + (switch0>>3) + 0x20*(world)]` bit
   `switch0 & 7`; needs the boot switch table (`initNPCSwitch` from the
   ROM) to be loaded so a new game shows the right cast.  Guard: engine
   visibility vs an independent ROM decode for all 383 maps / 1223 NPCs.
3. **Battle art** — the pinned capture
   (`data/field/battle_capture/`) proves the battle screen; the
   background is colour-mathed.  Probes in `docs/RESEARCH-BATTLE-ART.md`
   (shape matching; CGRAM via savestate parse; fitted gradient).
4. **Mode-7 world composer** — the underground water palette and the
   `$2400→screen` packing (`docs/WATER-ANIM.md`).
5. **Core/platform split** — move the playable state machine from
   `world_view.c` into `src/engine/field_scene.c`; the SDL host and a
   null/Android host then drive one `tick(input)`.
6. **Battle depth** — spells/ATB actions, monster AI scripts
   (`monsterAction`), multi-target, statuses in battle (the engine has
   the rules; the UI/wiring is partial).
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
