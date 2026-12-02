# Research: battle art (background + monsters)

**Question:** how does the ROM lay out the battle background and the
monster sprites, so the engine can draw real battles?

## The capture (pinned)

A real battle was reached by A/B-spamming the intro (the scripted
FloatEye encounter):

- `data/field/battle_capture/float_eyes_5960.png` (+ `.vram`) — the
  battle just settled; **deterministic** (a second run reproduced it at
  0 px).
- `data/field/battle_capture/float_eyes_6200.png` (+ `.vram`) — the
  settled state with the command windows.

The screen shows: blue sky with clouds, a wooden plank floor, three
FloatEye sprites, Cecil, and the two command windows
("FloatEye 3" / "Cecil 200/200").

## Established layout (from `btlgfx/ppu.asm`)

- `LoadBattleBGGfx @91d2`: 3bpp background tiles → VRAM **$4010**;
  tilemap `$5800`, flipped copy **$5c00** (0x480 bytes = 18 rows × 32
  16-bit entries).
- `LoadMonsterGfx @8eca` composes monster tiles into slots given by
  `MonsterVRAMPtrs`/`BossTileCountTbl`.
- `InitScrollHDMA` / `UpdateFlyingHDMA` drive **per-scanline BG scroll**
  and the battle gradient.

## Finding: direct pixel matching fails

Decoding the VRAM tiles at $4010 as 4bpp and matching every 8x8 block of
the capture (monster area, background area) against every VRAM tile
under a free index→colour map produced **0 matches**.  The battle screen
is colour-mathed (HDMA gradient / the sky), so an 8x8 block does not map
to one palette — displayed colours differ per scanline.  libretro does
not expose CGRAM, so a screen-side colour solution is not available.

## Next probes (ordered)

1. **Structural match instead of colour match**: compare *index-shape*
   histograms (per-tile counts of each index) between the capture's
   8x8 blocks and the VRAM tiles; shape is colour-math invariant.
   That gives the tile indices of the monsters; then compare those
   indices with `monsterGraphics{1..5}` banks (the rip's expanded
   64 B/tile form) to pin the composition.
2. **Implement the gradient**: fit a per-row gain from the capture and
   reproduce the battle background from the rip (tiles+layout) with the
   fitted scanline gain; guard with a tolerance, then tighten.
3. **CGRAM access**: a debug snes9x build or a savestate parser could
   read CGRAM directly; that would make exact validation possible
   (savestates are zlib blobs and contain the PPU state).

Until then the battle UI draws real data and rules with placeholder art
(monster names/HP bars, a two-band backdrop).

## Shape-matching attempt (per-row equality invariant)

A matcher was tried that compares each 8x8 screen block to every VRAM 4bpp
tile using only the **within-row equality pattern** (invariant under a
per-scanline colour transform): **0 of 555 blocks matched**.  That rules
out a simple global colour map and points at a per-scanline *scroll*
(HDMA) misalignment as well: the tiles are not 8x8-aligned on screen.
Next: fit the BG vertical scroll per scanline from the capture (the
`UpdateScrollRegs`/HDMA tables), then re-run the matcher; or read CGRAM
from a savestate.

## CGRAM via savestate (new capability)

`tools/retro_dump.c` can now dump the core savestate
(`FF4_STATE_OUT` + `FF4_STATE_AT=<frame>`); `retro_serialize` gives the
full PPU state including CGRAM.  For the pinned battle (frame 6200,
823409-byte state):

- a 512-byte block at state offset **0x1f759** contains **all 22**
  distinct colours of the battle screen converted to BGR555;
- converting the screen pixels back through that table leaves
  **24853 / 57344 px (43%) unmapped** -> the battle display applies
  colour math (gradient/darkening), confirming the earlier hypothesis;
- matching the mapped 8x8 index blocks against VRAM 4bpp tiles still
  gives **0/576** exact matches, so either the CGRAM block is not the
  live CGRAM in order (the state may store it byte-swapped or as a copy)
  or the BG tile/map bases differ from `$4010`/`$5800`.

Next probes: try byte-swapped CGRAM; locate the exact `CGADD`/CGRAM
fields in the state chunk structure (snes9x serialises named chunks);
then re-run the index-block matcher with the corrected table and bases.

## Probe 3 result (CGRAM alignment)

A brute force over 512-byte state offsets 0x1F400..0x1F960, both byte
orders, three tile bases (`$0000`/`$4000`/`$4010`) and both tilemaps
(`$5800`/`$5C00`) reached only **24%** agreement at best: the 512-byte
block is not the live CGRAM in display order (snes9x stores the PPU
state in named chunks; the block may be a copy or a differently ordered
array).  The next probe is to parse the snes9x state chunk headers and
read the actual `CGADD`/CGRAM fields, then rerun this matcher.

## Definitive finding (savestate chunk format)

The snes9x libretro state is chunked as `TAG:<6 digits>:<payload>`, and
**the six digits are DECIMAL, not hex** (`PPU:002652:` = 2652 bytes).
Chunks: NAM, CPU, REG, **PPU (2652 B)**, DMA, VRA (64 KiB), RAM (128 KiB),
SRA (512 KiB), FIL, SND, CTL, TIM.

- The **live CGRAM inside the PPU chunk does NOT contain the battle
  screen's colours** (only 4 of 22): the screen is post-colour-math.
- The 512-byte block in RAM that held all 22 colours is the game's
  **staged palette buffer** (FF4 builds palettes in WRAM and DMAs them),
  i.e. the *post-computation* palette, not CGRAM.
- Therefore a pixel-exact battle-background/monster decode requires
  reproducing FF4's battle **colour math / HDMA gradient**, not just the
  palette.  That is the next engineering milestone (fixed-point per
  scanline: the `$2101`-area colour-math registers are driven from
  `UpdateScrollRegs`/HDMA tables).

Conclusion: battle art cannot be finished by palette probing; it needs
the colour-math pipeline.  The capture, the state dumper and the chunk
parser findings are pinned for that work.

## Colour-math research (this pass)

`btlgfx/btlgfx.asm`:
- `UpdateColorMath @fc3e` drives only the *flash/transparency* effects
  (`$ef87`, COLDATA at `$e0`/`$f433-$f435`, CGADSUB via `SetColorMath`),
  not a per-scanline gradient.
- `InitScrollHDMA @ebd2` builds the per-scanline HDMA tables:
  `ScrollHDMATbl` (21 bytes of table pointers), then `$7d14`/`$7994`/
  `$8094`/`$8314`/`$8af4` rows filled with decrementing BG3/BG2/…
  v-scroll values (`$fe - row`), i.e. the battle backgrounds are
  **scrolled per scanline by HDMA**, on top of CGRAM + colour math.
- The battle gradient therefore comes from the HDMA-scrolled BG layer
  (with its own CGRAM entries), not from a static tilemap.

To finish battle art the engine needs a small **scanline compositor**:
per row, apply the HDMA v-scroll table to the BG tile fetch, sample
CGRAM, then apply CGADSUB/COLDATA.  The data (tables, captures, state
dumper) is pinned; this is the next milestone's engineering scope.
