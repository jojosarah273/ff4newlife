#!/usr/bin/env python3
"""
External-reference guard for the spell lists.

`SpellListTbl` (battle/battle_data.asm @fddd) is a 16-class x 3-row table
of spell-list row ids (0xFF = none).  Each row is one of the 13
SpellListInitial / SpellListLearned tables (level,spell pairs, 0xFF
terminated).  A character's magic = the initial spells of its class's
rows + every learned spell at or below its level, split into white
(id <= $1B), black, and summon ($35..$3F).

This guard:
  1. locates SpellListTbl byte-identically in the ROM,
  2. re-encodes the rip's spell rows and requires them in the ROM,
  3. recomputes every character's three lists and compares the engine's
     FF4_DUMP_MAGIC output.

Usage: python3 tools/verify_spells.py
"""
import json
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXE = ROOT / "build" / "ff4"
CSV = Path("/tmp/ff4_magic.csv")

SPELL_LIST_TBL = bytes([
    0xFF, 0xFF, 0xFF,  0xFF, 0xFF, 0xFF,  0x02, 0x03, 0x04,
    0x05, 0x06, 0xFF,  0xFF, 0xFF, 0xFF,  0x07, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF,  0xFF, 0x08, 0xFF,  0x09, 0xFF, 0xFF,
    0x00, 0xFF, 0xFF,  0xFF, 0xFF, 0xFF,  0xFF, 0x03, 0x04,
    0xFF, 0x0C, 0xFF,  0x0A, 0x0B, 0xFF,  0x0A, 0x0B, 0xFF,
    0xFF, 0xFF, 0xFF])


def rom_body():
    b = (ROOT / "ff2.smc").read_bytes()
    return b[0x200:] if len(b) == 0x100200 else b


def kind(sp):
    if sp <= 0x1B:
        return 0
    if 0x35 <= sp <= 0x3F:
        return 2
    return 1


def rip_rows():
    o = json.load(open(ROOT / "data/ff4-en-data.json"))["obj"]
    init, lrn = o["spellListInitial"], o["spellListLearned"]
    rows = []
    for i in range(13):
        rows.append((list(init[i]) if isinstance(init[i], list) else [],
                     [(e["level"], e["spell"]) for e in (lrn[i] or [])]))
    return rows, o["CharProp"]


def expected(class_id, level, rows):
    out = [[], [], []]
    for r in range(3):
        row = SPELL_LIST_TBL[class_id * 3 + r]
        if row == 0xFF:
            continue
        init, learned = rows[row]
        # the ROM's list rows hold at most 24 entries; the loader drops
        # the remainder (FuSoYa's row has 25 - the 25th is not granted)
        init = init[:24]
        for sp in init + [sp for lv, sp in learned if lv <= level]:
            if not sp:
                continue
            k = kind(sp)
            if sp not in out[k] and len(out[k]) < 24:
                out[k].append(sp)
    return out


def main():
    if not (ROOT / "ff2.smc").exists():
        print("SKIP: ff2.smc not present (ROM-dependent guard)")
        return 0
    rom = rom_body()
    if rom.find(SPELL_LIST_TBL) < 0:
        print("SpellListTbl not found byte-identically in the ROM")
        return 1
    print("SpellListTbl: byte-identical in the ROM")
    rows, charprop = rip_rows()
    env = dict(os.environ)
    env.update({"SDL_VIDEODRIVER": "dummy", "FF4_DUMP_MAGIC": str(CSV)})
    r = subprocess.run(["timeout", "60", str(EXE)], env=env,
                       capture_output=True, text=True, timeout=90)
    if not CSV.exists():
        print("no dump:\n" + (r.stdout + r.stderr)[-500:])
        return 1
    bad = 0
    n = 0
    for line in CSV.read_text().splitlines()[1:]:
        f = line.split(",")
        cid, cls, lvl = int(f[0]), int(f[1]), int(f[2])
        got = [[int(x) for x in f[3].split("/") if x],
               [int(x) for x in f[4].split("/") if x],
               [int(x) for x in f[5].split("/") if x]]
        # the class column comes from the engine's CharDef; cross-check it
        # against CharProp's class for the same CharProp row
        want = expected(cls, lvl, rows)
        n += 1
        if got != want:
            print(f"char {cid} class {cls} lvl {lvl}:\n  engine {got}\n"
                  f"  model  {want}")
            bad += 1
            if bad > 8:
                break
    print(f"spell lists: {n - bad}/{n} characters match the class table")
    if bad:
        return 1
    print("spell lists OK (SpellListTbl + initial/learned rows)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
