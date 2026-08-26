---
description: Extract the game-session lifecycle (load → new game → intro → level transition → disconnect) from the Anomaly log with line numbers
---

Run against the **host** install's `appdata/logs/xray_<windows user>.log` (use
the `.bkp` sibling when the user mentions "previous run"). The host root is the
`Root` of the `host` row in `$XrrDeployTargets` — check `build.local.ps1` in the
repo root before trusting the default below:

```bash
LOG="D:/Games/Anomaly xrRazom Host/appdata/logs/xray_riabkov.log"
grep -nE '\[xrRazom\]|\[Modded Exes\]|DRX SL|Default community setup|Creating new game|New game is successfully created|Loading spawn registry|\[LSS\] Spawning object|intro_start|intro_delete|Register UI|Unregister UI|^- Disconnect|^- Destroying level|ChangeLevel|OCS \||Time continual is:|phase cmem' "$LOG" | head -100
```

Narrow further on user request — common sub-greps:

- **Script load order** (useful for callback-override bugs like `actor_on_first_update`):
  ```bash
  grep -nE '^\* loading script (bind_stalker_ext|callbacks_gameobject|true_first_person_death|axr_main|_g)\.script' "$LOG"
  ```
- **First-update dispatch check** (did `[xrRazom] actor_on_first_update` print after `intro_delete ::update_game_intro`? If not, the dispatcher is clobbered):
  ```bash
  grep -nE 'intro_(start|delete)|\[xrRazom\] actor_on_first_update|ChangeLevel' "$LOG"
  ```
- **Auto-host / solo decision** (look at `[xrRazom] on_game_start | hosted=… connected=… host=…`):
  ```bash
  grep -nE '\[xrRazom\] (on_game_start|actor_on_first_update|net global init)' "$LOG"
  ```

Then report, with explicit line numbers:
1. **Session bracket**: first `Creating new game` or `* Loading spawn registry`, final `- Disconnect` or `- Destroying level`.
2. **Solo vs co-op**: the `[xrRazom] on_game_start | hosted=… connected=… host=…` line.
3. **Timeline**: one line per major transition (new game → spawn → intro → ChangeLevel → UI register → disconnect) with `line N:` prefix.
4. **Red flags**: missing `[xrRazom] actor_on_first_update`, missing `ChangeLevel`, stuck on `fake_start` after intro — call them out explicitly with the line number where the expected event would have appeared.

Keep it tight (≤25 bullets). The goal is a jump-index, not a full transcript — the user sees line numbers and clicks through.
