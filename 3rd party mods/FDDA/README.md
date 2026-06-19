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

## Deployment

Optional. Not deployed by a default build. Enable with the `-FDDA` switch:

```powershell
.\build.ps1 -FDDA            # build + deploy installs incl. FDDA
.\build.ps1 -SkipBuild -FDDA # scripts/assets only, incl. FDDA
.\build.ps1 -Zip -FDDA       # also fold FDDA into the release zip
```

Files deploy **loose** into each install's `gamedata/` (same as MCM), so loose
FDDA assets override the packed engine DB. Without `-FDDA`, the build prunes
FDDA's loose `.script` files from the installs.
