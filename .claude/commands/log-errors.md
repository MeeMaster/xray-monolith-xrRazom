---
description: Extract every error/warning block from the Anomaly log with line numbers and full stack traces
---

Run the following in one Bash call against the **host** install's
`appdata/logs/xray_<windows user>.log` (use the `.bkp` sibling when the user
mentions "previous run"). The host root is the `Root` of the `host` row in
`$XrrDeployTargets` — check `build.local.ps1` in the repo root before trusting
the default below:

```bash
LOG="D:/Games/Anomaly xrRazom Host/appdata/logs/xray_riabkov.log"
grep -nE '^\! \[LUA\]|^\! \[SCRIPT ERROR\]|^\! \[ERROR\]|^!FATAL|^FATAL ERROR|BusyHandsDebug|SCRIPT RUNTIME ERROR|^!WARNING|^!ERROR|Failed to load script|attempt to (call|index|concatenate|perform)' "$LOG"
```

If the grep returns results, for the first `! [LUA] SCRIPT RUNTIME ERROR` or `[BusyHandsDebug]` block, also pull the surrounding stack with:

```bash
grep -nE -A 12 'SCRIPT RUNTIME ERROR|BusyHandsDebug' "$LOG" | head -40
```

Then report, in order:
1. **Count** of distinct error blocks.
2. For each block: line number, error class, single-line error message, top two Lua stack frames (`script.name:line : symbol`). Group repeated identical errors ("× N").
3. **Likely fix** as one sentence per distinct error — point at a `xrr_*.script` file + line if the stack touches one, otherwise name the vanilla script that's raising.
4. If `grep` returned nothing, state "clean run — no errors".

Always quote line numbers so the user can jump there; for stack frames use the `script.name:line` form so IDE links work.
