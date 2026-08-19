# fix_scripts

One-shot save repairs. **Nothing here ships.** `build.ps1` mirrors
`xrRazom\gamedata\scripts` only, so a script in this folder reaches an install
only if you copy it there yourself.

Usage, per script:

1. Copy the `.script` into `<install>\gamedata\scripts\`.
2. Load the affected save once and read the log — each script reports what it
   changed.
3. Save the game, then remove the script: delete it, or run
   `.\build.ps1 -SkipBuild`, whose prune pass drops anything not in
   `xrRazom\gamedata\scripts`.

Leaving one installed is not harmful — they are idempotent and log a zero pass —
but they cost a full alife scan on every load, and a repair that runs forever
hides the defect it was written for.

| script | repairs |
| --- | --- |
| `xrr_fix_anim_props.script` | Releases world-parented use-animation props (`anim_item` sections, e.g. FDDA's `items_anm_dummy`). Those sections have no `cform`, so an AI that sees one crashes the process in `Feel::Vision::o_new`. Needed only for saves written before the possession/sidecar rule that stopped persisting them. |
