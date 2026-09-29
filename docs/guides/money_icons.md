# Money item icons (hryvnia) + how to replace them

How xrRazom shows lootable money as Ukrainian hryvnia banknotes/coins, and how
to regenerate the icons when you have new source images (e.g. worn-out notes).

## What's involved

| File | Role |
| --- | --- |
| `xrRazom/tools/gen_money_icons.py` | **single source of truth** — builds the atlas DDS **and** the DLTX from the source images |
| `xrRazom/gamedata/textures/ui/xrr_money_uah.dds` | the icon atlas (512×128 DXT5) — generated |
| `xrRazom/gamedata/configs/mod_system_xrr_money_icons.ltx` | DLTX override mapping money items → atlas cells — generated |
| `st_xrr_currency` (text/*/ui_xrrazom.xml) | the unit suffix ("UAH"), applied by `xrr_patch_currency` — separate from icons |

Both the `.dds` and the `.ltx` are produced by the script, so the texture layout
and the item→cell mapping can never drift apart. Don't hand-edit the `.ltx`;
change the script's `ATLAS`/`SECTIONS` and re-run.

## How it works (engine mechanism)

Two non-obvious engine facts make this config-only (no C++ change). Both are in
the memory note `engine_dltx_override_and_item_icons`.

1. **Per-item custom icon = `icons_texture`.** An item section can set
   `icons_texture = ui\xrr_money_uah`; the engine
   ([UICellCustomItems.cpp](../../src/xrGame/ui/UICellCustomItems.cpp) — `CUIInventoryCellItem`)
   loads that texture instead of the shared `ui\ui_icon_equipment` atlas. The
   item's `inv_grid_x/y/width/height` then index into the custom texture at
   **50 px per grid cell** (`INV_GRID_WIDTHF`). Documented in `defines.ltx`.
   (The `icon_name` field is a red herring — parsed but not used for cell icons.)

2. **DLTX `![section]` overrides only fire for ROOT config files.**
   [Xr_ini.cpp](../../src/xrCore/Xr_ini.cpp) scans for `mod_<basename>_*.ltx` only
   when loading a **root** file (`bIsRootFile`). `items_money.ltx` is `#include`d
   into `system.ltx`, so a `mod_items_money_*.ltx` is **silently ignored** (no
   warning). That's why the override is named **`mod_system_*.ltx`**: `system.ltx`
   is the root, `mod_system_*` loads after all its includes, so the `money_*`
   sections exist and the override lands. **Never rename it to `mod_items_money_*`
   — it will do nothing.**

## Atlas layout

6×2 grid of 50 px cells (+ coins) in the top-left of the 512×128 texture:

```
        col 0     col 1     col 2       col 3        col 4         col 5        col 6
row 0   money_10  money_50  money_100   money_500    money_1000    money_5000   coins (roubles)
row 1   10+50     50+100    100+500     500+1000     1000+5000     5000+5000
        (single notes)                                             (range piles)
```

The script's `SECTIONS` maps each money section to a cell: singles → row 0,
`roubles` (small change) → the coins cell, the range stacks
(`money_10_50`, `money_100_200`, …) → row 1 grouped by range. `cash` (the $500
wallet) is left vanilla.

## Source images

Put images in a folder, named by denomination (coins optional):

```
10.jpg  50.jpg  100.jpg  500.jpg  1000.jpg  5000.jpg      banknotes (~2:1)
coins.png                                                 coin pile (square, alpha)
```

- Any resolution; the script autocrops borders and scales. RGB or RGBA fine.
- Default source folder is `C:/Users/riabk/Desktop/prison/Updated money`
  (override with a CLI arg). Source images are **not** committed.
- If `coins.*` is absent, the script leaves `roubles` vanilla (coins skipped).

## Regenerate

```powershell
pip install Pillow                                      # once
python xrRazom\tools\gen_money_icons.py                 # default source folder
# or point at a different folder:
python xrRazom\tools\gen_money_icons.py "C:\path\to\notes"
```

Writes `xrr_money_uah.dds`, rewrites `mod_system_xrr_money_icons.ltx`, and a 4×
preview `xrRazom/tools/_money_preview.png` (gitignored — NEAREST-scaled, so blocky;
in-game it's smoothly upscaled). Then deploy + test:

```powershell
.\build.ps1 -SkipBuild
```

Loot money / open a stash — banknotes and the coin (small-change) item should be
hryvnia.

## Pile generation & tuning

Range "pile" cells are composited, not separate art:
`pile = front note (straight) + the next-nominal note rotated 18° behind`.
Top-of-script tunables: `ANGLE` (tilt), `PILES`/`ATLAS` (which notes), `NOTE_W`,
`COIN_SZ`. Cells are **50 px** in the engine (same as vanilla money), so per-cell
detail is inherently low — colour + the denomination number carry it.

## Notes / gotchas

- Pillow saves valid DXT5 DDS; atlas is 512×128 (pow-2, multiple of 4 for DXT). No mips — fine for UI.
- Only the listed money items are overridden; everything else uses the shared atlas.
- A stale `configs/items/items/mod_items_money_xrr_icons.ltx` may linger in old installs from the first (broken) attempt — harmless, DLTX never reads it.
