#!/usr/bin/env python3
"""
Guard for the battle scene (the verified ff4_battle_* engine on the
ROM-faithful renderer).

The engine is unit-tested (tests/test_battle.c); this guard proves the
*scene wiring*: a battle starts from the real formation data, the party
gets command windows on ATB ready, actions deal damage, and the battle
resolves back to the field with a victory banner.

Usage: python3 tools/verify_battle_scene.py
"""
import os
import re
import subprocess
import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
EXE = ROOT / "build" / "ff4_world"
VIEW_W, VIEW_H = 256, 224


def run(keys, delay, shot, extra=None, timeout_s=200):
    env = dict(os.environ)
    env.update({"SDL_VIDEODRIVER": "dummy", "FF4_WARPTO": "0",
                "FF4_MAPX": "14", "FF4_MAPY": "16", "FF4_TRACE": "1",
                "FF4_ZOOM": "1.0", "FF4_NPCFREEZE": "1",
                "FF4_KEYS": keys, "FF4_SHOT": shot,
                "FF4_SHOT_DELAY": str(delay), "FF4_NOBATTLES": "1"})
    if extra:
        for k, v in extra.items():
            env.pop(k, None) if v is None else env.update({k: v})
    r = subprocess.run(["timeout", str(timeout_s), str(EXE)], env=env,
                       capture_output=True, text=True, timeout=timeout_s + 20)
    out = r.stdout + r.stderr
    img = None
    if Path(shot).exists():
        im = Image.open(shot).convert("RGB")
        ox, oy = (im.width - VIEW_W) // 2, (im.height - VIEW_H) // 2
        img = im.crop((ox, oy, ox + VIEW_W, oy + VIEW_H))
    return out, img


def main():
    fails = []

    # 1. start a battle (F2 forced, formation 0 = three imps) and let it
    #    run: commands must be asked, damage dealt, victory reached.
    out, _ = run("10:59:2", 2800, "/tmp/battle_end.png",
                 {"FF4_BATTLE": "0"}, timeout_s=260)
    # a second, short run for the window screenshot (the long one ends
    # back on the field, by design)
    _, img = run("10:59:2,150:29:2", 220, "/tmp/battle_win.png",
                 {"FF4_BATTLE": "0"})
    started = "[battle] start formation 0" in out
    asked = out.count("[battle] asking slot")
    hp = re.findall(r"m0 (\d+)/(\d+) m1 (\d+)/(\d+)", out)
    victory = "[battle] victory" in out
    print(f"battle: start={started} command_asks={asked} victory={victory}")
    if not started:
        fails.append("the battle did not start from formation 0")
    if asked == 0:
        fails.append("no command window was opened (ATB ready path)")
    if not hp:
        fails.append("no battle state trace (monster HP) seen")
    else:
        lows = [int(a) for a, b, c, d in hp]
        if not any(v < 6 for v in lows):
            fails.append(f"monsters never took damage (m0 HP {lows[:5]})")
        else:
            print(f"  monster HP fell to {min(lows)} (damage dealt)")
    if not victory:
        fails.append("the battle never resolved with a victory")

    # 2. the battle window draws in the locked window geometry
    if img is None:
        fails.append("battle capture failed")
    else:
        px = img.load()

        def white(c):
            return c[0] > 230 and c[1] > 230 and c[2] > 230

        rows = [y for y in range(224)
                if sum(1 for x in range(256) if white(px[x, y])) > 120]
        ink = sum(1 for y in range(12, 100) for x in range(8, 200)
                  if white(px[x, y]))
        print(f"  battle window border rows {rows[:2]}, ink {ink}")
        if not rows:
            fails.append("no battle window border drawn")
        if ink < 100:
            fails.append("no battle text drawn")

    if fails:
        print("\nFAILURES:")
        for f in fails:
            print("  -", f)
        return 1
    print("\nbattle scene OK (formation start, ATB commands, damage, "
          "victory, window)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
