# MCM — Anomaly Mod Configuration Menu

Third-party mod: the shared settings menu other addons register their options in.

- **Version:** 1.6.0 (`gamedata/VERSIONS/AMCM.ltx`, which upstream has not bumped
  since; the pinned commit is the merge of its `1.7.2` branch)
- **Source:** https://github.com/RAX-Anomaly/Anomaly-Mod-Configuration-Menu
- **Commit:** `0e0484ba9636336abee8e89a79c2daece5249689` (`main`, 2025-08-31; the
  repository has no tags or releases)

## Payload is not tracked in git

The mod's files are another author's work and are gitignored. To build with it,
run `tools\fetch_mods.ps1`: it downloads the commit above and copies its
`gamedata/` to `3rd party mods/MCM/gamedata/`. This README is the only tracked
file here.

## Deployment

Optional: `.\build.ps1 -MCM` merges it into the deployed gamedata, and the Full
release bundle offers it as an installer option. MCM ships its own
`ui_main_menu.script`, which is the copy xrRazom's main-menu patch then runs
against (see the `-MCM` note in `build.ps1`).
