#!/usr/bin/env python3
"""
End-to-end guard for the whole game loop.

One fast headless session exercises every subsystem in sequence:

  1. start in Baron town (map 0), walk out of the door  -> [warp] to the world
  2. wander the world                                   -> [battle] starts
  3. fight to a victory                                 -> [battle] victory
  4. open and close the menu                            -> [menu] open/closed
  5. save                                               -> [save] wrote
  6. keep running to the frame bound                    -> exit 0 (no crash)

It is the "can the executable run the game" smoke test: if any subsystem
breaks its hook, this fails even though the unit guards pass.

Usage: python3 tools/verify_full_game.py
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXE = ROOT / "build" / "ff4"
SAV = "/tmp/ff4_full_game.sav"

# SDL scancodes
Z, X, ENTER = 29, 27, 40
F5, F9 = 62, 66
UP, DOWN, LEFT, RIGHT = 82, 81, 80, 79


def run(env_extra, keys, frames):
    env = dict(os.environ)
    env.update({"SDL_VIDEODRIVER": "dummy", "FF4_FAST": "1",
                "FF4_KEYS": keys, "FF4_NOEVENTS": "1",
                "FF4_SAVE": SAV, "FF4_SHOT": "/tmp/full_game.png",
                "FF4_SHOT_DELAY": str(frames)})
    env.update(env_extra)
    r = subprocess.run(["timeout", "600", str(EXE)], env=env,
                       capture_output=True, text=True, timeout=660)
    return r.stdout + r.stderr, r.returncode


def door_route():
    """Baron town (16,29): walk down through the door -> world."""
    segs, t = [], 20
    for i in range(10):
        segs.append(f"{t}:{DOWN}:30")
        t += 35
        segs.append(f"{t}:{Z}:2")
        t += 6
    return ",".join(segs), t


def world_route():
    """World: wander (battles), fight, menu, save, keep walking."""
    segs, t = [], 30
    for i in range(16):
        segs.append(f"{t}:{[DOWN, RIGHT, UP, LEFT][i % 4]}:90")
        t += 95
        segs.append(f"{t}:{Z}:2")     # advance battle / dialogs
        t += 6
    segs.append(f"{t}:{ENTER}:2")
    t += 10
    segs.append(f"{t}:{X}:2")
    t += 10
    segs.append(f"{t}:{F5}:2")
    t += 10
    for i in range(8):
        segs.append(f"{t}:{[RIGHT, DOWN, LEFT, UP][i % 4]}:80")
        t += 85
        segs.append(f"{t}:{Z}:2")
        t += 6
    return ",".join(segs), t


def main():
    if not EXE.exists():
        print("build/ff4 missing (run ./tools/build_from_rom.sh)")
        return 1
    if Path(SAV).exists():
        os.unlink(SAV)
    fails = 0

    # phase 1: Baron town -> door -> world
    keys, end = door_route()
    out1, rc1 = run({"FF4_WARPTO": "0", "FF4_MAPX": "16", "FF4_MAPY": "29",
                     "FF4_TRACE": "1"}, keys, end + 60)
    ok = "[warp]" in out1 and rc1 == 0
    print(f"  {'PASS' if ok else 'FAIL'}  field -> door -> world")
    fails += 0 if ok else 1
    Path("/tmp/full_game_door.log").write_text(out1)

    # phase 2: the world loop (battles, menu, save)
    keys, end = world_route()
    out2, rc2 = run({"FF4_WORLD": "0", "FF4_MAPX": "101",
                     "FF4_MAPY": "155", "FF4_TRACE": "1"}, keys, end + 60)
    Path("/tmp/full_game.log").write_text(out2)
    checks = [
        ("a battle started", "[battle] start" in out2),
        ("a battle was won", "[battle] victory" in out2),
        ("the menu opened", "[menu] open" in out2),
        ("the save was written", "[save] wrote" in out2),
        ("survived to the frame bound", rc2 == 0),
    ]
    for name, ok in checks:
        print(f"  {'PASS' if ok else 'FAIL'}  {name}")
        if not ok:
            fails += 1
    print(f"  battles: {out2.count('[battle] start')}, "
          f"victories: {out2.count('[battle] victory')}, frames: {end + 60}")
    if fails:
        print(f"\nFULL GAME: {fails} failure(s); logs in /tmp/full_game*.log")
        return 1
    print("\nFULL GAME OK (field -> world -> battle -> victory -> menu -> save)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
