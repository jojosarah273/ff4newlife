#!/usr/bin/env python3
"""Dialogue text expansion guard.

The ROM's event text uses \\charNN for a character's name (e.g.
"\\char09 was arrested").  The engine must expand it from the character
table, not print "?".  Checked for every character id plus literals,
unknown escapes and newlines.
"""
import json, os, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXE = ROOT / "build/ff4"


def expand(s):
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", FF4_TEXT=s)
    r = subprocess.run(["timeout", "20", str(EXE)], env=env,
                       capture_output=True, text=True, timeout=40)
    lines = [l.split(":", 2)[2] for l in r.stdout.splitlines() if l.startswith("[text] ")]
    return " ".join(x.strip() for x in lines).strip()


def main():
    if not EXE.exists():
        print("[text] SKIP (build/ff4 missing)"); return 0
    # character ids in CharProp order (docs: char_id_map from the disassembly)
    # unique-character order (ff4_types.h FF4_CharacterId): Cid is $0E,
    # Edge $12, FuSoYa $13, Golbez $15, Anna $16 - the earlier list mixed in
    # the level-up Prop row order and mislabelled five names.
    char_id_map = [0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
                   0x09, 0x0E, 0x12, 0x13, 0x15, 0x16]
    data = json.loads((ROOT / "data/ff4-en-data.json").read_text())
    cn = data.get("obj", {}).get("characterNames") or []
    names = {cid: n for cid, n in zip(char_id_map, cn) if n}
    if not names:
        print("[text] SKIP (no character names in the data)"); return 0

    fails = 0
    for cid, want in sorted(names.items()):
        got = expand(f"A\\char{cid:02x}B")
        if got != f"A{want}B":
            print(f"[text] MISMATCH char {cid:02x}: {got!r} != A{want}B")
            fails += 1
    cases = [
        ("plain text stays", "Hello there.", "Hello there."),
        ("newline becomes a space", "one\ntwo", "one two"),
        ("unknown escape is visible", "a\\iconZZb", None),   # any non-crash
    ]
    got = expand(cases[0][1])
    if got != cases[0][2]:
        print(f"[text] MISMATCH plain: {got!r}"); fails += 1
    got = expand(cases[1][1])
    if got != cases[1][2]:
        print(f"[text] MISMATCH newline: {got!r}"); fails += 1
    if "?" not in expand(cases[2][1]):
        print("[text] MISMATCH unknown escape did not render a placeholder"); fails += 1

    print(f"[text] {len(names)} character names + 3 literal cases "
          f"{'OK' if not fails else 'FAILED'}")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
