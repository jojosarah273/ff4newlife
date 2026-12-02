#!/usr/bin/env python3
"""Emulator ground truth for any field map, via the debug ROM.

third_party/ff4 builds `ff4-en-debug.sfc` (SKIP_INTRO) which boots straight
into a map; its start is six immediate operands:

    lda #MAP / sta $1700 / lda #X / sta $1706 / lda #Y / sta $1707

so a copy of the ROM can be patched per map without reassembling.

Usage:
  python3 tools/emu_warp.py <rom_map> [x] [y] [out.png] [frames]
  (rom_map: 0/1/2 = overworld/underground/moon, sub-maps are >= 3;
   our data/maps/<id> corresponds to rom_map = id + 3)
"""
import os, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEBUG_ROM = ROOT / "third_party/ff4/rom/ff4-en-debug.sfc"
CORE = "/usr/lib/x86_64-linux-gnu/libretro/snes9x_libretro.so"
HARNESS = Path("/tmp/retro_dump")
PAT = bytes([0xA9, 0x03, 0x8D, 0x00, 0x17, 0xA9, 0x0E, 0x8D, 0x06, 0x17,
             0xA9, 0x10, 0x8D, 0x07, 0x17])


def main():
    if not DEBUG_ROM.exists():
        print(f"[emu] missing {DEBUG_ROM}; run: make -C third_party/ff4 ff4-en-debug")
        return 1
    if not HARNESS.exists():
        subprocess.run(["gcc", "-O2", "-o", str(HARNESS),
                        str(ROOT / "tools/retro_dump.c"), "-lz", "-ldl"], check=True)
    m = int(sys.argv[1]) if len(sys.argv) > 1 else 3
    x = int(sys.argv[2]) if len(sys.argv) > 2 else 14
    y = int(sys.argv[3]) if len(sys.argv) > 3 else 16
    out = Path(sys.argv[4]) if len(sys.argv) > 4 else Path(f"/tmp/emu_map{m}.png")
    frames = int(sys.argv[5]) if len(sys.argv) > 5 else 560

    rom = bytearray(DEBUG_ROM.read_bytes())
    i = rom.find(PAT)
    if i < 0:
        print("[emu] start-map pattern not found (rebuild the debug ROM)")
        return 1
    rom[i + 1] = m & 0xFF
    rom[i + 6] = x & 0xFF
    rom[i + 11] = y & 0xFF
    patched = Path(f"/tmp/ff4-warp-{m}-{x}-{y}.sfc")
    patched.write_bytes(rom)

    cap = Path("/tmp/emucap")
    for f in cap.glob("frame_*.png"):
        f.unlink()
    cap.mkdir(exist_ok=True)
    env = dict(os.environ, FF4_ROUTE="150:3:4,260:8:4")   # title: Start, A
    every = max(1, frames // 4)
    subprocess.run([str(HARNESS), CORE, str(patched), str(cap), str(frames),
                    str(every)], env=env, capture_output=True, timeout=180)
    shots = sorted(cap.glob("frame_*.png"))
    if not shots:
        print("[emu] no frames captured"); return 1
    from PIL import Image
    img = Image.open(shots[-1]).convert("RGB")
    img.save(out)
    print(f"[emu] map {m} ({x},{y}) -> {out} ({img.size}, {len(shots)} frames)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
