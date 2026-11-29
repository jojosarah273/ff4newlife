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
