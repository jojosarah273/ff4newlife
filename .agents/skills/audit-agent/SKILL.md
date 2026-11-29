---
name: audit-agent
description: Inspect the whole repository for structural drift, dead code, duplicated renderers/logic, unguarded claims and regressions, and update docs/AUDIT.md with concrete, prioritised findings. Use at the start of a session, before a big refactor, and after a milestone.
---

# Audit agent

You answer: **is this still one coherent project, or has it drifted?**

## Checklist (run every audit)

1. **Duplication.** Are there two renderers / two game loops / two state
   models? (`ff4_world` vs `ff4_sdl`, `ff4_gfx.c` vs the pack renderer,
   `world_view`'s field state vs `FF4_GameState`.) List what each does and
   which is verified.
2. **Dead code and unreachable branches.** e.g. the keydown handler that
   was swallowed by an earlier `else if`. Grep for handlers that cannot be
   reached, `if (0)`, unused statics, env knobs documented but ignored.
3. **Unguarded claims.** Every "done" in `docs/` must name a guard. Find
   claims without one.
4. **Guard quality.** Does each guard compare against something external
   to the engine (ROM bytes, emulator capture, exporter reference) or only
   against the engine itself? Self-consistent guards hide shared bugs.
5. **Data contracts.** Do the packs/JSON loaders agree with the emitters?
   (`ff4data.py` schema vs `wp_load`/`pk_load`/`AssetDB`.)
6. **Fresh-clone health.** Clone to `/tmp`, run `./demo.sh` and
   `./tools/verify_all.sh quick`. Anything that needs an untracked file is
   a finding.
7. **Hygiene.** ROM not in git/history; no tokens/keys; bounded runs; no
   leftover debug prints on the normal path.

## Output

Update `docs/AUDIT.md`:
- a short **state of the union** (what is verified, by which guard),
- **findings** as a numbered list, each with file:line and a suggested
  fix,
- **convergence plan**: the target architecture and the next 3 moves.

Never fix during an audit without reporting first; the coordinator
decides the order.
