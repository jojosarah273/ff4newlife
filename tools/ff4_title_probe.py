#!/usr/bin/env python3
"""Attribute each 8x8 cell of the pinned title frame to a source blob.

Matching is palette-independent: a cell and a blob tile match when their
colour-equality partitions agree (same shape), so an unknown palette cannot
hide the art source.  Blobs are tried as 4bpp and 2bpp tiles, with flips.
"""
import sys
from collections import Counter
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent


def signature(px):
    """canonical equality partition of an 8x8 pixel block"""
    ids, canon = {}, []
    for c in px:
        if c not in ids:
            ids[c] = len(ids)
        canon.append(ids[c])
    return tuple(canon)


def decode_tiles(blob, bpp):
    tsz = 8 * bpp
    out = []
    for i in range(len(blob) // tsz):
        rows = []
        for y in range(8):
            b = [blob[i * tsz + y * bpp + p] for p in range(bpp)]
            row = []
            for x in range(8):
                v = 0
                for p in range(bpp):
                    v |= ((b[p] >> (7 - x)) & 1) << p
                row.append(v)
            rows.append(row)
        out.append(rows)
    return out


def variants(tile):
    rows = [r[:] for r in tile]
    vs = []
    for fy in (0, 1):
        for fx in (0, 1):
            t = [r[:] for r in rows]
            if fy:
                t = t[::-1]
            if fx:
                t = [r[::-1] for r in t]
            vs.append(t)
    return vs


def sig_of_rows(rows):
    flat = [v for row in rows for v in row]
    return signature(flat)


def main():
    ref = Image.open(ROOT / "data/field/title_capture/snes9x_title.png").convert("RGB")
    gfx = (ROOT / "data/gfx/gfx/splashGraphics.bin").read_bytes()
    print(f"[title] frame {ref.size}, blob {len(gfx)} bytes, "
          f"{len(Counter(ref.getdata()))} colours")

    for bpp in (4, 2):
        tiles = decode_tiles(gfx, bpp)
        index = {}
        for t in tiles:
            for v in variants(t):
                index.setdefault(sig_of_rows(v), 0)
                index[sig_of_rows(v)] += 1
        hit = miss = blank = 0
        example = []
        for cy in range(0, ref.height, 8):
            for cx in range(0, ref.width, 8):
                cell = ref.crop((cx, cy, cx + 8, cy + 8))
                px = list(cell.getdata())
                if len(set(px)) == 1:
                    blank += 1
                    continue
                if sig_of_rows([[c for c in row] for row in
                                [[px[y * 8 + x] for x in range(8)] for y in range(8)]]) in index:
                    hit += 1
                else:
                    miss += 1
                    if len(example) < 3:
                        example.append((cx, cy))
        total = hit + miss
        pct = 100.0 * hit / total if total else 0
        print(f"[title] {bpp}bpp: {hit}/{total} non-blank cells attributed "
              f"({pct:.1f}%), blank {blank}, misses e.g. {example}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
