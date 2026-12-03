/* Animation clocks.  Every animation in FF4 is driven by one of the ROM's
 * counters or by distance travelled; these helpers centralise the rules so
 * each system cannot invent its own cadence (the water/walk bugs came from
 * that).  Cadences are pinned frame-by-frame against snes9x captures by
 * tools/verify_anim_cadence.py (docs/ANIMATION-AUDIT.md).
 */
#ifndef FF4_ANIM_H
#define FF4_ANIM_H

#include <stdint.h>

/* $7a: the field's free-running frame counter (increments once per frame,
 * wraps at 256).  Tile animation uses ($7a & 0x70) >> 4 / ($7a & 0x18) >> 3. */
uint8_t ff4_anim_tick(uint8_t *counter);

/* Player/NPC walk phase: advances with DISTANCE, not wall-clock.
 * four phases over 16 px; returns 0..3. */
int ff4_anim_walk_phase(unsigned move_px);

/* TfrBGAnimGfx cadence: the ocean/lava tile transfer runs every 8 frames. */
int ff4_anim_bg_phase(uint8_t counter);      /* 0..3, changes every 8 frames */

#endif
