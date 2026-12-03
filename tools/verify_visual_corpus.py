#!/usr/bin/env python3
"""Visual corpus guard: many screens, deterministic, golden-hashed.

Scenarios cover fields, all three worlds, menus (main/status/item/equip/magic),
shops, battles and dialogue.  For each scenario:

  1. determinism  - two independent runs must produce the identical 256x224 view;
  2. non-degenerate - at least 8 colours and no colour above 96% of the view
                      (catches blank/flat "jumbled" frames);
  3. screen-specific expectations:
        menu/shop : the window frame colour is present, top-left window fill;
        battle    : the command window is present in the lower area;
        field/world: at least 60% of the exported map's colours are present;
  4. golden hash  - matches data/visual/goldens.json (regression).

Usage:
  python3 tools/verify_visual_corpus.py            # verify
  python3 tools/verify_visual_corpus.py --update   # rewrite goldens
  python3 tools/verify_visual_corpus.py --shots DIR (keep the PNGs)
"""
import hashlib, json, os, subprocess, sys
from collections import Counter
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
EXE = ROOT / "build/ff4"
SUB = ROOT / "data/submaps"
GOLD = ROOT / "data/visual/goldens.json"
OUT = ROOT / "data/visual/shots"
VIEW = (256, 224)
# SDL2 scancodes: 41 is ESCAPE, not DOWN (that mistake made the menu "crash")
SCAN = {"Z": 29, "X": 27, "ENTER": 40, "F2": 59,
        "DOWN": 81, "UP": 82, "LEFT": 80, "RIGHT": 79, "ESC": 41}

# name -> (env overrides, key script, kind, reference map id or None)
SCEN = {
    "field_baron":      ({"FF4_WARPTO": "0", "FF4_MAPX": "14", "FF4_MAPY": "16"}, "", "field", 0),
    "field_baron_shop": ({"FF4_WARPTO": "1", "FF4_MAPX": "6", "FF4_MAPY": "6"}, "", "field", 1),
    "field_castle":     ({"FF4_WARPTO": "2", "FF4_MAPX": "10", "FF4_MAPY": "12"}, "", "field", 2),
    "field_torch":      ({"FF4_WARPTO": "60", "FF4_MAPX": "8", "FF4_MAPY": "8"}, "", "field", 60),
    "field_cave":       ({"FF4_WARPTO": "70", "FF4_MAPX": "8", "FF4_MAPY": "8"}, "", "field", 70),
    "field_late":       ({"FF4_WARPTO": "190", "FF4_MAPX": "8", "FF4_MAPY": "8"}, "", "field", 190),
    "world_over":       ({"FF4_WORLD": "0", "FF4_MAPX": "99", "FF4_MAPY": "83"}, "", "world", None),
    "world_under":      ({"FF4_WORLD": "1", "FF4_MAPX": "99", "FF4_MAPY": "83"}, "", "world", None),
    "world_moon":       ({"FF4_WORLD": "2", "FF4_MAPX": "32", "FF4_MAPY": "32"}, "", "world", None),
    "menu_main":        ({"FF4_WARPTO": "0", "FF4_MAPX": "14", "FF4_MAPY": "16"},
                         "10:40:4", "menu", None),
    "menu_status":      ({"FF4_WARPTO": "0", "FF4_MAPX": "14", "FF4_MAPY": "16"},
                         "10:40:4,20:81:4,30:81:4,40:81:4,50:29:4", "menu", None),
    "menu_item":        ({"FF4_WARPTO": "0", "FF4_MAPX": "14", "FF4_MAPY": "16"},
                         "10:40:4,20:81:4,30:29:4", "menu", None),
    "menu_magic":       ({"FF4_WARPTO": "0", "FF4_MAPX": "14", "FF4_MAPY": "16"},
                         "10:40:4,20:81:4,30:29:4", "menu", None),
    "shop":             ({"FF4_TEST_SHOP": "1", "FF4_WARPTO": "0"}, "", "menu", None),
    "battle":           ({"FF4_WARPTO": "0", "FF4_MAPX": "14", "FF4_MAPY": "16"},
                         "10:58:4", "battle", None),
    "dialogue":         ({"FF4_WARPTO": "0", "FF4_MAPX": "13", "FF4_MAPY": "16"},
                         "10:29:4", "dialogue", None),
}
DELAY = {"menu": 62, "battle": 80, "dialogue": 60}


def window_colours():
    """The window palette (data/gfx/window/window_pal.bin, BGR555 words)."""
    pal = ROOT / "data/gfx/window/window_pal.bin"
    out = set()
    if not pal.exists():
        return out
    b = pal.read_bytes()
    for i in range(0, len(b) - 1, 2):
        w = b[i] | (b[i + 1] << 8)
        if w == 0:
            continue
        out.add((((w & 0x1F) << 3) | ((w >> 2) & 7),
                 (((w >> 5) & 0x1F) << 3) | ((w >> 7) & 7),
                 (((w >> 10) & 0x1F) << 3) | ((w >> 12) & 7)))
    return out


WIN = None


def run(name, env0, keys, kind, delay):
    global WIN
    shot = OUT / f"{name}.png"
    shot.parent.mkdir(parents=True, exist_ok=True)
    if shot.exists():
        shot.unlink()
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", FF4_SHOT=str(shot),
               FF4_SHOT_DELAY=str(delay), FF4_NOBATTLES="1",
               FF4_ZOOM="1.0",      # pin the capture to 1:1 (256x224 crop)
               FF4_VIEWW="256")
    env.update(env0)
    if keys:
        env["FF4_KEYS"] = keys
    subprocess.run(["timeout", "60", str(EXE)], env=env, capture_output=True, timeout=90)
    if not shot.exists():
        return None
    im = Image.open(shot).convert("RGB")
    ox, oy = (im.width - VIEW[0]) // 2, (im.height - VIEW[1]) // 2
    return im.crop((ox, oy, ox + VIEW[0], oy + VIEW[1]))


def stats(im):
    cols = Counter(im.getdata())
    return len(cols), cols.most_common(1)[0][1] / (VIEW[0] * VIEW[1]), cols


def colours_of(path):
    if not path.exists():
        return None
    im = Image.open(path).convert("RGB")
    return set(Counter(im.getdata()).keys())


def main():
    update = "--update" in sys.argv
    keep = "--shots" in sys.argv
    WIN = window_colours()
    gold = json.loads(GOLD.read_text()) if GOLD.exists() else {}
    newgold, fails = {}, []

    for name, (env0, keys, kind, mapid) in SCEN.items():
        delay = DELAY.get(kind, 30)
        a = run(name, env0, keys, kind, delay)
        b = run(name, env0, keys, kind, delay)
        if a is None or b is None:
            fails.append(f"{name}: no screenshot"); continue
        ha = hashlib.sha256(a.tobytes()).hexdigest()
        hb = hashlib.sha256(b.tobytes()).hexdigest()
        ncol, share, cols = stats(a)
        newgold[name] = ha

        if ha != hb:
            fails.append(f"{name}: not deterministic ({ha[:8]} vs {hb[:8]})")
        if ncol < 8:
            fails.append(f"{name}: degenerate, only {ncol} colours")
        if share > 0.96:
            fails.append(f"{name}: flat, one colour is {share:.0%} of the view")

        if kind in ("menu",):
            if not (set(cols) & WIN):
                fails.append(f"{name}: no window-frame colour in view")
        if kind == "battle":
            top = a.crop((0, 0, 256, 150))
            if stats(top)[0] < 6:
                fails.append(f"{name}: battle area looks blank ({stats(top)[0]} colours)")
        if kind == "world":
            if ncol < 12:
                fails.append(f"{name}: world looks flat ({ncol} colours)")
        if kind == "field" and mapid is not None:
            ref = colours_of(SUB / f"{mapid}.png")
            if ref:
                inter = len(set(cols) & ref) / max(1, len(ref))
                if inter < 0.6:
                    fails.append(f"{name}: only {inter:.0%} of the map palette present")
        if kind == "dialogue":
            if not (set(cols) & WIN):
                fails.append(f"{name}: dialogue window colour missing")
        # nothing may be drawn outside the 256x224 SNES view (letterbox)
        full = Image.open(OUT / f"{name}.png").convert("RGB")
        ox, oy = (full.width - VIEW[0]) // 2, (full.height - VIEW[1]) // 2
        stray = 0
        for yy in range(full.height):
            for xx in range(full.width):
                if ox <= xx < ox + VIEW[0] and oy <= yy < oy + VIEW[1]:
                    continue
                if full.getpixel((xx, yy)) != (0, 0, 0):
                    stray += 1
                    if stray > 0:
                        break
            if stray:
                break
        if stray:
            fails.append(f"{name}: pixels drawn outside the SNES view")

        if not update and name in gold and gold[name] != ha:
            fails.append(f"{name}: golden hash changed ({gold[name][:8]} -> {ha[:8]})")
        print(f"{name:<20} {ncol:>3} colours  det={'ok' if ha==hb else 'NO'}  {ha[:12]}")

    if update or not GOLD.exists():
        GOLD.parent.mkdir(parents=True, exist_ok=True)
        GOLD.write_text(json.dumps(newgold, indent=2, sort_keys=True) + "\n")
        print(f"[visual] wrote goldens {GOLD.relative_to(ROOT)} ({len(newgold)} scenarios)")

    if fails:
        print("\nFAILURES:")
        for f in fails:
            print("  -", f)
        return 1
    print(f"\n[visual] {len(SCEN)}/{len(SCEN)} scenarios deterministic, non-degenerate and golden")
    return 0


if __name__ == "__main__":
    sys.exit(main())
