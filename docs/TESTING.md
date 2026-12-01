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
