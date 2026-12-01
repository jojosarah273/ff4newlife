#!/usr/bin/env python3
"""
External-reference guard for NPC visibility (CheckNPCSwitch @c3ef).

Mechanism (field/npc.asm @c198..@c237):
  $0907 = NPCProp byte 0 (the graphic id)
  visible = bit (gfx & 7) of npc_switches[(gfx >> 3) + 0x20*($1701)]
  with npc_switches initialized from InitNPCSwitch (64 bytes) at boot.

The engine (world_view.c) loads `.npc` files whose 9th field is the gfx
id, applies the same test with the same initial table, and dumps
`map,x,y,gfx,hidden` via FF4_DUMP_NPCS.

This guard rebuilds the expected visibility from the ROM:
  - InitNPCSwitch located by its byte pattern (must be byte-identical),
  - NPCProp lists decoded from the pointer table,
and compares every NPC row.

Usage: python3 tools/verify_npc_switch.py
"""
import os
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXE = ROOT / "build" / "ff4_world"
CSV = Path("/tmp/ff4_npcs.csv")

NPC_PROP_PTRS = 0x98000
NPC_PROP = 0x98300

INIT_SWITCH = bytes([
    0xDB, 0xFE, 0xFC, 0xF3, 0xBF, 0xE4, 0xFF, 0xFF,
    0x1E, 0xF8, 0xFF, 0xFF, 0x03, 0x7C, 0x1C, 0x67,
    0x0D, 0xB8, 0xFC, 0xFE, 0xD2, 0xFF, 0xFF, 0xBF,
    0x6F, 0xB1, 0xFF, 0xFF, 0x7E, 0xED, 0xDB, 0x8D,
    0xFF, 0x3D, 0xC0, 0x2F, 0xDC, 0x0D, 0xDE, 0xEF,
    0xFF, 0xFF, 0xFF, 0xFF, 0x3F, 0x4F, 0xFF, 0xFF,
    0xFF, 0xEF, 0xFD, 0x83, 0xFF, 0xFF, 0xFC, 0xFD,
    0xFF, 0x6F, 0xFF, 0x7E, 0x3F, 0xFF, 0xFF, 0xFF])


def rom_body():
    b = (ROOT / "ff2.smc").read_bytes()
    return b[0x200:] if len(b) == 0x100200 else b


def rom_npcs(rom):
    if rom.find(INIT_SWITCH) < 0:
        print("InitNPCSwitch table not found byte-identically in the ROM")
        return None
    out = []
    for m in range(384):
        ptr = struct.unpack_from("<H", rom, NPC_PROP_PTRS + m * 2)[0]
        base = NPC_PROP + ptr
        for i in range(4 * 64):
            b = rom[base + i * 4: base + i * 4 + 4]
            if len(b) < 4 or b[0] == 0:
                break
            gfx, b1, y, b3 = b
            vis = (INIT_SWITCH[gfx >> 3] >> (gfx & 7)) & 1
            out.append((m, b1 & 0x3F, y, gfx, 0 if vis else 1))
    return out


def engine_npcs():
    env = dict(os.environ)
    env.update({"SDL_VIDEODRIVER": "dummy", "FF4_DUMP_NPCS": str(CSV)})
    r = subprocess.run(["timeout", "90", str(EXE)], env=env,
                       capture_output=True, text=True, timeout=120)
    if not CSV.exists():
        print("no dump:\n" + (r.stdout + r.stderr)[-500:])
        return []
    rows = []
    for line in CSV.read_text().splitlines()[1:]:
        f = [int(v) for v in line.split(",")]
        if len(f) == 5:
            rows.append(tuple(f))
    return rows


def main():
    if not (ROOT / "ff2.smc").exists():
        print("SKIP: ff2.smc not present (ROM-dependent guard)")
        return 0
    rom = rom_body()
    want = rom_npcs(rom)
    if want is None:
        return 1
    got = engine_npcs()
    if not got:
        return 1
    print(f"ROM: {len(want)} NPC records; engine: {len(got)}")
    # compare as multisets per map (order should match, but be tolerant of
    # the exporter's list trimming)
    from collections import defaultdict
    wmap, gmap = defaultdict(list), defaultdict(list)
    for r in want:
        wmap[r[0]].append(r[1:])
    for r in got:
        gmap[r[0]].append(r[1:])
    bad = 0
    for m in range(384):
        if sorted(wmap[m]) != sorted(gmap[m]):
            w, g = sorted(wmap[m]), sorted(gmap[m])
            # report the first difference
            only_w = [x for x in w if x not in g]
            only_g = [x for x in g if x not in w]
            if only_w or only_g:
                print(f"map {m}: ROM-only {only_w[:3]} engine-only "
                      f"{only_g[:3]}")
                bad += 1
                if bad > 8:
                    break
    hidden = sum(1 for r in got if r[4])
    print(f"visibility: {len(got) - hidden} visible, {hidden} hidden, "
          f"{bad} map(s) mismatched")
    if bad:
        print("NPC switch visibility: FAIL")
        return 1
    print("NPC switch visibility OK (ROM InitNPCSwitch + NPCProp decode)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
