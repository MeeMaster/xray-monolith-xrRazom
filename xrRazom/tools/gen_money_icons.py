#!/usr/bin/env python3
"""
Generate the hryvnia (UAH) money-item icon atlas + DLTX override for xrRazom.

This is the SINGLE SOURCE OF TRUTH for the money icons: it writes BOTH
  - the atlas DDS:  xrRazom/gamedata/textures/ui/xrr_money_uah.dds
  - the DLTX:       xrRazom/gamedata/configs/mod_system_xrr_money_icons.ltx
so the texture layout and the item->cell mapping can never drift apart.

Atlas is a 6x2(+1) grid of 50x50 px cells (engine INV_GRID_WIDTHF) in the
top-left of a 512x128 DXT5 texture:
  row 0: single notes 10/50/100/500/1000/5000  + coins (col 6)
  row 1: range "pile" stacks (front note + a second nominal tilted behind)

Source images (one per denomination, named by number; coins optional):
  10.* 50.* 100.* 500.* 1000.* 5000.*  (banknotes, ~2:1, jpg/png)
  coins.*                               (coin pile, square-ish, png w/ alpha)

Usage:
    pip install Pillow
    python gen_money_icons.py [SRC_DIR]
"""
import sys, os, glob
from PIL import Image

if len(sys.argv) < 2:
    sys.stderr.write("usage: python gen_money_icons.py SRC_DIR\n")
    sys.exit(2)
SRC_DIR = sys.argv[1]

# ── Tunables ──────────────────────────────────────────────────────────────────
CELL     = 50               # px per grid cell (engine INV_GRID_WIDTHF/HEIGHTF)
NOTE_W   = 47               # banknote width inside a cell
COIN_SZ  = 48               # coin pile fit box inside a cell
ANGLE    = 18               # tilt (deg) of the back note in a pile
TEX_W, TEX_H = 512, 128     # power-of-two atlas; icons live in the top-left
TEX_NAME = "ui\\xrr_money_uah"   # icons_texture value (engine appends .dds)

# ── Atlas: which icon is rendered at each (col,row) cell ──────────────────────
# render specs: ("note",key) | ("coins",key) | ("pile",front,back)
ATLAS = [
    (0, 0, ("note", "10")),   (1, 0, ("note", "50")),    (2, 0, ("note", "100")),
    (3, 0, ("note", "500")),  (4, 0, ("note", "1000")),  (5, 0, ("note", "5000")),
    (6, 0, ("coins", "coins")),
    (0, 1, ("pile", "10", "50")),    (1, 1, ("pile", "50", "100")),
    (2, 1, ("pile", "100", "500")),  (3, 1, ("pile", "500", "1000")),
    (4, 1, ("pile", "1000", "5000")),(5, 1, ("pile", "5000", "5000")),
]

# ── Money section -> atlas cell (col,row). Drives the DLTX. ───────────────────
SECTIONS = {
    "money_10": (0, 0), "money_50": (1, 0), "money_100": (2, 0),
    "money_500": (3, 0), "money_1000": (4, 0), "money_5000": (5, 0),
    "roubles": (6, 0),                                  # small change -> coins
    "money_10_50": (0, 1), "money_50_100": (1, 1),
    "money_100_200": (2, 1), "money_200_300": (2, 1),
    "money_300_400": (2, 1), "money_400_500": (2, 1),
    "money_500_600": (3, 1), "money_600_700": (3, 1), "money_700_800": (3, 1),
    "money_800_900": (3, 1), "money_900_1000": (3, 1),
    "money_1000_5000": (4, 1), "money_5000_end": (5, 1),
}
REQUIRED = ["10", "50", "100", "500", "1000", "5000"]   # coins is optional

# ── Paths (relative to this script: xrRazom/tools/) ───────────────────────────
HERE     = os.path.dirname(os.path.abspath(__file__))
REPO     = os.path.normpath(os.path.join(HERE, "..", ".."))
OUT_DDS  = os.path.join(REPO, "xrRazom", "gamedata", "textures", "ui", "xrr_money_uah.dds")
OUT_LTX  = os.path.join(REPO, "xrRazom", "gamedata", "configs", "mod_system_xrr_money_icons.ltx")
OUT_PREV = os.path.join(HERE, "_money_preview.png")


def load_fit(path, max_w, max_h):
    """Open, autocrop uniform/transparent border, scale to fit (max_w,max_h) keep aspect."""
    im = Image.open(path).convert("RGBA")
    bbox = im.getbbox()
    if bbox:
        im = im.crop(bbox)
    w, h = im.size
    s = min(max_w / w, max_h / h)
    return im.resize((max(1, round(w * s)), max(1, round(h * s))), Image.LANCZOS)


def centered(img):
    c = Image.new("RGBA", (CELL, CELL), (0, 0, 0, 0))
    c.alpha_composite(img, ((CELL - img.width) // 2, (CELL - img.height) // 2))
    return c


def pile(front, back):
    c = Image.new("RGBA", (CELL, CELL), (0, 0, 0, 0))
    b = back.rotate(ANGLE, expand=True, resample=Image.BICUBIC)
    c.alpha_composite(b, ((CELL - b.width) // 2 - 3, (CELL - b.height) // 2 - 3))
    c.alpha_composite(front, ((CELL - front.width) // 2 + 3, (CELL - front.height) // 2 + 3))
    return c


def build_dds(imgs):
    atlas = Image.new("RGBA", (TEX_W, TEX_H), (0, 0, 0, 0))
    for col, row, spec in ATLAS:
        kind = spec[0]
        if kind == "note" and spec[1] in imgs:
            cell = centered(imgs[spec[1]])
        elif kind == "coins" and spec[1] in imgs:
            cell = centered(imgs[spec[1]])
        elif kind == "pile" and spec[1] in imgs and spec[2] in imgs:
            cell = pile(imgs[spec[1]], imgs[spec[2]])
        else:
            continue
        atlas.alpha_composite(cell, (col * CELL, row * CELL))
    os.makedirs(os.path.dirname(OUT_DDS), exist_ok=True)
    atlas.save(OUT_DDS, pixel_format="DXT5")
    prev = Image.new("RGBA", (350, 100), (60, 60, 60, 255))
    prev.alpha_composite(atlas.crop((0, 0, 350, 100)))
    prev.resize((1400, 400), Image.NEAREST).convert("RGB").save(OUT_PREV)


def build_dltx(has_coins):
    BS = chr(92)
    head = [
        "; xrRazom: hryvnia (UAH) money item icons.  GENERATED by xrRazom/tools/gen_money_icons.py",
        "; mod_system_* (NOT mod_items_money_*): the DLTX mod_<base> scan only runs for the ROOT",
        "; config file (system.ltx); items_money.ltx is #included, so a mod_items_money_* override",
        "; is never processed. system.ltx is the root, so ![money_*] here patches the (include-",
        "; defined) money sections. Repoints money items at textures/ui/xrr_money_uah.dds via the",
        "; engine per-item icons_texture field (UICellCustomItems, 50px/grid-cell).",
        "",
    ]
    out = list(head)
    for sec, (x, y) in SECTIONS.items():
        if sec == "roubles" and not has_coins:
            continue                      # no coin art -> leave roubles vanilla
        out += [f"![{sec}]",
                f"icons_texture  = {TEX_NAME}",
                f"inv_grid_x     = {x}",
                f"inv_grid_y     = {y}",
                "inv_grid_width  = 1",
                "inv_grid_height = 1",
                ""]
    os.makedirs(os.path.dirname(OUT_LTX), exist_ok=True)
    open(OUT_LTX, "w", encoding="ascii", newline="\r\n").write("\n".join(out))


def main():
    found = {}
    for f in glob.glob(os.path.join(SRC_DIR, "*")):
        key = os.path.splitext(os.path.basename(f))[0]
        found[key] = f
    missing = [k for k in REQUIRED if k not in found]
    if missing:
        sys.exit(f"ERROR: missing source notes in {SRC_DIR}: {missing}")

    imgs = {k: load_fit(found[k], NOTE_W, CELL) for k in REQUIRED}
    has_coins = "coins" in found
    if has_coins:
        imgs["coins"] = load_fit(found["coins"], COIN_SZ, COIN_SZ)

    build_dds(imgs)
    build_dltx(has_coins)

    print(f"src     : {SRC_DIR}")
    print(f"atlas   : {OUT_DDS}  ({os.path.getsize(OUT_DDS)} bytes, {TEX_W}x{TEX_H} DXT5)")
    print(f"dltx    : {OUT_LTX}  ({sum(1 for s in SECTIONS if not (s=='roubles' and not has_coins))} sections)")
    print(f"preview : {OUT_PREV}")
    print(f"coins   : {'included (roubles -> coins)' if has_coins else 'NOT found (roubles left vanilla)'}")


if __name__ == "__main__":
    main()
