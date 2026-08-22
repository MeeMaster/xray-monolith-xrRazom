# Perf batch 2026-07-04 — testing plan (friend session)

Companion: [`batch_2026-07-04_state.md`](batch_2026-07-04_state.md).
Setup: Stan hosts (this build), friend joins as a REAL remote peer — no
Sandboxie, so frame-time feel is clean data. Build: `.\build.ps1` (deploys to
both installs; friend needs the same build — config fingerprint hard-rejects
a mismatch at HELLO).

Everything defaults OFF/identical: with `xrr_crow_cap 0` + `xrr_crow_occl 0`
the batch is refactor + throttles only. So the session is two things in
sequence: a regression soak (Phase 1) and cvar A/Bs (Phases 2–3).

## Phase 0 — pre-session sanity (solo, 5 min, before the friend shows up)

1. Plain single-player, hosting OFF in MCM: play 2–3 min. Expect **no**
   `[xrr-stats]` line in the log at all. Any xrRazom behaviour here = bug.
2. MCM auto-host ON, still solo (peerless host): `[xrr-stats]` line appears
   every 10 s. Expect `crow=0` (well, `crow=<dummy count>=0`), `eq_polls=0`
   (peerless gate), `phys_scan=~N/0` ticking, `corpse_scan` visited counts,
   `disp=0/0`. No frame-time change vs. yesterday.

## Phase 1 — regression soak (defaults, ~30–40 min of normal play)

Both cvars 0. Play a normal co-op stretch including a Bar-style fight. The
touched systems and what "pass" looks like:

| System (change) | Check | Who checks |
|---|---|---|
| NPC motion/anim (4A/4C, crow refactor) | NPCs near the PEER move/animate as smoothly as before; no frozen or stuttering stalkers/mutants at any range | friend |
| NPC torches (4B) | at dusk/night NPCs light head-torches on friend's screen within a few seconds | friend |
| Weapon-change + planner edges (4A restructure) | NPC weapon swaps and stance changes still mirror; no repeated/missing draw animations | friend |
| Monster control edges (4A) | dog/bloodsucker jumps, controller psy-hit, snork threaten replicate once, not repeatedly | friend |
| Equipment mirror (5 throttle) | Stan swaps weapons/outfit/helmet/addons/fire-mode/GL/torch rapidly → friend sees each within ~¼ s; end state always correct after fast A→B→A | both (swap roles too) |
| Quickslots (5) | friend's quickslot changes persist across a reconnect | friend |
| Physics props (3B, 4D) | kicked barrels/cans replicate within ~1 s of being disturbed, settle, stay pickable; explosion scatters a pile → everything re-syncs | both |
| Loose loot (3B) | dropped items rest at same spot on both screens | both |
| Corpses (3 soak) | kills stream ragdolls, poses match, far corpses re-sync on approach | both |
| PLAYER_DIED edge (5 gating) | Stan dies while friend connected → friend sees ragdoll; (optional) friend disconnects, Stan dies, friend rejoins → death state correct | both |
| Session flow | join, level transition, save/load, rejoin all behave | both |

Log watch during Phase 1 (host log, live or after):
- `[xrr-stats]` every 10 s. Healthy shapes: `crow` tracks how many NPCs are
  around the friend (0 when friend is in an empty area — that's decision 5 +
  wedge working); `sched` similar order; `scan_us` low hundreds µs at worst;
  `disp=N/0` (deferrals ≈ 0); `phys_scan≈o_count/pass, mostly /0 added`.
- `[xrr-corpse-scan] MISSED` — **every line is data** (death-hook gap).
  Expect zero. Don't fix live; collect.
- Any new `[xrRazom]` warnings/errors vs. a previous session's log.

Red flags → set both cvars 0 (they already are), note timestamp + what was
on screen, keep playing; triage from logs after.

## Phase 2 — cap A/B (`xrr_crow_cap`, ~15 min, Bar or other NPC-dense spot)

1. Friend stands INSIDE the crowd area, Stan far away (split case — this is
   the case the cap exists for). Note `crow=` and host FPS feel for ~2 min.
2. Host console: `xrr_crow_cap 12`. Note `crow=` drop and host FPS feel.
   Friend reports: NPCs at 50–100 m in their view — any visible stutter?
   (Nearest 12 + everything <25 m stay full-rate; the TX stream is untouched,
   so distant NPCs still update, just integrate at schedule rate.)
3. Friend scopes distant NPCs (200 m+, x8/x10 and binoculars): must be
   exactly as smooth as with cap off — scoped sightline is cap-exempt.
4. Melee-range mutant fight with cap on: no degradation (<25 m core exempt).
5. A/B/A: back to `xrr_crow_cap 0`, confirm return to baseline; then 12
   again. If 12 feels safe and helps, try 8.
6. Both-players-together (overlap case) with cap on: `crow=` should barely
   differ from cap off — the cap shouldn't bind when bubbles overlap.

## Phase 3 — occlusion A/B (`xrr_crow_occl`, ~15 min, indoors — Bar/Rostok)

1. Baseline indoors, occl off: note `crow=` with NPCs behind walls around.
2. `xrr_crow_occl 1`: `crow=N(-M occl)` — M > 0 indoors is the win; nothing
   should visibly change for the friend (suppressed NPCs were behind walls).
   `occl_rays` should sit ≤ ~480/10 s (8/frame budget × 60 fps = ceiling;
   real numbers far lower once TTL caches warm).
3. **Fence test (the acceptance test):** friend watches NPCs through a
   chain-link fence / grating / window with occl on → motion stays smooth
   (transparent materials don't occlude). If a specific fence DOES cause
   stutter, note the location — that material lacks a transparency factor;
   it's a data quirk, not a code bug, but we want the example.
4. Doorway flicker: NPC repeatedly crossing a door frame relative to the
   friend — no visible stutter (700 ms leave-grace should absorb it).
5. Wall-peek latency: friend steps out from behind a wall into view of a
   group — NPCs must look normal immediately (never-under-simulate default +
   ≤500 ms re-test; the TX stream + interpolation cover the gap). Any
   perceptible "wake-up" jerk = tune TTL/grace down, note it.
6. Combined: `xrr_crow_cap 12` + `xrr_crow_occl 1` for a stretch of normal
   play — the intended shipping config candidate.

## Phase 4 — wrap-up / data to bring back

1. Exit both games CLEANLY (log flush is on clean exit).
2. Collect: host `D:\Games\Anomaly xrRazom\appdata\logs\xray_riabk.log` +
   friend's log if obtainable.
3. Grep targets: `[xrr-stats]`, `[xrr-corpse-scan] MISSED`, `[xrRazom]`
   errors/warnings, plus timestamps of the Phase 2/3 toggles (console
   commands appear in the log — they timestamp the A/B windows).
4. Note subjective verdicts per phase (host feel / friend feel), especially:
   split-case FPS with cap 0 vs 12, indoor `crow` drop with occl.

## Decisions this session feeds

- Commit which plans (all that soaked clean — separate commits, see state
  doc order).
- Default flips: is `xrr_crow_cap 12` / `xrr_crow_occl 1` good enough to
  default ON (possibly via MCM later)?
- Corpse scan demotion: go/no-go from MISSED count (zero over a long session
  → plan 30 step A.2).
- Stage D (adaptive) worth building: only if the split case still hurts with
  cap+occl on.
- Optick escalation: only if something moved that counters can't explain.
