# The agent team (operating model)

`docs/GOAL.md` is the destination; `docs/TODO.md` + `docs/AUDIT.md` are
the current plan. Work is organised as five roles, implemented as pi
skills under `.agents/skills/` so any session can load them:

| skill | role | load with |
|---|---|---|
| `project-coordinator` | owns the plan, delegates, enforces guard-first, reports | `/skill:project-coordinator` |
| `research-agent` | finds the source of truth (ROM/disasm/emulator/peer) | `/skill:research-agent` |
| `validation-agent` | proves byte-exactness, pins captures + verifiers | `/skill:validation-agent` |
| `audit-agent` | structural drift, dead code, unguarded claims | `/skill:audit-agent` |
| `testing-agent` | writes guards and proves they can fail | `/skill:testing-agent` |

## The loop

```
coordinator: pick milestone (TODO)
   -> research: where is it in the ROM / what does the ASM do?  (docs/RESEARCH-*.md)
   -> validation: pin the capture + replay model (tools/verify_*.py)
   -> implementation
   -> testing: guard + demonstrate failure
   -> audit: structure/regression review
   -> coordinator: commit + push + report
```

Each role writes its artefact into the repo, so the next session (or a
different model) can pick up without rediscovery. A milestone is only
"done" when the coordinator can name the guard that proves it and the
audit sees no drift.

## Standing rules

- Emulator/ROM beats self-consistency.
- A guard that has never failed is unproven.
- Revert rather than ship unverified.
- Bounded runs only; no ROM or secrets in git.
- Every landed step is committed and pushed to `ff4newlife`.
