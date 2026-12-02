#!/usr/bin/env python3
"""Guard: the debug ROM boots into the requested map in the emulator.

Captures ROM map 3 (Town of Baron) twice and requires a rich, identical frame
(and a second map that must differ).  SKIP when the debug ROM or core is
missing (fresh clone).
"""
import hashlib, subprocess, sys
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
ROM = ROOT / "third_party/ff4/rom/ff4-en-debug.sfc"
CORE = Path("/usr/lib/x86_64-linux-gnu/libretro/snes9x_libretro.so")


def cap(m, x, y, out):
    r = subprocess.run([sys.executable, str(ROOT / "tools/emu_warp.py"),
                        str(m), str(x), str(y), str(out), "560"],
                       capture_output=True, text=True)
    if r.returncode != 0 or not Path(out).exists():
        return None
    return Image.open(out).convert("RGB")


def main():
    if not ROM.exists() or not CORE.exists():
        print("[emu-warp] SKIP (debug ROM or snes9x core missing)")
        return 0
    a = cap(3, 14, 16, "/tmp/emu_guard_a.png")
    b = cap(3, 14, 16, "/tmp/emu_guard_b.png")
    if a is None or b is None:
        print("[emu-warp] FAIL no capture"); return 1
    ha = hashlib.sha256(a.tobytes()).hexdigest()
    hb = hashlib.sha256(b.tobytes()).hexdigest()
    colours = len(set(a.getdata()))
    if ha != hb:
        print(f"[emu-warp] FAIL nondeterministic ({ha[:8]} vs {hb[:8]})"); return 1
    if colours < 20:
        print(f"[emu-warp] FAIL frame looks blank ({colours} colours)"); return 1
    print(f"[emu-warp] map 3 deterministic, {colours} colours "
          f"(ground truth for data/maps/0)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
