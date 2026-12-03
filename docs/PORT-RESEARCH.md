# How other source ports get "better than an emulator"

Researched patterns (Zelda3 / snesrev, Ship of Harkinian, SM64PC, various
SNES decomps):

1. **Render once, present once.** The game draws into a logical framebuffer at
   its native resolution; the platform uploads that one image and scales it to
   any window or fullscreen size (integer nearest for pixel art, optional
   linear).  No object is positioned in window pixels, so resizing and
   fullscreen never break UI.
2. **Widescreen = a wider framebuffer, not a stretched image.** The camera
   reveals more of the world horizontally (the map data is larger than the
   SNES window); UI stays anchored to the original 4:3 region.  Zelda3/Ship of
   Harkinian both do this.
3. **Frame-rate independence.** Gameplay ticks stay at the original rate;
   rendering can interpolate (60→120 fps) without changing physics.
4. **One animation clock per system, pinned to the ROM.** Every animated
   system (water, lava, torches, NPC walk, BG transfers) has a measured
   cadence; ports that guess get visibly wrong water (our current bug).
5. **Modern amenities layered outside the core**: config file, rebindable
   controls, save states, cheats/randomizer, texture packs, subtitles.

## What this repository now does

* `include/ff4/core/ff4_frame.h` + `src/core/ff4_frame.c` — logical framebuffer
  and viewport policy (`FF4_VIEWW`: 256 native, 384 default widescreen).
* `src/core/ff4_anim.{c,h}` — animation clocks (walk phase by distance,
  BG-transfer phase, field frame counter).
* `present`: one texture per frame, integer auto-fit, F11 fullscreen, F10
  widescreen toggle.
* Guards keep the native 256×224 geometry when `FF4_SHOT` is set, so every
  existing visual guard stays valid.

## Next (tracked as Todos)

* migrate the sub-map and world composition onto `FF4_Frame` (single present),
* `docs/ANIMATION-AUDIT.md`: frame-by-frame cadence for every system,
* interpolated 60 fps presentation,
* config file + rebindable controls.
