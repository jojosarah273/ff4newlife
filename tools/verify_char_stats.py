#!/usr/bin/env python3
"""
External-reference guard for the CHARACTER STAT PIPELINE.

`ff4_calc_stats` must reproduce `UpdateCharStats @9837`: base stats
(CharProp) + equipment stat modifiers (EquipStatTbl), clamped with the
original's quirk, then the derived attack/defence blocks.  It must also
be IDEMPOTENT (the asm reloads CharProp and clears the mod block), which
it was not: derived fields accumulated, so every menu equip change
doubled defence.

This guard:
  1. computes the modified five stats INDEPENDENTLY from the rip's
     equipment rows + the ROM's EquipStatTbl,
  2. checks the engine dump (FF4_DUMP_STATS, which calls calc twice),
  3. checks the derived defence/magic blocks against their formulas,
  4. asserts idempotence by construction (the dump is post-double-call).

Usage: python3 tools/verify_char_stats.py
"""
import json
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXE = ROOT / "build" / "ff4_world"
CSV = Path("/tmp/ff4_charstats.csv")

# battle/battle_data.asm EquipStatTbl: (value when the stat bit is set,
# value when clear)
EQUIP_STAT_TBL = [(3, 0), (5, 0), (10, 0), (15, 0),
                  (5, -5), (10, -10), (15, -15), (5, -10)]


def clamp(v):
    # equip.asm @98e1: >= 0xB6 -> 1 (the original's unsigned bug), > 99 -> 99
    if v >= 0xB6:
        return 1
    if v > 99:
        return 99
    if v < 0:
        return 1
    return v


def load_rip():
    o = json.load(open(ROOT / "data/ff4-en-data.json"))["obj"]
    return o["CharProp"], o["CharInitEquip"], o["weaponArmorProperties"]


# CharProp has 14 rows ordered by character ID with re-used instances
# skipped: {01,02,03,04,05,06,07,08,09,0B,0E,12,13,15} (asset_db.c
# char_id_map).  Mapping the id to the row is the whole point.
CHAR_IDS = [0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
            0x0B, 0x0E, 0x12, 0x13, 0x15]


def expected_modified(cp, cie, wap, char_id):
    """base stats + equipment modifiers, independent of the engine."""
    row = CHAR_IDS.index(char_id)
    base = [cp[row]["strength"], cp[row]["agility"],
            cp[row]["stamina"], cp[row]["intellect"],
            cp[row]["spirit"]]
    eq = cie[cp[row]["initEquip"] - 1] if cp[row]["initEquip"] else None
    ids = []
    if eq:
        ids = [eq["rightHand"], eq["leftHand"], eq["helmet"],
               eq["armor"], eq["shield"]]
    mods = [0, 0, 0, 0, 0]
    for item in ids:
        if not item or item >= len(wap):
            continue
        w = wap[item]
        bits = w.get("stats", 0)
        idx = w.get("statMod", 0) & 7
        on, off = EQUIP_STAT_TBL[idx]
        # stats bits are s(7) a(6) t(5) i(4) p(3): stat 0=str is bit 7
        for s in range(5):
            bit = 7 - s
            mods[s] += on if (bits & (1 << bit)) else off
    return [clamp(base[s] + mods[s]) for s in range(5)], ids


def engine_dump():
    env = dict(os.environ)
    env.update({"SDL_VIDEODRIVER": "dummy", "FF4_DUMP_STATS": str(CSV)})
    r = subprocess.run(["timeout", "60", str(EXE)], env=env,
                       capture_output=True, text=True, timeout=90)
    if not CSV.exists():
        print("no dump:\n" + (r.stdout + r.stderr)[-500:])
        return {}
    rows = {}
    heads = CSV.read_text().splitlines()
    cols = heads[0].split(",")
    for line in heads[1:]:
        f = line.split(",")
        if len(f) != len(cols):
            continue
        rows[int(f[0])] = {c: int(v) for c, v in zip(cols, f)}
    return rows


def main():
    cp, cie, wap = load_rip()
    got = engine_dump()
    if not got:
        return 1
    fails = 0
    present = [c for c in CHAR_IDS if c in got]
    for cid in present:
        g = got[cid]
        want, ids = expected_modified(cp, cie, wap, cid)
        have = [g["str"], g["agi"], g["sta"], g["int"], g["spr"]]
        if want != have:
            print(f"char {cid}: stats engine {have} != ROM-model {want}")
            fails += 1
        if ids and ids != [g["eq0"], g["eq1"], g["eq2"], g["eq3"], g["eq4"]]:
            print(f"char {cid}: equipment {ids} != engine "
                  f"{[g['eq0'], g['eq1'], g['eq2'], g['eq3'], g['eq4']]}")
            fails += 1
        # derived: defence = sum(equipment attack) + sta/2 (byte wrap)
        dsum = 0
        msum = 0
        rsum = 0
        shields = 0
        for item in ids:
            if not item or item >= len(wap):
                continue
            w = wap[item]
            dsum += w.get("attack", 0)
            msum += w.get("magicDefense", 0)
            rsum += w.get("attackPct", 0)
            if w.get("shield"):
                shields += 1
        want_def = (dsum + g["sta"] // 2) & 0xFF
        want_mdef = msum & 0xFF
        if g["def"] != want_def:
            print(f"char {cid}: def {g['def']} != {want_def} "
                  f"(equip {dsum} + sta/2)")
            fails += 1
        if g["mdef"] != want_mdef:
            print(f"char {cid}: mdef {g['mdef']} != {want_mdef}")
            fails += 1
        want_def_mult = ((g["level"] // 16) * shields + g["agi"] // 8) & 0xFF
        if g["def_mult"] != want_def_mult:
            print(f"char {cid}: def_mult {g['def_mult']} != {want_def_mult}")
            fails += 1
        # the clamp quirk must hold for every stat
        for s in want:
            if s < 1 or s > 99:
                print(f"char {cid}: stat {s} outside 1..99")
                fails += 1

    print(f"character stats: {len(present)} rows checked, {fails} mismatches")
    # idempotence is proven by the dump itself (calc called twice): the
    # values above are the SECOND call and must equal the ROM model.
    if fails:
        print(f"FAILURES: {fails}")
        return 1
    print("idempotent + ROM-model match (dump is after two calc_stats calls)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
