# Emulator ground truth: the debug ROM warp

Problem: our engine renders maps from extracted data; a wrong tileset, palette
or layout choice can look plausible but differ from the SNES.  Comparing
engine-to-export cannot catch a *shared* mistake, so the original game is the
only arbiter.

## The debug ROM

`third_party/ff4` assembles `ff4-en-debug.sfc` (`SKIP_INTRO=1`): the normal
new-game init, but the scripted intro is skipped and the game boots straight
into the field.  Its start is six immediate operands in `field/field.asm`:

```
lda #DEBUG_START_MAP / sta $1700      ; 0/1/2 = overworld/underground/moon
lda #DEBUG_START_X   / sta $1706      ; start cell
lda #DEBUG_START_Y   / sta $1707
```

`include/const.inc` defines the three values (default `3,14,16` = Town of
Baron).  Rebuild with `make -C third_party/ff4 ff4-en-debug`.

`$1700` uses **0/1/2 for the three world maps**, so sub-map ids are the ROM's
own numbering (our `data/maps/0` = ROM `$1700=3`); verify per map, do not
assume the +3 offset holds everywhere.

## Capturing any map

```
python3 tools/emu_warp.py <rom_map> [x] [y] [out.png] [frames]
```

It patches a copy of the debug ROM (the `A9 03 8D 00 17 …` pattern) and runs
`tools/retro_dump` with the title route Start (150) → A (260), saving the last
frame.  A snes9x capture at frame 560 of `$1700=3` shows *Town of Baron*
pixel-for-pixel, which is the ground truth for our map 0.

## Comparing

Engine capture for the same cell:

```
FF4_WARPTO=0 FF4_MAPX=14 FF4_MAPY=16 FF4_SHOT_READY=1 FF4_MAXFRAMES=200 \
  FF4_SHOT=/tmp/eng.png ./build/ff4
```

Baron matches the SNES (same tiles, palettes and layout); the map-name window
must be excluded from colour statistics or it skews them.
