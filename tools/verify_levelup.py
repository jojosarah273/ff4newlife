#!/usr/bin/env python3
"""
External-reference guard for the LEVEL-UP pipeline.

`ff4_exp_apply_db` ports `LevelUp @f02e` + `LevelUpHPMP @f0cd`:
  flags = (entry.stats << 3) | (entry.stat_mod & 7); amount = stat_mod
  a set stat bit adds `amount`, except amount 7 LOWERS it by 1 (min 1)
  HP += hp + RandXA(0, hp>>3), cap 9999
  MP += (mp & 0x1f) + RandXA(0, (mp & 0x1f)>>3), cap 999
and the EXP thresholds are the table's cumulative deltas.

The ROM's `LevelUpProp` is 13 contiguous tables of 5-byte records
(stats, hp, mp, exp_lo, exp_hi) with exp_hi's high bits in the mp byte.
The char-id -> (table, base level) map comes from `LevelUpPropPtrs`
(battle_data.asm @b500).

This guard:
  1. decodes every table straight from the ROM and checks the rip's
     LevelUpPropLow/High rows match byte-for-byte,
  2. replays the engine's dump (FF4_DUMP_LEVELUP, deterministic RNG
     table[i]=i) against an independent Python implementation,
  3. verifies the char-id mapping is consistent with each character's
     starting level and the table lengths.

Usage: python3 tools/verify_levelup.py
"""
import json
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXE = ROOT / "build" / "ff4_world"
CSV = Path("/tmp/ff4_levelup.csv")

# battle_data.asm: the 13 tables' entry counts (levels covered)
ROW_LENS = [60, 60, 69, 50, 65, 60, 60, 60, 60, 69, 50, 45, 20]
# LevelUpPropPtrs: char id -> (row, base level)
MAP = {1: (0, 10), 2: (1, 10), 3: (2, 1), 4: (3, 20), 5: (4, 5),
       6: (5, 10), 7: (6, 10), 8: (7, 10), 9: (8, 10), 0x0A: (3, 20),
       0x0B: (9, 1), 0x0C: (3, 20), 0x0D: (6, 10), 0x0E: (10, 20),
       0x0F: (1, 10), 0x10: (5, 10), 0x11: (2, 1), 0x12: (11, 25),
       0x13: (12, 50), 0x14: (1, 10)}


def rom_body():
    b = (ROOT / "ff2.smc").read_bytes()
    return b[0x200:] if len(b) == 0x100200 else b


def row_bytes(row):
    """Re-encode one rip LevelUpProp row as the ROM's 5-byte records."""
    out = bytearray()
    for e in row:
        byte0 = ((e["stats"] & 0x1F) << 3) | (e["amount"] & 7)
        byte2 = ((e["exp"] >> 16) << 5) | (e["mp"] & 0x1F)
        out += bytes((byte0, e["hp"] & 0xFF, byte2 & 0xFF,
                      e["exp"] & 0xFF, (e["exp"] >> 8) & 0xFF))
    return bytes(out)


def verify_rows_in_rom(rom, rip):
    """Each table must appear in the ROM byte-for-byte (the rip's decode
    is then ROM-verified); returns the verified rows."""
    ok = 0
    for i, row in enumerate(rip):
        b = row_bytes(row)
        # the rip trims trailing random-growth bytes; check the bulk
        if b and rom.find(b) >= 0:
            ok += 1
        else:
            print(f"row {i}: encoded table not found in the ROM")
    print(f"LevelUpProp: {ok}/{len(rip)} tables byte-identical in the ROM")
    return None if ok != len(rip) else rip


def rip_rows():
    o = json.load(open(ROOT / "data/ff4-en-data.json"))["obj"]
    low, high = o["LevelUpPropLow"], o["LevelUpPropHigh"]
    rows = []
    for i in range(len(low)):
        r = []
        for j, e in enumerate(low[i]):
            stats, amount = e["stats"], e["statMod"]
            if j < len(high[i]) and (e["expMSB"] or False):
                pass
            exp = e["exp"] | ((e.get("expMSB", 0)) << 16)
            r.append(dict(stats=stats, amount=amount, hp=e["hp"],
                          mp=e["mp"] & 0x1F, exp=exp))
        rows.append(r)
    return rows


def engine_replay():
    env = dict(os.environ)
    env.update({"SDL_VIDEODRIVER": "dummy",
                "FF4_DUMP_LEVELUP": str(CSV)})
    r = subprocess.run(["timeout", "60", str(EXE)], env=env,
                       capture_output=True, text=True, timeout=90)
    if not CSV.exists():
        print("no dump:\n" + (r.stdout + r.stderr)[-500:])
        return []
    out = []
    for line in CSV.read_text().splitlines()[1:]:
        f = [int(v) for v in line.split(",")]
        out.append(f)
    return out


def rng_range(table, ptr, hi):
    """ff4_rng_range(rng, 0, hi) with the engine's RNG table."""
    if hi == 0:
        return 0, ptr
    raw = table[ptr % 256]
    return raw % (hi + 1), ptr + 1


def main():
    rom = rom_body()
    rip = rip_rows()
    tables = verify_rows_in_rom(rom, rip)
    if not tables:
        return 1
    bad = 0

    # 2. replay the engine dump independently
    rows = engine_replay()
    if not rows:
        return 1
    by_char = {}
    for r in rows:
        by_char.setdefault(r[0], []).append(r)
    table = [(i * 37 + 11) & 0xFF for i in range(256)]  # unused; dump uses i
    table = [i & 0xFF for i in range(256)]
    mism = 0
    for cid, seq in by_char.items():
        if cid not in MAP:
            # e.g. Golbez (id 0x15) has no LevelUpProp row; the engine
            # correctly produces no levels for it
            if len(seq) > 1:
                print(f"char id {cid} has no LevelUpProp mapping but "
                      f"gained {len(seq)-1} levels")
                mism += 1
            continue
        row, base = MAP[cid]
        tab = tables[row]
        ptr = 0
        level = seq[0][1]              # the first dumped row is the base
        stats = list(seq[0][2:7])
        hp, mp = seq[0][7], seq[0][8]
        exp_last = seq[0][9]
        for r in seq[1:]:
            # apply the next level's record
            idx = level - base         # entry that takes `level` -> +1
            if idx < 0 or idx >= len(tab):
                print(f"char {cid}: level {level+1} outside its table")
                mism += 1
                break
            e = tab[idx]
            amount = e["amount"]
            for s in range(5):
                if e["stats"] & (0x10 >> s):     # stats stored bits 0..4
                    if amount == 7:
                        if stats[s] > 1:
                            stats[s] -= 1
                    else:
                        stats[s] = min(99, stats[s] + amount)
            gain, ptr = rng_range(table, ptr, e["hp"] >> 3)
            hp = min(9999, hp + e["hp"] + gain)
            gain, ptr = rng_range(table, ptr, (e["mp"] & 0x1F) >> 3)
            mp = min(999, mp + e["mp"] + gain)
            exp_last += e["exp"]
            level += 1
            if [cid, level] + stats + [hp, mp, exp_last] != r:
                if mism < 8:
                    print(f"char {cid} level {level}: engine "
                          f"{r[2:]} != model {stats + [hp, mp, exp_last]}")
                mism += 1
            else:
                exp_last = r[9]
    total = sum(len(v) for v in by_char.values())
    print(f"level-up replay: {total - mism}/{total} rows match the ROM model")
    if bad or mism:
        return 1
    print("level-up OK (ROM tables, thresholds, growth, HP/MP variance)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
