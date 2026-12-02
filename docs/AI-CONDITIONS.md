# Monster A.I. — condition engine

Status: **conditions extracted and evaluated; battle-picker wiring pending.**

## Data (extracted, counts match the disassembly)
`tools/ff4_ai.py` -> `data/battle/ai.json`

| table | records | source |
|---|---|---|
| `AICondHP` | 17 words | `battle/data/ai_cond_hp_en.asm` |
| `AICond` | 80 × 4 bytes {type, invert\|target, p1, p2} | `ai_cond.asm` |
| `AICondScript` | 98 lists, `$FF`-terminated | `ai_cond_script.asm` |
| `AIScript` | 254 lists | `ai_script_en.asm` |
| `AIAction1/2` | 254 / 89 lists | `ai_action1_en.asm`, `ai_action2_en.asm` |

## Semantics (from `battle/ai_cond.asm`)
* `$01` HP: `threshold == $FFFF ? hp == hp_max : hp <= threshold`
  (`cmp threshold,hp` + `bcs`), inverted by `$289d` bit 7.
* `$02` battle variable: `vars[p1] == p2`.
* A condition list is an AND; `@b4a3` advances to the next behaviour when one
  fails.

## Engine
`include/ff4/core/ff4_ai.h`, `src/engine/ff4_ai.c` (platform-agnostic):
loader, `ff4_ai_cond_hp`, `ff4_ai_cond_var`, `ff4_ai_eval`,
`ff4_ai_script_true`.

## Guard
`tests/test_ai.c` + `tools/verify_ai.py`:
* table sizes 17/80/98 equal the asm `.define` lengths;
* threshold boundary checks (`hp == thr`, `thr+1`, `thr-1`) for all 17 entries;
* 466 evaluations identical to an independently written model;
* **proven failing**: flipping `<=` to `<` disagrees on 17 lines.

## Next
`tool-ai-script-map` (Todo): pin the 600-byte-per-monster-slot A.I. region
base and the 20-byte MonsterProp field map, then replace the battle picker's
first-action behaviour with the condition-driven behaviour list.
