# Research: battle monster sprite composition

**Question:** how does the ROM build a monster's battle sprite from the
graphics banks, so the engine can draw real monsters?

## What is established

- The loader is `LoadMonsterGfx @8eca` (`~/DEV/FF4_FROM_SOURCE/ff4/btlgfx/ppu.asm`):
  it reads `MonsterGfxProp` (4 bytes per monster) and copies tile runs to
  VRAM slots `$6ccb`/`$6cd3` (block pointers/counts), with the animation
  loop driven by `MonsterTileFlags`/`MonsterTileLoByteTbl`.  `size` in the
  rip's `monsterGraphicsProperties` selects a `MonsterVRAMPtrs` row.
- The rip exposes per monster: `graphicsBank`, `graphicsPointer`,
  `graphicsIndex1..5`, `size`, `is3bpp`, `palette`.  Example facts:
  - Imp (monster 0): bank 4, pointer 259, indices 0/0/0/0/0, size 1
  - Basilisk (1): bank 0, pointer 2940, index1 30, size 6
  - Eagle (2): bank 4, pointer 355, index5 2, size 3
- The exported banks `data/gfx/gfx/monsterGraphics{1..5}[i].bin` are all
  **multiples of 64 bytes** — i.e. the rip's expanded form (one palette
  index per pixel, 64 B per 8x8 tile), like `mapSpriteGraphics`.
  Bank sizes observed: 2.5 KB up to 17.6 KB per entry; 97 files total.

## Hypothesis to test next

`graphicsPointer` is a **tile index into the bank's expanded tile
stream**; a monster is built from `size`-dependent 16x16 blocks (4 tiles
each) taken at the five `graphicsIndex` offsets, which are *relative
block offsets* into that stream.  The exact block order is what
`MonsterGfxProp` + `MonsterVRAMPtrs` define.

## The probe (next session)

1. Concatenate `monsterGraphics{bank}[i]` in index order per bank and
   confirm the total tile count covers all pointers used by that bank.
2. Render monster 0 (Imp, 259) as a 32x32 from tiles
   `pointer..pointer+15` with the palette `battle_palette_table` entry
   `palette`, and compare against an **emulator battle screenshot** of an
   Imp (capture with a battery save + a scripted walk into a random
   battle).
3. Only after the comparison matches, port the composition to
   `draw_battle()` and add `tools/verify_monster_gfx.py`.

Until then the battle UI draws monster names + HP bars (the rules and
data are real; the art is the open item).

## Validation lead (attempted)

A 7000-frame scripted run with the existing battery save
(`~/DEV/FF4_FROM_SOURCE/ff2.srm`) shows the save resumes **mid-story in
the dwarf castle** (a crystal dialogue), where random battles are
disabled — no battle appeared.  Next attempts, in order:

1. walk the party out of the castle to a battle-enabled map with a
   `FF4_ROUTE` (watch `$85`/battle id in WRAM to detect the transition);
2. or use a different save slot / a save from a dungeon;
3. then capture VRAM `$2400-$25FF` (battle tile slots), the mode-7
   palette area, and the screen for the same frame — that single frame
   settles both the battle-background layout and the monster
   composition.
