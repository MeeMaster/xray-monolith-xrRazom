# MAS — Modular Attachment System

Third-party mod: interchangeable optics on `modular_attachments` weapons, the
engine feature behind [issue #53](https://github.com/Riabkov/xray-monolith-xrRazom/issues/53).
Test environment only — `Bundle = 'None'` in `lib\xrr-common.ps1`, so no release
zip carries it.

- **Author:** MsPizza727
- **Source:** https://www.moddb.com/mods/stalker-anomaly/addons/modular-attachment-system
- **Original package:** `modular-attachment-system.14.zip` (FOMOD-style numbered folders)

## ⚠️ Payload is not tracked in git

The mod's files are **gitignored**: another author's redistributable content.
To rebuild the working tree, extract these folders' `gamedata` on top of each
other into `3rd party mods/MAS/gamedata/`:

1. `1. Main` — scripts, base configs, placeholder scope mesh
2. `3. Vanilla scopes (optional)` — the vanilla optics as MAS items + meshes
3. `4. Vanilla extra scopes (optional)` — the extra optics (the picatinny group
   only has more than one real entry with this pack, which is what makes a
   scope re-roll visible)

`2. Vanilla weapons (optional)` (HUD meshes and animations for the vanilla
rifles) and `5. Dev Kit (optional)` are not staged. `tools\fetch_mods.ps1 -From <folder>`
does this from the downloaded zip.

## Deployment

```powershell
.\build.ps1 -Mod mas                # both Default installs
.\build.ps1 -SkipBuild -Mod mas     # scripts/assets only
```

Packed into `db/mods/20_mas_gamedata.db0`. The deploy copies staged archives
and never prunes `db\mods`, so once deployed MAS stays in an install until the
db0 is deleted by hand — a later build without `-Mod mas` leaves it there,
stale. MAS ships `mod_system_mas_*.ltx`, which reaches the merged `pSettings`
the co-op config fingerprint hashes, so host and peer must both carry it or
neither.

MAS's `item_weapon.script` is an older base than the modded-exes copy (it
predates the demonized ammo-aggregation rewrite) and overrides it from the
higher-numbered db0. That is what a MAS user runs, so it is packed as shipped.
