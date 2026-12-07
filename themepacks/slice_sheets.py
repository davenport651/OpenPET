#!/usr/bin/env python3
"""Slice the winter chibi sprite sheets into individual frame PNGs.

Figures are segmented against the uniform cream background: column/row
profiles of non-background pixels give figure bands, each figure's
bounding box is square-cropped with a little padding (background-filled
where the crop runs off an edge) and saved at full resolution -
build_pack.py does the 128x128 downscale.
"""
from pathlib import Path

from PIL import Image

SRC = Path(__file__).resolve().parent / "chibi-sera-winter-src"
OUT = Path(__file__).resolve().parent / "chibi-sera-winter"
OUT.mkdir(exist_ok=True)

MOODS = ["content", "happy", "thinking", "excited",
         "smug", "worried", "grumpy", "sleepy"]
BATTLE = ["battle_ready", "battle_attack", "battle_damage",
          "battle_win", "battle_lose"]
WALK = ["walk_1", "walk_2"]

THRESH = 20  # color distance from background that counts as figure


def bands(profile, min_run=40, min_gap=25):
    """Contiguous runs of 'active' columns/rows in a boolean profile."""
    runs, start = [], None
    gap = 0
    for i, on in enumerate(profile):
        if on:
            if start is None:
                start = i
            gap = 0
        elif start is not None:
            gap += 1
            if gap > min_gap:
                if i - gap - start >= min_run:
                    runs.append((start, i - gap))
                start, gap = None, 0
    if start is not None and len(profile) - start >= min_run:
        runs.append((start, len(profile)))
    return runs


def slice_sheet(path, n_cols, n_rows, names):
    img = Image.open(path).convert("RGB")
    w, h = img.size
    px = img.load()
    bg = px[2, 2]

    def is_fig(x, y):
        r, g, b = px[x, y]
        return abs(r - bg[0]) + abs(g - bg[1]) + abs(b - bg[2]) > THRESH

    col_on = [any(is_fig(x, y) for y in range(0, h, 7)) for x in range(w)]
    row_on = [any(is_fig(x, y) for x in range(0, w, 7)) for y in range(h)]
    cols = bands(col_on)
    rows = bands(row_on)
    if len(cols) != n_cols or len(rows) != n_rows:
        print(f"  {path.name}: segmentation found {len(cols)}x{len(rows)} "
              f"bands, want {n_cols}x{n_rows} - falling back to equal split")
        cols = [(round(i * w / n_cols), round((i + 1) * w / n_cols))
                for i in range(n_cols)]
        rows = [(round(i * h / n_rows), round((i + 1) * h / n_rows))
                for i in range(n_rows)]

    idx = 0
    for r0, r1 in rows:
        for c0, c1 in cols:
            # figure bbox inside this cell
            xs, ys = [], []
            for y in range(r0, r1, 3):
                for x in range(c0, c1, 3):
                    if is_fig(x, y):
                        xs.append(x)
                        ys.append(y)
            if not xs:
                print(f"  {names[idx]}: EMPTY CELL, skipped")
                idx += 1
                continue
            bx0, bx1, by0, by1 = min(xs), max(xs), min(ys), max(ys)
            cx, cy = (bx0 + bx1) // 2, (by0 + by1) // 2
            side = int(max(bx1 - bx0, by1 - by0) * 1.10)
            x0, y0 = cx - side // 2, cy - side // 2
            canvas = Image.new("RGB", (side, side), bg)
            crop = img.crop((max(x0, 0), max(y0, 0),
                             min(x0 + side, w), min(y0 + side, h)))
            canvas.paste(crop, (max(-x0, 0), max(-y0, 0)))
            out_path = OUT / f"{names[idx]}.png"
            canvas.save(out_path)
            print(f"  {names[idx]:<14} cell({c0},{r0})-({c1},{r1}) "
                  f"bbox side {side} -> {out_path.name}")
            idx += 1


def main():
    sheets = sorted(SRC.glob("*.png"))
    by_kind = {p.name.split("-")[3]: p for p in sheets}
    print("moods sheet:")
    slice_sheet(by_kind["moods"], 4, 2, MOODS)
    print("battle sheet:")
    slice_sheet(by_kind["battle"], 5, 1, BATTLE)
    print("walk sheet:")
    slice_sheet(by_kind["walk"], 2, 1, WALK)


if __name__ == "__main__":
    main()
