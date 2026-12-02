#!/usr/bin/env python3
"""ROM-hack guard: a patched ROM changes the running game.

1. copy the ROM, patch the first chest record of map 0 (item id);
2. re-extract the trigger table straight from the patched ROM;
3. run the engine twice from a temp data tree (vanilla vs patched) and
   require the chest to log the vanilla item and the patched item.

Proves the engine is ROM-driven (no vanilla constants) end to end.
"""
import os, shutil, subprocess, sys
import importlib.util
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TMP = Path("/tmp/ff4_romhack")
ENGINE = ROOT / "build/ff4"
ROM = ROOT / "ff2.smc"


def load_trig():
    spec = importlib.util.spec_from_file_location("trig", ROOT / "tools/ff4_rom_triggers.py")
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def chest_item_offset(rom, tr, map_id=0):
    """File offset of the item byte of the first chest record of a map."""
    offs = [rom[tr.PTR_BASE + i * 2] | (rom[tr.PTR_BASE + i * 2 + 1] << 8)
            for i in range(256)]
    p = tr.REC_BASE + offs[map_id]
    for _ in range(64):
        if rom[p] == 0xFF:
            break
        if rom[p + 2] == 0xFE:
            return p + 4, rom[p + 4]
        p += 5
    return None, None


def run_engine(data_dir, tag):
    """Run the engine with a data dir, walk to the chest, press Z."""
    root = TMP / f"run_{tag}"
    root.mkdir(parents=True, exist_ok=True)
    d = root / "data"
    if d.is_symlink() or d.is_dir():
        shutil.rmtree(d) if d.is_dir() and not d.is_symlink() else d.unlink()
    d.mkdir()
    for e in (ROOT / "data").iterdir():
        if e.name == "submaps":
            (d / "submaps").mkdir()
            for s in e.iterdir():
                if tag == "patched" and s.name in ("0.trig", "0.trig1"):
                    continue
                os.symlink(s, d / "submaps" / s.name)
        else:
            os.symlink(e, d / e.name)
    if tag == "patched":
        shutil.copy(TMP / "trig_out/0.trig", d / "submaps/0.trig")
        src = ROOT / "data/submaps/0.trig1"
        if src.exists():
            shutil.copy(src, d / "submaps/0.trig1")
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", FF4_WARPTO="0",
               FF4_MAPX="9", FF4_MAPY="2", FF4_FACING="3", FF4_KEYS="20:29:6",
               FF4_SHOT=str(TMP / f"shot_{tag}.png"), FF4_SHOT_DELAY="40")
    try:
        r = subprocess.run([str(ENGINE)], cwd=root, env=env, capture_output=True,
                           text=True, timeout=60)
        out = r.stdout
    except subprocess.TimeoutExpired as e:
        out = (e.stdout or b"").decode() if isinstance(e.stdout, bytes) else (e.stdout or "")
    for line in out.splitlines():
        if line.startswith("[chest]"):
            return line
    return ""


def main():
    if not ROM.exists() or not ENGINE.exists():
        print("[romhack] SKIP (ROM or build/ff4 missing)")
        return 0
    tr = load_trig()
    rom = bytearray(ROM.read_bytes())
    off, vanilla = chest_item_offset(rom, tr)
    if off is None:
        print("[romhack] FAIL no chest found on map 0")
        return 1
    new_item = 0x64 if vanilla != 0x64 else 0x65
    shutil.rmtree(TMP, ignore_errors=True)
    TMP.mkdir(parents=True)
    patched = bytearray(rom)
    patched[off] = new_item
    (TMP / "patched.smc").write_bytes(patched)

    # extract triggers from the patched ROM
    subprocess.run([sys.executable, str(ROOT / "tools/ff4_rom_triggers.py"),
                    str(TMP / "patched.smc"), str(TMP / "trig_out")],
                   check=True, capture_output=True)

    base = (ROOT / "data/submaps/0.trig").read_text()
    patched_trig = (TMP / "trig_out/0.trig").read_text()
    if base == patched_trig:
        print("[romhack] FAIL patched ROM produced identical triggers")
        return 1
    exp = base.splitlines()[0].split()
    exp[4] = str(new_item)
    got = patched_trig.splitlines()[0].split()
    if exp != got:
        print(f"[romhack] FAIL trigger line {got} != expected {exp}")
        return 1

    v = run_engine(None, "vanilla")
    p = run_engine(None, "patched")
    ok_v = f"item {vanilla}" in v
    ok_p = f"item {new_item}" in p
    print(f"[romhack] vanilla: {v or '(no chest line)'}")
    print(f"[romhack] patched: {p or '(no chest line)'}")
    if not (ok_v and ok_p):
        print("[romhack] FAIL the engine did not follow the ROM patch")
        return 1
    print(f"[romhack] PASS item {vanilla} -> {new_item} follows the patched ROM")
    return 0


if __name__ == "__main__":
    sys.exit(main())
