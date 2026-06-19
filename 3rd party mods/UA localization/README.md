# UA localization — Ukrainian translation (Ukrainizator)

Third-party Ukrainian localization for STALKER Anomaly. Adds a `ukr` language
(translation `.xml` under `configs/text/ukr/`), localized textures, and optional
Ukrainian voice-overs.

- **Text/textures:** Ukrainizator Anomaly (v16-02-25) — by Sosombo / UnDenya
- **Voices:** "Additional Ukrainian Voices" (FOMOD: Core + Megaphones + Ukrainian
  Monolith + 33/50% packs) — placed under `gamedata/sounds/` and
  `gamedata/configs/gameplay/`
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

It is a loose override of the packed `ui_options.script`, so it must track the
ship's baseline: if the ship's `ui_options.script` changes, re-derive this copy
from `xrRazom/extracted/vanilla_scripts/ui_options.script` and re-apply the
single `content=` edit. Only deployed with `-UA`.

## Deployment

Optional. Not deployed by a default build. Enable with the `-UA` switch:

```powershell
.\build.ps1 -UA              # build + deploy installs incl. UA localization
.\build.ps1 -SkipBuild -UA   # text/assets only, incl. UA
.\build.ps1 -Zip -UA         # also fold UA into the release zip
```

Files deploy **loose** into each install's `gamedata/` (same as MCM / FDDA), so
the loose `localization.ltx` switches the game language to `ukr` and the loose
`ui_options.script` makes `ukr` selectable. Omit `-UA` and the loose
`ui_options.script` is pruned (reverting to the packed eng/rus dropdown).
