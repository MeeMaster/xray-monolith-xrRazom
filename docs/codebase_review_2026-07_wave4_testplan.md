# Wave 4 (Stage 6, Lua-only) — test plan

Deploy: `.\build.ps1 -SkipBuild` (script-only wave; no C++, no wire changes, no
protocol bump — a Wave-3 host and a Wave-4 peer would still handshake, but test
with both installs deployed).

Logs:
- Host: `D:\Games\Anomaly xrRazom\appdata\logs\xray_riabk.log`
- Peer (canonical, Sandboxie): `C:\Sandbox\riabk\AnomalyClient\drive\D\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log`
- Never read `D:\Games\Anomaly xrRazom Peer\appdata\logs\` (stale, unsandboxed).
- Logs flush fully only on clean exit.

Touched scripts (12): tasks_pump_station_defense, xrr_patch_disguise,
xrr_patch_quest_story_effects, xrr_patch_activatables, xrr_patch_quest_drx,
xrr_patch_weather, xrr_net_server, xrr_patch_meet, ui_main_menu,
xrr_patch_anomalies, xrr_patch_client, xrr_ui_peer_faction.

---

## 1. Solo smoke (baseline unchanged — the wave's hard invariant)

### S1 — boot + patched scripts load clean
Steps: launch host install, load any solo save, play ~2 min, quit to menu, exit.
Expected: no CTD, no script errors.
Log grep: `!` lines mentioning any touched script; `[xrRazom]` — should show only
the usual boot/patch lines. Specifically NO `disguise_update error`, NO
`patch_quest_story_effects: effect .* error`, NO `pending entry expired`.

### S2 — activatables after quick-load
Steps: solo, stand at a campfire; quicksave; quickload; toggle the campfire
(matches), open/close a nearby door, use guitar.
Expected: all work exactly as vanilla; single "Patching" behaviour (quickload
does NOT restart the Lua VM, so `_applied` guard is not even exercised — this
is the regression check that adding it broke nothing on first apply).
Log grep: none expected; absence of errors.

### S3 — anomalies after level load
Steps: solo, walk a level with dynamic anomalies (e.g. Garbage), transition to
another level and back.
Expected: anomalies behave vanilla; no dropped-entry logs (TTL path is peer-only).
Log grep: `AnomalySync` — HOST lines only, no `expired`.

### S4 — dreams / psi-storm / sleep
Steps: solo, sleep at a bed (voluntary); if survival exhaustion available, let a
forced nap trigger; ride out one emission/psi-storm if convenient.
Expected: vanilla sleep (clock advances, stamina restored), emission plays out.
Log grep: no `[Sleep]` co-op lines in solo; no psi collector errors.

### S5 — MCM name field + menu
Steps: set player name in MCM; restart; check main menu loads, direct-IP join
box accepts a bad address string (e.g. `zzz`).
Expected: name persists; bad address shows the "invalid address" dialog (the
IsConnected check), no stuck dialog, menu remains usable.
Log grep: `Connect threw` should NOT appear for a merely-invalid address
(Connect returns cleanly); if it does appear, the new pcall path fired — dialog
must still have been shown.

### S6 — pump-station task (solo, optional/if convenient)
Steps: take the Marsh pump-station defense task, reach stage 0 spawn.
Expected: unchanged (XrrIsHost() is true in solo — the new gate is a no-op).

---

## 2. Co-op

### C1 — peer near pump station
Steps: host + peer both in Marsh near the pump station; host takes (or is
offered) the defense task; peer stands in the area through stage 0.
Expected: task offered or not offered — EITHER is fine; no crash on either
machine; peer never runs `f_stage[0]` (spawns are host-side, mirrored).
Log grep (peer): no nil-index from tasks_pump_station_defense; no
`M.guards` traceback.

### C2 — disguise session with a deliberately broken companion mod
Setup: install/enable a companion or NPC addon known (or rigged) to nil out
`character_community`/`best_enemy` on some object — same class as the shipped
gate-strand bug. Both installs must carry it (config fingerprint must match).
Steps: peer puts on a disguise; play near host NPCs for a few minutes.
Expected: NO gate strand — if the eval chain throws, disguise degrades for that
tick, session survives, host keeps ticking.
Log grep (host): `![xrRazom] disguise_update error` — at most one line per 5s
while the broken state persists; session stays alive after it.

### C3 — quick-load with peer (activatables single-apply)
Steps: host + peer in session near a campfire and a door; host quick-loads
(peer rides through the reload path); afterwards toggle campfire and door from
both sides.
Expected: interactions sync exactly once (no doubled SendInteract — watch for
double on/off flicker on the other machine); pollers not duplicated.
Log grep (both): each interact event appears once per action; no doubled
`Patching` line from activatables (apply() must not log/register twice).

### C4 — drx task abandon then re-take (owner table)
Steps: peer requests a change-faction (cf) task from a taskgiver (host-delegated
`__drx_cf`); peer ABANDONS it; peer re-takes a cf task and completes it.
Expected: abandon leaves no residue that mis-routes the next completion; on
completion the FACTION change lands on the requesting PEER (not the host).
Log grep (host): `__drx_cf owner: task=... conn=...` on each grant;
`drx_sl_change_factions: peer-owned cf task=... -> redirect` on the completed
one; after session end, next session shows no stale redirect for a task the
peer never owned.

### C5 — peer stash deploy + despawn request (XrrIsHosted alignment)
Steps: peer deploys a backpack stash (right-click → create stash) and a tent;
peer crafts/repairs at a workshop consuming NPC-trader-owned ingredients
(despawn-request path).
Expected: stash + spot appear on both machines (STASH_ADD broadcast); workshop
ingredient release propagates; identical behaviour to Wave-3 (the gate change
is solo-hardening only — this scenario proves no regression).
Log grep (host): `OnPeerStashDeploy` flow with created id; no
`empty section, ignoring`; no unexpected early return.

### C6 — join during psi-storm
Steps: host stands in an active psi-storm (or trigger one via debug), peer joins
mid-storm.
Expected: peer resumes the storm at the host's phase (join-bulk carries the
inited_time anchor); if the psi module/class were absent the collector must not
error (PSI_CLASS guard) — with a normal install this is a pass-through check.
Log grep (peer): emission apply lines; (host): no error from
`xrr_collect_emission_state`.

### C7 — meet/squad brush (opportunistic, no dedicated setup)
While doing C1–C6, walk peers close to squad NPCs in `threat_na`/meet states.
Expected: no nil-index from xrr_patch_meet (`commander_id` on nil squad).
Log grep (host): no xrr_patch_meet traceback.

### C8 — pending-queue TTL sanity (opportunistic)
After C6/level transitions, check peer log for `pending entry expired` lines.
Expected: normally NONE (targets appear well within 120s). Any occurrence
should correspond to an object genuinely gone from the host — note it, not
necessarily a failure.

---

## Pass criteria

Solo: S1–S5 all clean (S6 optional) — zero behaviour difference vs Wave 3.
Co-op: C1–C6 pass; C7/C8 no tracebacks. Any `![xrRazom]` line outside the
deliberately-broken C2 window is a finding.
