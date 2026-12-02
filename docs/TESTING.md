# Testing notes (testing-agent)

Guard inventory and *demonstrated failures*. A guard that has never
failed is unproven; this file records the demonstration.

| guard | external reference | demonstrated failure |
|---|---|---|
| `ctest`/`unit_tests` | ROM tables, fixed geometry | n/a (pure unit) |
| `palette_tables` | `MapSpritePal` ROM bytes | 488-sprite sweep caught wrong slots |
| `layouts_from_rom` | ROM RLE vs rip | 63 empty layouts, 308/308 match |
| `ff4data_packs` | reference PNGs | caught the `.g1` backdrop bug |
| `field_animation` | per-phase composites | caught the torch-flip bit order (mixed cells) |
| `submap_view` | map PNGs | caught the duplicated overlay (8 views) |
| `layout_group` | `.g1` composite | group selection |
| `bridge_z` | OAM split rule | caught the wrong hide rule |
| `lava_palette` | `LavaAnimPal` | step/cadence/palindrome |
| `water_models` | pinned VRAM/WRAM captures | 99/99 cave steps; 4/4 world phases |
| `world_water` | independent model merge | 0 px on 4 phases; +8/+32 cadence |
| `play` | ROM NPC text/menu rows | caught the dead keyboard handler |
| `battle_scene` | formation data | catches a battle that never resolves |
| `char_stats` | independent ROM model (`EquipStatTbl` + equipment rows) | **demonstrated**: dropping the `def` reset printed `def 54 != 27` for every char; restored and 14/14 clean |
| `npc_switch` | ROM InitNPCSwitch + NPCProp decode (1223 records) | **demonstrated**: ignoring the switch made 448 records report hidden=1 vs ROM 0; restored and 0 maps mismatch |
| `levelup` | ROM LevelUpProp tables + an independent RNG replay | **demonstrated**: changing the HP variance shift printed `421 != 409`; restored and 740/740 clean |
| `monster_stats` | independent ROM decode (0x72380) | **demonstrated**: reintroducing `jarr(ad,i)` printed `engine 18 != ROM 0` for every row; reverted and 224/224 passed |
| `sprite_sweep` | per-sprite ROM render | 338/338 NPCs, 0 mismatched |

## Recurring traps (encode these in new guards)

- Letterboxed screenshots: always crop the 256x224 viewport.
- Numeric frame ordering, never lexicographic.
- A guard that compares the engine to the exporter is *self-consistency*,
  not proof — pin one side to ROM/emulator data.
- Empty regions pass trivially; assert a minimum ink/pixel count.
- Phase pins must actually change the output (assert a diff).

## Guard inventory (generated)

<!-- GUARDS:BEGIN -->
| guard | command |
|---|---|
| `everything` | `#` |
| `unit_tests` | `./build/test_dialog` |
| `ctest` | `bash` |
| `palette_tables` | `python3` |
| `window_font` | `python3` |
| `anim_gfx_data` | `python3` |
| `message_box` | `python3` |
| `layouts_from_rom` | `python3` |
| `ff4data_packs` | `python3` |
| `warp_audit` | `python3` |
| `field_animation` | `python3` |
| `submap_view` | `python3` |
| `lava_palette` | `python3` |
| `layout_group` | `python3` |
| `bridge_z` | `python3` |
| `world_tile_report` | `python3` |
| `water_models` | `python3` |
| `world_water` | `python3` |
| `play` | `python3` |
| `full_game` | `python3` |
| `char_stats` | `python3` |
| `spells` | `python3` |
| `npc_switch` | `python3` |
| `levelup` | `python3` |
| `battle_scene` | `python3` |
| `monster_stats` | `python3` |
| `ai_data` | `python3` |
| `ai_conds` | `python3` |
| `rom_triggers` | `python3` |
| `romhack` | `python3` |
| `visual_corpus` | `python3` |
| `text_expand` | `python3` |
| `pi_todo_sync` | `python3` |
| `emu_warp` | `python3` |
| `audit_project` | `python3` |
| `release` | `python3` |
| `sprite_sweep` | `python3` |
<!-- GUARDS:END -->
