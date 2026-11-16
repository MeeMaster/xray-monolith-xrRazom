---
name: log-health
description: Deep health pass over a long Anomaly / xrRazom log — normal play across several levels, transitions and save loads. Splits the log into per-level world segments, compares frame time, stutters, memory, RPC traffic and error signatures segment against segment, and reports what is abnormal, with line refs. Use for "how healthy was this session", "anything weird in this long run", "check the overnight log". Not for one crash (log-errors) or a host/peer divergence (peer-session-triager).
---

# log-health

A long session holds many sub-sessions in one file, and a total count of errors is meaningless
until it's split by level. Each level has its own load noise, NPC set and mod
scripts. This skill cuts the log into segments, and then **the session is its own baseline**:
a segment is abnormal when it differs from the other segments, not when it crosses a fixed
number.

## 1. Pick and attribute the log

- Resolve install roots from `build.local.ps1` (CLAUDE.md "Logs"), never from memory. Take the
  log the user names, else the freshest `.log` by mtime. A copy named `xray_<user> - Copy (N).log`
  is an archived run, and is often the one wanted.
- **Attribute by content, not by path.** The analyser prints `root=` (taken from the
  `system.ltx` / `Loading HOM` paths) and `cwd=` (the `[xrRazom] steam init context` line,
  which `xrr_transport.cpp` writes **only when `SteamAPI_Init` fails**, so a healthy run has
  none). Copies can also exist in more than one install's `logs\`. If `root=` doesn't match the install you meant, stop and say so.
- Two logs from the same run (host + peer): run the analyser on each one. A divergence between
  them is a job for `peer-session-triager`, not this skill.

## 2. Run the analyser

Read-only, single pass. 460k lines take about 10 s. Write the digest to the scratchpad and Read
the digest, not the log. Use the absolute script path, because the shell's cwd drifts:

```powershell
& '.\.claude\skills\log-health\log_health.ps1' -Path '<log>' | Out-File -Encoding utf8 '<scratchpad>\health.txt'
```

(On another checkout, use that checkout's root.)

`-Top N` (default 30) sets how many rows each ranked table shows.

What the digest contains:

| Section | Meaning |
| --- | --- |
| header | role (`host` = `[xrRazom][Server]` lines, `peer` = `JOIN_PRE_COMPLETE received`, else `solo`), build, termination (`FATAL` / clean `InternalCloseLog` / no close marker = hard exit, tail unflushed), any crash save |
| Segments | `boot` → (`world <level>` = `Loading HOM` … `- Disconnect`, then `load`)×N. `live@` = time from HOM to the first `[xrr-frame]`, `set_game_loaded(true)` or `JOIN_PRE_COMPLETE received`. `reasons` = saves, save loads, peer `LOAD_LEVEL` modes, each with its line |
| Per-segment health | `[xrr-frame]` aggregates (median of window medians, worst p99 / 1%low / max dt with the line), worst `max` of each `xrr:` section (`disp`, `poll`, `bcast`, `psync`, …), `[xrr-stutter]` count and worst stutter (load stalls excluded), `[RPC-stats]` inbound volume, `Full Memory Stats`, Lua `collectgarbage after=`, error counts split into load phase and live |
| Lifecycle events | host: HELLO → Player connected → Client ready → EmitJoinSync → Spawned / Released proxy → Player disconnected; peer: JOIN_PRE_COMPLETE, OnLoadLevel rejoin |
| Memory trend | the first memory sample of each world segment, one row per level |
| Error signatures | `! ` lines, `LUA error`, `stack traceback:` (signed by the line above it), with digits normalised. `ONLY-IN` = seen in one level only; `SPIKE xK sN` = live rate in segment N is K× the median rate of the segments where it occurs |
| Load-phase-only | signatures never seen live: the missing-texture / ogg-comment noise that every level load repeats |
| `[xrRazom]` templates | the same ranking over every `[xrRazom]` line, minus RPC-out / RPC-stats |
| FATAL block | the `[error]` fields and the `LUA error:` line after `FATAL ERROR` |

Every metric family is optional. Older builds have no `[xrr-frame]`, and `[RPC-stats]` was missing
from the one GAMMA host run checked. Report which families were present, and never read a missing one as zero.

## 3. Judge it

Work through these in order. Every claim needs a line ref.

1. **Structure.** Does the segment chain match what the user played? Look for a world with no
   `live@` (the level never went live: a stuck load or a crash during load), a load segment far
   longer than its siblings, a run of `same-level reload` / `detached rejoin` on a peer, or
   HELLO → Player disconnected churn inside one host segment. Each of these is a sub-session that
   was not normal play.
2. **Termination.** A FATAL block names the stack. Quote its `Arguments` and `LUA error:` lines,
   then hand the full block to `log-errors` if it needs more. A missing close marker plus a crash
   save means a hard crash. A missing close marker on its own may just be Alt-F4: ask the user.
3. **Performance per level.** Compare `med`, `p99max`, `1%low-min` and `stutters` per minute across
   world segments. Underground levels and labs normally run faster, so compare like with like. An
   `xrr:` section max of tens to hundreds of ms usually lands at a join (`EmitJoinSync` line
   nearby). That is a known cost: report it as a join hitch, not as a steady-state problem,
   unless it also shows up away from joins.
4. **Memory.** In the trend table, `tex` drops after a load, which is normal. `commit` / `heap`
   climbing monotonically across levels and never coming back down is a leak suspect. Give the
   per-level slope and say which level jumped. The `collectgarbage` unit label is unreliable, so
   use it only as a trend.
5. **Errors.** Start with `ONLY-IN` and `SPIKE`, then the largest live counts. For each candidate,
   Read about 20 lines around its `first@` line and classify it:
   - **instrumentation**: a traceback whose header is a debug trace (`[CANTED AIM TRACE]`-style
     tags, `zzzz_*_trace.script`). It is volume, not an error. Say which mod emits it.
   - **vanilla / mod noise**: present in solo play too, like missing sounds or MCM bad paths.
     Name it once and move on.
   - **xrRazom-involved**: an `xrr_*` frame in the stack, or an `[xrRazom]` line just before it.
     These are findings.
   - **mod-specific**: name the mod and the mechanism, then follow [CONTRIBUTING.md, Mod compatibility](../../../CONTRIBUTING.md#mod-compatibility). Don't patch from inside this skill.
6. **`[xrRazom]` templates.** A spike in a sync domain (`[possess]`, `[PDA]`, `[sestore]`,
   `[rows]`, …) inside one segment points to a loop or retry storm. Read the burst and check
   whether it lines up with something the user did (a big container, a quest stage, a join).
   Debug tags (`[rel-dbg]`, `[peer-anim]`) are naturally bursty.

**Subagents are allowed** when the drill-down is wide. Run the analyser and do the step 3.1–3.4
judging yourself. Then fan out only the candidate findings: one agent per finding, or per
segment when one segment holds several. Brief each agent with the log path, the signature, the
`first@` line, the segment's line range, and the classification question. Return the class, the
evidence lines and the mechanism, never log dumps. Use `model: sonnet` for reading and grouping
bursts, and `model: opus` when a finding needs a root cause traced into scripts or C++. For host
+ peer logs from the same run, a `peer-session-triager` agent can work through the divergences
while you judge each side's health. Spot-check every agent's line refs against the log before
they go into the report.

Don't infer gameplay from the logs. When something looks wrong but could be intended (a
quickload loop, standing in one spot), ask the user what happened in that segment.

## 4. Report

```
## Log health: <file> (<role>, <root>, build …)
Termination: … | Duration: … | Levels: escape → … (N world segments, M save loads)
Metrics present: frame / stutter / rpc / memory / gc

### Segments
<table: seg, level, duration, live@, reasons; mark the abnormal rows>

### Findings (most severe first)
1. <what> — segment sN (<level>), line refs, classification, evidence in one or two lines
...

### Trends
- frame: … | memory: commit +X GB over N levels (largest step sK) | joins: worst xrr disp … at line …

### Noise (named, not investigated)
- …

### Verdict
healthy / degraded / broken, one sentence why, plus the open questions for the user
```

Keep the prose under about 500 words. The tables can run longer. Quote only the log lines a
finding rests on, and never invent a line number. Every ref must come from the digest or a Read.
