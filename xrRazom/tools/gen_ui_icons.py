#!/usr/bin/env python3
"""xrRazom UI icon atlas (ui\\xrr_icons.dds) — currently the send-money
envelope button.

Single source of truth: this script draws the icons AND documents the cell
layout the textures_descr regions (configs/ui/textures_descr/ui_xrrazom.xml)
must match. Re-run after changing the drawing; commit the regenerated .dds.

Layout (64x64 DXT5):
  row 0 (y=0..31):  envelope, normal   -> ui_xrr_money_send_e / _d
  row 1 (y=32..63): envelope, bright   -> ui_xrr_money_send_h / _t
Each icon is 52x32, drawn at x=0 of its row.
"""

import os
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", ".."))
OUT_DDS = os.path.join(REPO, "xrRazom", "gamedata", "textures", "ui", "xrr_icons.dds")
OUT_PREV = os.path.join(HERE, "_icons_preview.png")

ICON_W, ICON_H = 52, 32
TEX_W, TEX_H = 64, 64


def shade(rgb, k):
    return tuple(min(255, round(c * k)) for c in rgb) + (255,)


def envelope(k):
    """Classic closed-envelope glyph, STALKER-ish desaturated tan on khaki.
    k scales brightness (1.0 normal, ~1.3 for the hover/pressed state)."""
    im = Image.new("RGBA", (ICON_W, ICON_H), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    body    = shade((88, 84, 66), k)
    outline = shade((205, 196, 168), k)
    crease  = shade((162, 154, 130), k)

    d.rectangle([1, 1, ICON_W - 2, ICON_H - 2], fill=body, outline=outline, width=2)
    # top flap: corners down to the centre point
    cx, cy = ICON_W // 2, ICON_H // 2 + 2
    d.line([2, 2, cx, cy], fill=outline, width=2)
    d.line([ICON_W - 3, 2, cx, cy], fill=outline, width=2)
    # lower creases: bottom corners toward the flap tip
    d.line([2, ICON_H - 3, cx - 6, cy - 2], fill=crease, width=1)
    d.line([ICON_W - 3, ICON_H - 3, cx + 6, cy - 2], fill=crease, width=1)
    return im


def main():
    atlas = Image.new("RGBA", (TEX_W, TEX_H), (0, 0, 0, 0))
    atlas.alpha_composite(envelope(1.0), (0, 0))
    atlas.alpha_composite(envelope(1.3), (0, ICON_H))

    os.makedirs(os.path.dirname(OUT_DDS), exist_ok=True)
    atlas.save(OUT_DDS, pixel_format="DXT5")

    prev = Image.new("RGBA", (TEX_W * 4, TEX_H * 4), (60, 60, 60, 255))
    prev.alpha_composite(atlas.resize((TEX_W * 4, TEX_H * 4), Image.NEAREST))
    prev.save(OUT_PREV)
    print(f"atlas   : {OUT_DDS}")
    print(f"preview : {OUT_PREV}")


if __name__ == "__main__":
    main()
