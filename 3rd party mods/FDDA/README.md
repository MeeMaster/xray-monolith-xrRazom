# FDDA — Food, Drug and Drinks Animations

Third-party **cosmetic** mod: adds first-person animations to consumables
(food, drinks, medicine, cigarettes). Purely client-side / visual.

- **Author:** Feel_Fried (FDDA, v0.9b)
- **Source:** https://www.moddb.com/mods/stalker-anomaly/addons/food-drug-and-drinks-animations-reuploaded/
- **Original package:** `Food_drug_and_drinks_animations_v0.9b.7z` (FOMOD installer)

## ⚠️ Payload is not tracked in git

The mod's files (`gamedata/`, `addons/`, `fomod/` — ~545 MB of textures/meshes)
are **gitignored**: it's another author's redistributable content. To build with
it, download the package above and extract the FOMOD **Main** plugin's `gamedata`
to `3rd party mods/FDDA/gamedata/`. Optional FOMOD addon "Asnens cig animation"
goes to `addons/` (not deployed). This README is the only tracked file here.
`tools\fetch_mods.ps1 -From <folder>` extracts the Main `gamedata` from the
downloaded package.

## Deployment

Optional. Not deployed by a default build. Enable with the `-FDDA` switch:

```powershell
.\build.ps1 -FDDA            # build + deploy installs incl. FDDA
.\build.ps1 -SkipBuild -FDDA # scripts/assets only, incl. FDDA
.\build.ps1 -Zip -FDDA       # also fold FDDA into the release zip
```

The mod is **packed** into `db/mods/10_fdda_gamedata.db0` (via xrCompress +
`compressor/build_mod.ltx`) rather than copied loose — one file instead of ~630.
The `10_` prefix sorts after `00_modded_exes`, and `db/mods` archives override
base game data (LocatorAPI: last-registered wins), so the effect matches a loose
deploy. Skipped under `-SkipGamedata` (the existing db is left in place).
