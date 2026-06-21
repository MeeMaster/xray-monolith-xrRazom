# Money item icons (hryvnia) + how to replace them

How xrRazom shows lootable money as Ukrainian hryvnia banknotes, and how to
regenerate the icons when you have new source images (e.g. worn-out notes).

## What's involved

| File | Role |
| --- | --- |
| `xrRazom/gamedata/textures/ui/xrr_money_uah.dds` | the icon atlas (512×128 DXT5) — the **generated** asset |
| `xrRazom/gamedata/configs/mod_system_xrr_money_icons.ltx` | DLTX override pointing money items at the atlas — **static** |
| `xrRazom/tools/gen_money_icons.py` | builds the atlas from 6 source banknote PNGs/JPGs |
| `st_xrr_currency` (text/*/ui_xrrazom.xml) | the unit suffix ("UAH"), applied by `xrr_patch_currency` — separate from icons |

## How it works (engine mechanism)

Two non-obvious engine facts make this config-only (no C++ change). Both are in
the memory note `engine_dltx_override_and_item_icons`.

1. **Per-item custom icon = `icons_texture`.** An item section can set
   `icons_texture = ui\xrr_money_uah`; the engine
   ([UICellCustomItems.cpp](../src/xrGame/ui/UICellCustomItems.cpp) — `CUIInventoryCellItem`)
   loads that texture instead of the shared `ui\ui_icon_equipment` atlas. The
   item's `inv_grid_x/y/width/height` then index into the custom texture at
   **50 px per grid cell** (`INV_GRID_WIDTHF`). Documented in `defines.ltx`.
   (The `icon_name` field is a red herring — parsed but not used for cell icons.)

2. **DLTX `![section]` overrides only fire for ROOT config files.**
   [Xr_ini.cpp](../src/xrCore/Xr_ini.cpp) scans for `mod_<basename>_*.ltx` only
   when loading a **root** file (`bIsRootFile`). `items_money.ltx` is `#include`d
   into `system.ltx`, so a `mod_items_money_*.ltx` is **silently ignored** (no
   warning). That's why the override must live in **`mod_system_*.ltx`**:
   `system.ltx` is the root, `mod_system_*` loads after all its includes, so the
   `money_*` sections exist and the override lands. **Do not rename it back to
   `mod_items_money_*` — it will do nothing.**

## Atlas layout (must match the DLTX)

6×2 grid of 50 px cells in the top-left of the 512×128 texture:

```
        col 0     col 1     col 2       col 3        col 4         col 5
row 0   money_10  money_50  money_100   money_500    money_1000    money_5000     (single notes)
row 1   10+50     50+100    100+500     500+1000     1000+5000     5000+5000      (range piles)
```

`mod_system_xrr_money_icons.ltx` maps each money section to a cell:
- singles → row 0
- range stacks (`money_10_50`, `money_100_200`, …) → row 1, grouped by range
  (e.g. `money_100_200/200_300/300_400/400_500` all share the `100+500` pile cell)
- `roubles` (coins) and `cash` (the $500 wallet) are **left vanilla**.

If you change `SINGLES`/`PILES` in the script, update the `inv_grid_x/y` in the
.ltx to match.

## Source images

Put **6** banknote images in a folder, named by denomination:

```
10.png   50.png   100.png   500.png   1000.png   5000.png    (jpg also fine)
```

- Any resolution; the script autocrops borders and scales. Roughly **2:1**
  (a banknote) works best. RGBA or RGB both fine.
- Default source folder is `C:/Users/riabk/Downloads/UAH` (override with a CLI arg).
- Source images are **not** committed (the scans are large) — keep them yourself.

## Regenerate the atlas

```powershell
pip install Pillow                                  # once
python xrRazom\tools\gen_money_icons.py             # uses the default source folder
# or point at a different folder:
python xrRazom\tools\gen_money_icons.py "C:\path\to\new\notes"
```

This writes `xrRazom/gamedata/textures/ui/xrr_money_uah.dds` and a 4× preview
`xrRazom/tools/_money_preview.png` (gitignored — open it to eyeball the result;
note it's NEAREST-scaled so it looks blocky, in-game it's smoothly upscaled).

Then deploy and test:

```powershell
.\build.ps1 -SkipBuild
```

Loot money off an NPC / open a stash — the icons should be hryvnia.

## Pile generation

The range "pile" cells are composited, not separate art:
`pile = front note (straight) + the next-nominal note rotated 18° behind it`.
Tweak `ANGLE` (tilt) and the `PILES` pairs in the script. Inventory cells are
**50 px** in the engine, so per-cell detail is inherently low (same as vanilla
money) — colour + the denomination number carry it.

## Notes / gotchas

- Pillow saves valid DXT5 DDS (FourCC `DXT5`); the atlas is 512×128 (power-of-two,
  multiple of 4 for DXT blocks). No mips — fine for UI.
- The atlas overrides only the money items it lists; everything else uses the
  shared equipment atlas as before.
- A stale `configs/items/items/mod_items_money_xrr_icons.ltx` may still sit in old
  installs from the first (broken) attempt — harmless, DLTX never reads it.
