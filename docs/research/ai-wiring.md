# ai-wiring — per-monster A.I. script wiring

## Question
How does a monster instance select its A.I. behaviour from the ROM tables?

## Sources (proven)
* `battle/ai.asm @b44c..@b4a3` — per fight slot `$361c`:
  * `script_id ($35be) = 0` on entry;
  * `slot * 0x14` (20) -> `$35c3/$35c5` (per-monster 20-byte array);
  * `slot * 0x258` (600) -> `$35bf/$35c1` (per-monster A.I. region);
  * `slot * 0xA0` (160) -> `$35c8`, `slot * 0xA0` again -> `$35cc`.
* `GetAIScriptPtr @b74c` — script pointer = region_base + `0x3C` (60) * script_id.
* `@b4a3` behaviour loop — behaviour index `$35be`; every condition list is
  up to 4 conditions (parallel arrays: type at `$3a1f`, 4 params at `$3b5f`),
  terminated by `$FF`; all must pass; the action is a 4-byte record at
  `$35cc`; a failed condition advances to the next behaviour.
* Condition records are 4 bytes {type, invert|target, p1, p2}
  (`battle/data/ai_cond.asm`, 80 records) and condition lists index them
  (`ai_cond_script.asm`, 98 lists, `$FF`-terminated).
* `MonsterProp` records are **20 bytes** (copied wholesale in
  `battle/init.asm @8fed`, `cpy #$0014`); the rip's per-label blocks are
  aliases, not variable records.

## Assumed / not yet proven
* which byte(s) of the 20-byte MonsterProp record hold the behaviour count /
  script-region base, and how the 600-byte region maps onto the 98
  condition lists and 254 action scripts;
* the base address of the 600-byte-per-slot region in the ROM.

## Probe
`grep -n "GetAIScriptPtr" -A 20 battle/ai.asm`,
`sed -n '40,210p' battle/ai.asm`, `battle/init.asm` (MonsterProp copy).

## Decision
Add Todo `tool-ai-script-map`: emit the 600-byte regions for a few known
monsters and match them against `ai_cond_script.asm`/`ai_script_en.asm`
contents (byte-exact), which pins the base and the record offsets.  Until
that exists, `ff4_ai.c` evaluates conditions but the battle picker keeps the
first-action behaviour.
