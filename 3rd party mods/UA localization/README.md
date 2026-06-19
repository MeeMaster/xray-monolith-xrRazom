# UA localization — Ukrainian translation (Ukrainizator)

Third-party Ukrainian localization for STALKER Anomaly. Adds a `ukr` language
(translation `.xml` under `configs/text/ukr/`), localized textures, and optional
Ukrainian voice-overs.

- **Text/textures:** Ukrainizator Anomaly (v16-02-25) — by Sosombo / UnDenya
- **Voices:** "Additional Ukrainian Voices" — Core audio (under `gamedata/sounds/`)
  plus Megaphones + Ukrainian Monolith. The `gamedata/configs/gameplay/character_desc_general_*.xml`
  are a **custom 100%** variant: starting from the 50% pack, every `<snd_config>`
  whose voice has a `_ukr` recording in Core is switched to that `_ukr` folder
  (bandit_1/2/3, csky_1/3, freedom_1/3, military_1/3, stalker_1/2/3). Voices with
  no UA recording (stalker_4, ecolog_3, killer_3) stay vanilla, so e.g. ecologs
  remain English/Russian. To re-derive: take the 50% configs and replace each
  `\<base>\` with `\<base>_ukr\` for those 12 bases.
- **Activation:** `gamedata/configs/localization.ltx` sets `language = ukr`.

## ⚠️ Payload is not tracked in git

The Ukrainizator translations/textures and the voice-over packs (~210 MB) are
**gitignored** — they're other authors' redistributable content. Re-fetch them
from their ModDB pages and extract into `gamedata/` to build with `-UA`.

**Tracked here:** this README and our patched `gamedata/scripts/ui_options.script`
(everything else under `gamedata/` is ignored).

## `ui_options.script` patch (why it's tracked)

`gamedata/scripts/ui_options.script` is **the ship's own** options script with a
one-line change: `ukr` added to the in-game Language dropdown (line ~657,
`content= {{"eng"} , {"ukr"} , {"rus"}}`). Without it, `ukr` is not a valid
selectable language, so the options system rewrites `localization.ltx` back to
`eng` on launch — the language silently never sticks and isn't listed.

It overrides the base game's `ui_options.script` (it ships inside this mod's
packed `db/mods` archive, which loads after the base db), so it must track the
ship's baseline: if the ship's `ui_options.script` changes, re-derive this copy
from `xrRazom/extracted/vanilla_scripts/ui_options.script` and re-apply the
single `content=` edit. Only packed with `-UA`.

## Deployment

Optional. Not deployed by a default build. Enable with the `-UA` switch:

```powershell
.\build.ps1 -UA              # build + deploy installs incl. UA localization
.\build.ps1 -SkipBuild -UA   # text/assets only, incl. UA
.\build.ps1 -Zip -UA         # also fold UA into the release zip
```

The mod is **packed** into `db/mods/11_ua_localization_gamedata.db0` (via
xrCompress + `compressor/build_mod.ltx`) rather than copied loose — one file
instead of ~6000. The `11_` prefix sorts after `00_modded_exes`, and `db/mods`
archives override base game data (LocatorAPI: last-registered wins), so the
packed `localization.ltx` sets the language to `ukr` and the packed
`ui_options.script` makes it selectable. Skipped under `-SkipGamedata`.
