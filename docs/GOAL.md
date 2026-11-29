# The goal

**ff4newlife is a modern, portable re-implementation of Final Fantasy IV
(SNES, 1991) that is pulled from the original ROM and is faithful enough
to be a *surrogate* for the cartridge — with modern amenities.**

## Definition of done for the project

1. **ROM-faithful**: every visual and rule is derived from the original
   data and verified against the ROM bytes or real snes9x output. When
   fidelity and convenience conflict, fidelity wins; approximations are
   labelled as such in `docs/`.
2. **Playable**: a player can start a new game, walk the field, talk,
   open chests, trigger events, fight battles with the real ATB rules,
   win/lose, use the menu, and save/load — all on the real graphics.
3. **Portable**: one deterministic core (`tick(input) -> frame`) shared by
   SDL2 desktop, a headless/null platform for tests, and a mobile host
   (Android via SDL2 / the FREEENTERPRISE_APP pipeline), with save states
   and arbitrary resolution.
4. **Self-proving**: one command runs the guard suite; every feature names
   its guard; every guard is external to the engine and has been seen to
   fail. A fresh clone builds and demos without the ROM (ROM-only checks
   skip).
5. **Honest**: open questions live in `docs/` with the exact next
   experiment. No unverified feature ships.

## Current position (see docs/AUDIT.md)

Field scene complete and guarded; playable layer (talk/chests/events/
menu/save) done; battle loop and UI done. Open fidelity items:
monster stat-group formula, monster sprite composition, battle background
layout, the mode-7 world composer, NPC behaviour, and the core/platform
split.

## Non-goals

- Emulation: this is not an emulator; it reads the ROM's data and the
  game's rules.
- Changing the game's balance or content.
- Shipping ROM data: the ROM is never committed; users supply their own.
