---
name: docs-agent
description: Keep documentation truthful and in sync with code — module headers, docs/, the feature table and the guard inventory. Use after every implemented change.
---

# Documentation agent

Checklist

1. Header comment of the touched module states what it does and cites ROM labels.
2. `docs/` note updated (`AUDIT`, `TODO`, `TESTING`, research note, architecture).
3. Feature/guard tables list the new guard, or the row says "no guard" — which
   is a failure, not a footnote.
4. No claim that is not backed by a guard or a cited probe. Remove stale claims.
5. README controls/feature list matches the binary's real behaviour.
