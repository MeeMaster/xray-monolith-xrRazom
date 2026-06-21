#!/usr/bin/env python3
"""
Generate the hryvnia (UAH) money-item inventory icon atlas for xrRazom.

Composites 6 source banknote images into a 512x128 DXT5 DDS:
  row 0 = single notes        (10, 50, 100, 500, 1000, 5000)
  row 1 = range "pile" stacks (front note + a second nominal tilted behind)
Each cell is 50x50 px (engine INV_GRID_WIDTHF), so the atlas is 6x2 cells in
the top-left 300x100 of a 512x128 power-of-two texture.

Output:  xrRazom/gamedata/textures/ui/xrr_money_uah.dds   (the game asset)
         xrRazom/tools/_money_preview.png                 (4x preview, NEAREST)

The DLTX that points the money items at this atlas is STATIC and lives in
xrRazom/gamedata/configs/mod_system_xrr_money_icons.ltx — it does NOT need
regenerating when you swap the source images, as long as the LAYOUT below
(SINGLES order + PILES) is unchanged. If you change the layout, update that
.ltx to match (see docs/money_icons.md).

Usage:
    pip install Pillow
    python gen_money_icons.py [SRC_DIR]

SRC_DIR (default below) must contain one image per denomination named by the
number: 10.*, 50.*, 100.*, 500.*, 1000.*, 5000.*  (jpg/png, any size, ~2:1).
"""
import sys, os, glob
from PIL import Image

# ── Source images ─────────────────────────────────────────────────────────────
# Override by passing a folder as the first CLI argument.
SRC_DIR = sys.argv[1] if len(sys.argv) > 1 else r"C:/Users/riabk/Downloads/UAH"

# ── Layout (must match mod_system_xrr_money_icons.ltx) ─────────────────────────
CELL    = 50            # px per grid cell (engine INV_GRID_WIDTHF/HEIGHTF)
NOTE_W  = 47            # note width inside a cell (leaves a 1-2px margin)
ANGLE   = 18            # tilt (deg) of the back note in a pile
TEX_W, TEX_H = 512, 128 # power-of-two atlas; icons live in the top-left 300x100

# row 0, columns 0..5
SINGLES = ["10", "50", "100", "500", "1000", "5000"]
# row 1, columns 0..5 — (front nominal, back nominal tilted behind)
PILES   = [("10", "50"), ("50", "100"), ("100", "500"),
           ("500", "1000"), ("1000", "5000"), ("5000", "5000")]

# ── Paths (relative to this script: xrRazom/tools/) ───────────────────────────
HERE      = os.path.dirname(os.path.abspath(__file__))
REPO      = os.path.normpath(os.path.join(HERE, "..", ".."))
OUT_DDS   = os.path.join(REPO, "xrRazom", "gamedata", "textures", "ui", "xrr_money_uah.dds")
OUT_PREV  = os.path.join(HERE, "_money_preview.png")


def load_note(path):
    """Open, autocrop any uniform/transparent border, scale to NOTE_W (keep aspect)."""
    im = Image.open(path).convert("RGBA")
    bbox = im.getbbox()
    if bbox:
        im = im.crop(bbox)
    w, h = im.size
    return im.resize((NOTE_W, max(1, round(NOTE_W * h / w))), Image.LANCZOS)


def single(note):
    c = Image.new("RGBA", (CELL, CELL), (0, 0, 0, 0))
    c.alpha_composite(note, ((CELL - note.width) // 2, (CELL - note.height) // 2))
    return c


def pile(front, back):
    """front note straight on top, back note tilted ANGLE deg peeking behind."""
    c = Image.new("RGBA", (CELL, CELL), (0, 0, 0, 0))
    b = back.rotate(ANGLE, expand=True, resample=Image.BICUBIC)
    c.alpha_composite(b, ((CELL - b.width) // 2 - 3, (CELL - b.height) // 2 - 3))
    c.alpha_composite(front, ((CELL - front.width) // 2 + 3, (CELL - front.height) // 2 + 3))
    return c


def main():
    found = {}
    for f in glob.glob(os.path.join(SRC_DIR, "*")):
        key = os.path.splitext(os.path.basename(f))[0]
        if key in SINGLES:
            found[key] = f
    missing = [k for k in SINGLES if k not in found]
    if missing:
        sys.exit(f"ERROR: missing source notes in {SRC_DIR}: {missing}")

    notes = {k: load_note(found[k]) for k in SINGLES}

    atlas = Image.new("RGBA", (TEX_W, TEX_H), (0, 0, 0, 0))
    for x, k in enumerate(SINGLES):
        atlas.alpha_composite(single(notes[k]), (x * CELL, 0))
    for x, (fk, bk) in enumerate(PILES):
        atlas.alpha_composite(pile(notes[fk], notes[bk]), (x * CELL, CELL))

    os.makedirs(os.path.dirname(OUT_DDS), exist_ok=True)
    atlas.save(OUT_DDS, pixel_format="DXT5")

    prev = Image.new("RGBA", (300, 100), (60, 60, 60, 255))
    prev.alpha_composite(atlas.crop((0, 0, 300, 100)))
    prev.resize((1200, 400), Image.NEAREST).convert("RGB").save(OUT_PREV)

    print(f"src     : {SRC_DIR}")
    print(f"atlas   : {OUT_DDS}  ({os.path.getsize(OUT_DDS)} bytes, {TEX_W}x{TEX_H} DXT5)")
    print(f"preview : {OUT_PREV}")
    print(f"layout  : row0 singles {SINGLES}")
    print(f"          row1 piles   {PILES}")


if __name__ == "__main__":
    main()
