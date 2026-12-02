# Research: the title screen

**Question:** can the boot title be drawn from the rip data?

## Finding (this pass)

`src/core/ff4_gfx.c::ff4_gfx_title_screen` renders
`splashGraphics` + `titlePalette` + `splashTilemap` (2bpp, 32x28) and its
header claims 93.5% pixel-exact against a snes9x frame. **That claim did
not reproduce**: the rendered output is mostly black with scattered
glyphs (see the probe below). The tilemap/graphics/palette pairing or the
2bpp decode is wrong, so the feature was **reverted** rather than shipped
(the project rule).

Reference frame captured from snes9x is pinned at
`data/field/title_capture/snes9x_title.png` (256x224, the real boot
title) so the next attempt has ground truth.

## Probe

```
SDL_VIDEODRIVER=dummy FF4_SHOT=/tmp/title.png FF4_SHOT_DELAY=30 \
  ./build/ff4_world        # (with a title state wired) -> 82.5% match, visibly wrong
```

## Next steps

1. Compare `splashTilemap.bin` / `splashGraphics.bin` against the ROM
   (find the tilemap's real format: 32x28 16-bit entries? the renderer
   assumes one byte per tile at 2bpp).
2. Check `titlePalette` (16 colours? the snes9x frame has ~24 distinct
   colours) and whether the title uses two palettes.
3. Only then wire a `verify_title.py` comparing against the pinned frame
   with a >=97% threshold.

## Probe 2 (this pass)

Facts measured:
- `splashGraphics.bin` 16384 B = 1024 2bpp tiles (or 512 4bpp);
- `splashTilemap.bin` 4096 B = 2048 words -> a **64x32** tilemap;
- `splashPalette.bin` 512 B = **16 palettes of 16 colours** (not one 16-colour
  palette as `ff4_gfx_title_screen` assumed);
- the pinned snes9x frame is 256x224 and contains ~24 distinct colours.

Tried: 32x28 windows at x offsets 0..32 (step 4), word entries
(tile = w&0x3FF, pal = (w>>10)&7, flips 0x4000/0x8000), 2bpp tiles and
16 palettes: **no window scored better than a blank frame**.  So either the
tilemap entry layout differs (byte pairs?), or the splash window in the
64-wide map is at a different y, or the palettes are stored in a different
order.  Next probe: brute-force the (xoff, yoff) pair and both entry
layouts against the pinned frame with a per-tile histogram score.
