#!/usr/bin/env python3
"""
External-reference guard for the monster stat decode.

The rip's `monsterProperties.attack/defense/magicDefense` are *indices*
into the `monsterAttackDefense` stat-group table ({multiplier, percent,
base}); the battle loader (LoadMonsterStat @8ec4) resolves them 0-based.
Using the raw index as a stat made every early hit deal 1 damage.

This guard compares the engine's resolved table (FF4_DUMP_MONSTERS)
against an INDEPENDENT decode straight from the ROM:
  - MonsterProp pointer table  @0x726A0 (headerless)  -> per-monster row
  - stat groups                @0x72380, 3 bytes each, index 0-based

Usage: python3 tools/verify_monster_stats.py
"""
import os
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXE = ROOT / "build" / "ff4_world"
CSV = Path("/tmp/ff4_monsters.csv")

PTR_TABLE = 0x726A0      # monster property pointer table (FF4KSTER 0x728A0 - 0x200)
PTR_BASE = 0x72860       # MonsterProp base (FF4KSTER 0x72A60 - 0x200)
PTR_SUB = 0xA860         # the table stores (addr - 0xA860 + base)
GROUPS = 0x72380         # MonsterStats / stat groups (FF4KSTER 0x72580 - 0x200)


def rom_body():
    b = (ROOT / "ff2.smc").read_bytes()
    return b[0x200:] if len(b) == 0x100200 else b


def rom_decode():
    rom = rom_body()
    out = {}
    for i in range(224):
        ptr = struct.unpack_from("<H", rom, PTR_TABLE + i * 2)[0]
        st = ptr - PTR_SUB + PTR_BASE
        lvl = rom[st] & 0x7F
        hp = rom[st + 1] | (rom[st + 2] << 8)
        atk_i, def_i, mdef_i = rom[st + 3], rom[st + 4], rom[st + 5]

        def grp(idx):
            o = GROUPS + idx * 3
            return rom[o], rom[o + 1], rom[o + 2]   # mult, rate, base

        am, ar, ap = grp(atk_i)
        dm, dr, dv = grp(def_i)
        mm, mr, mv = grp(mdef_i)
        out[i] = dict(level=lvl, hp=hp, attack=ap, defense=dv, mdef=mv,
                      atk_mult=am, atk_rate=ar, def_mult=dm, def_rate=dr)
    return out


def engine_decode():
    env = dict(os.environ)
    env.update({"SDL_VIDEODRIVER": "dummy",
                "FF4_DUMP_MONSTERS": str(CSV)})
    r = subprocess.run(["timeout", "60", str(EXE)], env=env,
                       capture_output=True, text=True, timeout=90)
    if not CSV.exists():
        print("engine dump missing:\n" + (r.stdout + r.stderr)[-600:])
        return {}
    out = {}
    for line in CSV.read_text().splitlines()[1:]:
        f = line.split(",")
        if len(f) < 11:
            continue
        out[int(f[0])] = dict(level=int(f[2]), hp=int(f[3]),
                              attack=int(f[4]), defense=int(f[5]),
                              mdef=int(f[6]), atk_mult=int(f[7]),
                              atk_rate=int(f[8]), def_mult=int(f[9]),
                              def_rate=int(f[10]))
    return out


def main():
    if not (ROOT / "ff2.smc").exists():
        print("SKIP: ff2.smc not present (ROM-dependent guard)")
        return 0
    want = rom_decode()
    got = engine_decode()
    if not got:
        return 1
    bad = 0
    for i in range(224):
        w, g = want[i], got.get(i)
        if g is None:
            print(f"monster {i}: missing from the engine dump")
            bad += 1
            continue
        for k in w:
            if w[k] != g[k]:
                print(f"monster {i} ({k}): engine {g[k]} != ROM {w[k]}")
                bad += 1
                if bad > 12:
                    print("...")
                    return 1
    print(f"monster stats: {224 - bad}/224 rows match the ROM stat groups")
    # a semantic sanity check: early monsters must be killable
    imp = got[0]
    if imp["defense"] != 0 or imp["hp"] != 6:
        print(f"Imp expected def 0 / hp 6, got {imp['defense']}/{imp['hp']}")
        return 1
    print("Imp: def 0, hp 6 (one-hit kill with early attack) - sane")
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
