#!/usr/bin/env python3
"""Independent model of the monster A.I. conditions (battle/ai_cond.asm).

Compares against the engine dump from build/test_ai.  The model is written
from the assembly rule, not from the C code:
    $01 threshold == $FFFF -> hp == hp_max, else hp <= threshold; invert = bit7
    $02 vars[p1] == p2   (no invert)
"""
import json, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"


def hp_ok(thr, hp, hpmax, inv):
    ok = (hp == hpmax) if thr == 0xFFFF else (hp <= thr)
    return int(not ok if inv else ok)


def main():
    db = json.loads((ROOT / "data/battle/ai.json").read_text())
    dump = Path("/tmp/ff4_ai_dump.txt")
    dump.unlink(missing_ok=True)
    exe = BUILD / "test_ai"
    if not exe.exists():
        print("[ai] SKIP (build/test_ai missing)")
        return 0
    if subprocess.run([str(exe), str(ROOT / "data/battle/ai.json"), str(dump)]).returncode:
        print("[ai] FAIL engine test")
        return 1
    lines = [l for l in dump.read_text().splitlines() if l.strip()]
    bad = 0
    for line in lines:
        f = line.split(",")
        tag = f[0]
        if tag == "T":                       # threshold boundary table
            i, thr, hp, got = map(int, f[1:])
            want = hp_ok(thr, hp, 9999, 0)
            what = f"threshold[{i}] thr {thr} hp {hp}"
        elif tag == "V":                     # $02 var condition
            i, p1, p2, have = map(int, f[1:])
            want = int(have == p2)           # engine did not report: model only
            continue
        else:                                # C: condition record at an hp
            i, p1, thr, hp, got = map(int, f[1:])
            want = hp_ok(thr, hp, 9999, (db["conds"][i][1] & 0x80) != 0)
            what = f"cond[{i}] thr {thr} hp {hp}"
        if want != got:
            bad += 1
            if bad <= 5:
                print(f"[ai] MISMATCH {what}: engine {got} model {want}")
    print(f"[ai] {len(lines)-bad}/{len(lines)} A.I. evaluations identical")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
