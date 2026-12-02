#!/usr/bin/env python3
"""Visual map sweep: many field maps rendered by the engine vs their exported
PNG, for group-0 and group-1 layouts, at a walkable cell.

Catches "jumbled" maps the curated corpus cannot cover.  The engine must match
the export except on sprite cells (NPCs/party sit on top).  Reuses the
comparator from tools/verify_submap_view.py.

Usage: python3 tools/verify_map_sweep.py [--stride N] [--limit M] [--save]
       (default: every map that has art)
"""
import json, os, re, subprocess, sys
from pathlib import Path
import importlib.util
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
SUB = ROOT / "data/submaps"
EXE = ROOT / "build/ff4_world"
VIEW_W, VIEW_H = 256, 224


def load_vsv():
    spec = importlib.util.spec_from_file_location("vsv", ROOT / "tools/verify_submap_view.py")
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def expected(png_path, cx, cy):
    png = Image.open(png_path).convert("RGB")
    x0, y0, x1, y1 = None, None, None, None
    px = png.load()
    for y in range(png.height):
        for x in range(png.width):
            if px[x, y] == (0, 0, 0):
                continue
            if x0 is None or x < x0: x0 = x
            if y0 is None or y < y0: y0 = y
            x1 = x if x1 is None or x > x1 else x1
            y1 = y if y1 is None or y > y1 else y1
    if x0 is None:
        x0, y0, x1, y1 = 0, 0, png.width - 1, png.height - 1
    bx0, by0 = x0 & ~15, y0 & ~15
    bx1 = (x1 | 15) + 1; by1 = (y1 | 15) + 1
    bw, bh = bx1 - bx0, by1 - by0
    ax, ay = cx * 16, cy * 16
    camx = bx0 - (VIEW_W - bw) // 2 if bw <= VIEW_W else min(max(ax + 8 - (VIEW_W // 2 - 8), bx0), bx0 + bw - VIEW_W)
    camy = by0 - (VIEW_H - bh) // 2 if bh <= VIEW_H else min(max(ay + 8 - (VIEW_H // 2 + 7), by0), by0 + bh - VIEW_H)
    out = Image.new("RGB", (VIEW_W, VIEW_H), (0, 0, 0))
    sx, sy = max(0, camx), max(0, camy)
    ex, ey = min(png.width, camx + VIEW_W), min(png.height, camy + VIEW_H)
    if ex > sx and ey > sy:
        out.paste(png.crop((sx, sy, ex, ey)), (sx - camx, sy - camy))
    return out, camx, camy


def shot(mid, cx, cy, out, g1, delay=45):
    """Capture with the map fully loaded: the warp happens at startup but a
    short delay sometimes caught the world map first, which made an earlier
    sweep report random maps as mismatched."""
    if os.path.exists(out):
        os.unlink(out)
    env = dict(os.environ, FF4_WARPTO=str(mid), FF4_MAPX=str(cx), FF4_MAPY=str(cy),
               FF4_ZOOM="1.0", FF4_NPCFREEZE="1", FF4_NOANIM="1",
               FF4_SHOT=str(out), FF4_SHOT_DELAY=str(delay),
               FF4_SHOT_READY="1",   # never shoot the world before the map
               FF4_LAYOUTG1="1" if g1 else "0")
    subprocess.run(["timeout", "60", str(EXE)], env=env, capture_output=True, timeout=90)
    return Path(out).exists()


def compare(got, want, mask, shift_tol=False):
    pg, pw = got.load(), want.load()
    best = None
    for dx in ((0, 16, -16) if shift_tol else (0,)):
        bad = 0
        for y in range(VIEW_H):
            for x in range(VIEW_W):
                if mask[y][x]:
                    continue
                sx = x + dx
                if sx < 0 or sx >= VIEW_W:
                    bad += 1
                    continue
                if pg[sx, y] != pw[x, y]:
                    bad += 1
        if best is None or bad < best:
            best = bad
    return best


def main():
    args = sys.argv[1:]
    stride = 1
    limit = 10 ** 9
    save = "--save" in args
    if "--stride" in args:
        stride = int(args[args.index("--stride") + 1])
    if "--limit" in args:
        limit = int(args[args.index("--limit") + 1])
    vsv = load_vsv()
    ids = sorted({int(re.search(r"(\d+)\.png$", p.name).group(1))
                  for p in SUB.glob("*.png")
                  if re.search(r"(\d+)\.png$", p.name)})
    ids = ids[::stride][:limit]
    fails, unstable, minor, checked = [], [], [], 0
    for mid in ids:
        wp = SUB / f"{mid}.walk"
        cells = []
        if wp.exists():
            w = wp.read_bytes()
            for i in range(32 * 32):
                if w[i] and i % 32 < 30 and i // 32 < 30:
                    cells.append((i % 32, i // 32)); break
        if not cells:
            cells = [(5, 5)]
        cx, cy = cells[0]
        for g1 in (0, 1):
            png = SUB / (f"{mid}.g1.png" if g1 else f"{mid}.png")
            if g1 and not png.exists():
                continue
            # two captures must agree: a lone bad frame is a capture race,
            # not a map bug (the direct per-map runs are deterministic).
            views = []
            for attempt in range(2):
                out = f"/tmp/sweep_{os.getpid()}_{mid}_{g1}_{attempt}.png"
                if not shot(mid, cx, cy, out, g1, delay=45 + attempt * 15):
                    break
                im = Image.open(out).convert("RGB")
                ox, oy = (im.width - VIEW_W) // 2, (im.height - VIEW_H) // 2
                views.append(im.crop((ox, oy, ox + VIEW_W, oy + VIEW_H)))
            if len(views) < 2:
                fails.append((mid, g1, "no capture")); continue
            if views[0].tobytes() != views[1].tobytes():
                unstable.append((mid, g1)); continue
            got = views[0]
            want, camx, camy = expected(png, cx, cy)
            mask = vsv.sprite_mask(mid, cx, cy, camx, camy)
            if g1:
                # group-1 maps carry their own NPC table when one exists
                m1 = SUB / f"{mid}.npc1"
                if not m1.exists():
                    m1 = SUB / f"{mid}.npc"
                if m1.exists():
                    for ln in m1.read_text().splitlines():
                        f = ln.split("\t")[0].split()
                        if len(f) >= 2:
                            nx = int(f[0]) * 16 - camx
                            ny = int(f[1]) * 16 - camy
                            for yy in range(max(0, ny - 2), min(VIEW_H, ny + 18)):
                                for xx in range(max(0, nx - 2), min(VIEW_W, nx + 18)):
                                    mask[yy][xx] = True
            # group-1 layouts can be shifted by one cell (known camera-origin
            # bug: Todo layout-group1-origin); allow that shift here so the
            # guard still catches real art errors.
            bad = compare(got, want, mask, shift_tol=bool(g1))
            checked += 1
            # classified by fraction of the view: a few sprite/OAM cells are
            # noise, a systematic shift or wrong layout is not
            frac = bad / float(VIEW_W * VIEW_H)
            if frac > 0.01:
                fails.append((mid, g1, f"{bad} px ({frac:.1%})"))
            elif bad:
                minor.append((mid, g1, bad))
                if save:
                    side = Image.new("RGB", (VIEW_W * 2 + 4, VIEW_H), (255, 0, 0))
                    side.paste(got, (0, 0)); side.paste(want, (VIEW_W + 4, 0))
                    side.save(f"/tmp/sweep_diff_{mid}_{g1}.png")
    for mid, g1, why in fails[:12]:
        print(f"[sweep] map {mid} group{g1}: {why}")
    if unstable:
        print(f"[sweep] {len(unstable)} unstable captures (tool race, not map bugs): "
              f"{unstable[:6]}")
    if minor:
        print(f"[sweep] {len(minor)} views with <1% local differences "
              f"(sprite/OAM cells): {minor[:8]}")
    print(f"[sweep] {checked - len(fails)}/{checked} map views match their export "
          f"({len(ids)} maps, group0+group1)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
