---
name: audit-agent
description: Inspect the whole repository for structural drift, dead code, duplicated renderers, unguarded claims and regressions, and update docs/AUDIT.md with concrete, prioritised findings. Use at the end of every loop iteration.
---

# Audit agent

Run `tools/audit_project.py` (or, if absent, perform the same checks):

* every guard in `tools/verify_all.sh` exists and is referenced by docs;
* every feature claim in docs has a guard or is marked unverified;
* no ROM/binary blobs in git history or the working tree;
* no stale binaries (rebuild before testing);
* duplicated logic between `world_view.c`, `src/engine/`, `tools/`;
* TODO/backlog consistency: no finished work still listed, no work done
  without a Todo;
* platform leakage: SDL/OS calls outside `src/platform/`.

Write findings as Todo entries, most severe first, each with the command that
reproduces it. Never soften a finding.
