#!/usr/bin/env python3
"""Other-player map arrow (ui\\xrr_map_arrow.dds).

One white chevron, centred, pointing up: the engine rotates a heading="1"
map spot around its centre with forward = up (same convention as the
vanilla ui_icons_newPDA_manArrow), and the colour is applied by the
<texture r g b> tint in configs/ui/map_spots_xrr.xml, so the glyph stays
white here. Re-run after changing the drawing; commit the regenerated .dds.
"""

import os
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", ".."))
OUT_DDS = os.path.join(REPO, "xrRazom", "gamedata", "textures", "ui", "xrr_map_arrow.dds")
OUT_PREV = os.path.join(HERE, "_map_arrow_preview.png")

SIZE = 32
SS = 4  # supersample for smooth edges


def chevron(size):
    s = size * SS
    im = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    cx = s / 2
    tip = s * 0.08
    base = s * 0.92
    notch = s * 0.66
    half = s * 0.36
    pts = [(cx, tip), (cx + half, base), (cx, notch), (cx - half, base)]
    # dark rim first so the white glyph reads on both pale and dark map tiles
    d.polygon(pts, fill=(0, 0, 0, 200))
    d.line(pts + [pts[0]], fill=(0, 0, 0, 200), width=SS * 3, joint="curve")
    d.polygon(pts, fill=(255, 255, 255, 255))
    return im.resize((size, size), Image.LANCZOS)


def main():
    glyph = chevron(SIZE)
    os.makedirs(os.path.dirname(OUT_DDS), exist_ok=True)
    glyph.save(OUT_DDS, pixel_format="DXT5")

    prev = Image.new("RGBA", (SIZE * 6, SIZE * 6), (90, 80, 60, 255))
    prev.alpha_composite(glyph.resize((SIZE * 6, SIZE * 6), Image.NEAREST))
    prev.save(OUT_PREV)
    print(f"texture : {OUT_DDS}")
    print(f"preview : {OUT_PREV}")


if __name__ == "__main__":
    main()
