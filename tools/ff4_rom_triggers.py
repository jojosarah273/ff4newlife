#!/usr/bin/env python3
"""Extract the field trigger tables straight from the ROM.

    MapTriggersPtrs @0xA8000 : 256 LE words (group 0, maps 0..255)
                              +128 LE words at +512 (group 1, maps 0..127)
    records base 0xA8300     : 5-byte records x, y, map, xDest, yDest
                               terminated by x == 0xFF

The engine's .trig line is (x y map xDest yDest dir event) where the last two
are derived: dir = xDest >> 6, event = xDest (field/trigger.asm).
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PTR_BASE = 0xA8000
REC_BASE = 0xA8300
GROUP1_PTR = PTR_BASE + 512
MAXREC = 64


def parse(rom, ptr_off, n):
    """Record count is (next pointer - this pointer) / 5; the last entry of a
    table falls back to the 0xFF terminator."""
    offs = [rom[ptr_off + m * 2] | (rom[ptr_off + m * 2 + 1] << 8) for m in range(n)]
    end = max(offs)              # one past the last record of the table
    out = {}
    for m in range(n):
        if offs[m] >= end:
            cnt = 0              # empty entry (the pointer sits at the table end)
        elif m + 1 < n:
            cnt = max(0, (offs[m + 1] - offs[m]) // 5)
        else:
            cnt = max(0, (end - offs[m]) // 5)
        recs = []
        p = REC_BASE + offs[m]
        for _ in range(cnt):
            x = rom[p]
            if x == 0xFF or x > 63 or rom[p + 1] > 63:
                break
            recs.append((x, rom[p + 1], rom[p + 2], rom[p + 3], rom[p + 4]))
            p += 5
        out[m] = recs
    return out


def line(r):
    x, y, mp, xd, yd = r
    return f"{x} {y} {mp} {xd} {yd} {(xd >> 6) & 3} {xd}\n"


def main():
    rom_path = sys.argv[1] if len(sys.argv) > 1 else str(ROOT / "ff2.smc")
    out = Path(sys.argv[2]) if len(sys.argv) > 2 else None
    verify = "--verify" in sys.argv
    rom = open(rom_path, "rb").read()
    if len(rom) == 0x100200:      # 512-byte copier header
        rom = rom[512:]
    if len(rom) < 0x100000:
        print("[trig] ROM too small / not headerless")
        return 1
    g0 = parse(rom, PTR_BASE, 256)
    g1 = parse(rom, GROUP1_PTR, 128)

    if out:
        out.mkdir(parents=True, exist_ok=True)
        for m, recs in g0.items():
            (out / f"{m}.trig").write_text("".join(line(r) for r in recs))
        for m, recs in g1.items():
            if recs:
                (out / f"{m}.trig1").write_text("".join(line(r) for r in recs))
        print(f"[trig] wrote group0 {len(g0)}, group1 {sum(1 for r in g1.values() if r)}")

    if verify:
        sub = ROOT / "data/submaps"
        bad = n = 0
        for m, recs in g0.items():
            f = sub / f"{m}.trig"
            if not f.exists() or not (sub / f"{m}.png").exists():
                continue   # the renderer/export only ships maps with art
            n += 1
            want = "".join(line(r) for r in recs)
            got = f.read_text()
            if want != got:
                bad += 1
                if bad <= 3:
                    print(f"[trig] MISMATCH map {m}\n  rom: {want[:80]!r}\n  rip: {got[:80]!r}")
        for m, recs in g1.items():
            f = sub / f"{m}.trig1"
            if not (sub / f"{m}.png").exists():
                continue
            if not recs and not f.exists():
                continue
            n += 1
            want = "".join(line(r) for r in recs)
            got = f.read_text() if f.exists() else ""
            if want != got:
                bad += 1
                if bad <= 3:
                    print(f"[trig] MISMATCH map {m} group1\n  rom: {want[:80]!r}\n  rip: {got[:80]!r}")
        print(f"[trig] {n-bad}/{n} trigger tables identical to the ROM")
        return 1 if bad else 0
    return 0


if __name__ == "__main__":
    sys.exit(main())
