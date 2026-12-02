#!/usr/bin/env python3
"""Guard: the shipped release is clean and opens the game.

Checks the tarball/package contains only runtime files (no ROM, no captures,
no demo or test assets), extracts it to a temp dir, runs the game headlessly,
and requires a rich, non-black frame.
"""
import os, shutil, subprocess, sys, tarfile
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
PKG = ROOT / "dist/ff4newlife"
TAR = ROOT / "FF4_NewLife-linux-x86_64.tar.gz"
BAD_NAMES = {"visual", "field", "demo.sh", "goldens.json"}


def main():
    if not PKG.exists() or not TAR.exists():
        print("[release] SKIP (run tools/package_release.sh first)")
        return 0
    bad = []
    for p in PKG.rglob("*"):
        rel = p.relative_to(PKG)
        if p.is_dir() and p.name in BAD_NAMES:
            bad.append(f"demo/test dir in package: {rel}")
        if p.suffix in (".smc", ".sfc", ".srm"):
            bad.append(f"ROM/save in package: {rel}")
        if p.name.endswith("_capture"):
            bad.append(f"capture dir in package: {rel}")
    for need in ("ff4", "run.sh", "README.txt", "data/world/overworld.ff4world"):
        if not (PKG / need).exists():
            bad.append(f"missing runtime file: {need}")

    tmp = Path("/tmp/ff4_release_check")
    shutil.rmtree(tmp, ignore_errors=True)
    tmp.mkdir(parents=True)
    with tarfile.open(TAR) as t:
        t.extractall(tmp)
    d = tmp / "ff4newlife"
    shot = Path("/tmp/ff4_release_shot.png")
    if shot.exists():
        shot.unlink()
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", FF4_SHOT=str(shot),
               FF4_SHOT_DELAY="45", FF4_MAXFRAMES="240")
    r = subprocess.run(["./ff4"], cwd=d, env=env, capture_output=True,
                       text=True, timeout=90)
    if r.returncode != 0:
        bad.append(f"release exited {r.returncode}")
    if not shot.exists():
        bad.append("release produced no frame")
    else:
        im = Image.open(shot).convert("RGB")
        ox, oy = (im.width - 256) // 2, (im.height - 224) // 2
        view = im.crop((ox, oy, ox + 256, oy + 224))
        cols = len(set(view.getdata()))
        if cols < 8:
            bad.append(f"release frame looks blank ({cols} colours)")
    for b in bad:
        print(f"[release] FAIL {b}")
    if bad:
        return 1
    size = TAR.stat().st_size // (1024 * 1024)
    print(f"[release] clean package ({size} MB), opens the game, "
          f"{len(list(PKG.rglob('*')))} files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
