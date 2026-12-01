# 81 — Host optimization ladder (from biggest win to lowest)

Branch: `perf/host-optimization`. Evidence base:
[`80_steady_state_host_cost.md`](80_steady_state_host_cost.md) (the 2026-08-17
GAMMA capture). This plan turns report 80's findings into an ordered work
ladder. **Ordering is by expected host frame-time win**; the *landing order*
(§ Landing order, bottom) differs because one small fix changes every
measurement taken after it.

Shared rules: vanilla /
single-player path byte-identical when xrRazom is inactive; sync correctness
preserved when active; no multithreading (lives on `develop-gamma`); no wire
format changes anywhere in this ladder; behaviour-altering co-op changes ship
behind a cvar defaulting OFF until A/B'd; nothing is committed before in-game
verification. The measurement instrument for every rung is the Plan-7 probe
(`xrr_perf_probe` + `xrr_rpc_stats` + `[xrr-stats]` counters) — capture before
and after, same save, same scenario.

---

## W1 — Split-up simulation bubble control — **expected win: several ms, the dominant real-world cost**

**What.** The `shedule_Scale` peer bubble (`CustomMonster.cpp:337-355`) and the
peer-keyed a-life online set (`alife_dynamic_object.cpp:176-204`) multiply NPC
think cost and online population when players separate — up to ~16× think rate
per NPC near a remote peer, roughly 2× online population when apart. Report 80
measured only the co-located floor (+5.3 ms); prior work
(`legacy/20_bubble_control.md`) already established NPC *think* dominates under load.
This rung is where the "sometimes more than 20 FPS" goes.

**Gate first (no code).** A split-up capture: same save, host stays put, peer
walks 150–300 m away; read `sched_bubble_hits`, `crow_forced` vs
`crow_vanilla`, `aiThink` mean/count, dt mean. This puts a real number on the
bubble before tuning it. If the number is small, stop this rung and record it.

**Levers, in order of preference (align-with-vanilla first):**
1. **Think-rate floor for peer-bubble promotions** — vanilla throttles think by
   distance-to-camera; keep the peer bubble but never promote past a configured
   interval (e.g. peer-bubble NPCs think at ≥66–100 ms, not the 30 ms the
   nearest-player rule gives them). Peers don't need 33 Hz GOAP on NPCs the
   host can't see — the broadcast ships at 16 ms cadence but state changes at
   think cadence anyway. Cvar: `xrr_bubble_think_floor_ms`, default 0 (= off,
   current behaviour).
2. ~~Per-peer crow cap (`xrr_crow_cap`)~~ — **does not exist**: built,
   A/B'd, and REMOVED 2026-07-04 (`174251e52`) as measured-not-worth-it.
3. ~~Occlusion gate (`xrr_crow_occl`)~~ — same commit, same verdict. The
   removal rationale: crow controls UpdateCL, a small slice next to NPC
   think — the crow lever is second-order. Only lever 1 (think floor)
   remains buildable.

**Verification.** Split-up A/B, within-session cvar toggles: dt mean/p99,
`aiThink`, `sched_bubble_hits`. Peer-side acceptance: NPC motion around the
peer must not visibly stutter (the reason the bubble exists — see the
`AlwaysTheCrow` comment block). Feel-first on the peer, numbers on the host.

**Risk / rollback.** Medium: too aggressive a floor re-introduces the stranded
low-Hz NPC problem the bubble was built to fix. Everything behind cvars
defaulting to current behaviour; rollback = cvar off.

**Gate result (2026-08-17 evening capture, post-W5, Cordon, peer at ~400 m).**
Log: `xray_riabkov_2026-08-17_perf-W5-W1-W2_session2_GAMMA-HOST.log`, phases
`MARK_PEER_SPLIT_START` 21:58:52 → `MARK_SPLIT_400m_REACHED_IDLE` 22:01:00 →
`MARK_SPLIT_400m_120s_IDLE` 22:03:15. **The split-up cost did not materialize
on this scene:**

| Metric | Co-located idle (behind phase) | 400 m idle (13 windows) | Delta |
|---|---|---|---|
| dt mean | 11.4–11.6 ms | 11.3–13.4 ms (≈12.2) | **+~0.7 ms**, tracks render noise not AI |
| `aiThink` mean (n) | 1.0–1.2 (n~2) | 1.0–1.4 (n~2–3) | +0.1–0.2 ms |
| `sheduler` typ | 5.5–5.8 | 5.3–6.1 | ~0 |
| `sched_bubble_hits`/10 s | 470–476 | 579–588 | +~110 (max of whole session was 1326–1524, in the co-located *front* phase) |
| `crow_forced` | 21 (wedge 6, dummy 1) | 1–3 | collapsed — peer out of wedge |
| `AI_STATE_B` /5 s | 269–298 | 185–256 (walk transient 300–318) | LOD bands engaged |

The walk transient (21:59–22:01) briefly hit dt 14.5–16.0 with one aiThink
spike (2.4/10.7 ms) while the a-life set churned; it settled within ~60 s.
**Caveat that keeps the rung open:** `crow=1–3` and n~2–3 mean almost no NPCs
sat near the peer at 400 m — Cordon daytime under-exercises the 16× think
multiplier by construction. Verdict: **no levers built on this evidence**;
re-gate once on an NPC-dense scenario (Bar-density save, or peer parked next
to a populated camp) before deciding to close W1 permanently. If that re-gate
also reads flat, close the rung.

**Dense re-gate (2026-08-18, populated map, peer parked at a camp ~2 min —
`…perf-gates-W1-W2-W7_GAMMA-HOST.log`).** Camp vs co-located: `crow_forced`
3 → **19–20** (15–16 wedge members animating for the peer), `sched_bubble_hits`
~1030 → ~1470/10 s, `aiThink` n~2 → n~3 (+0.3–0.4 ms mean, one 21.8 ms
spike), `sheduler` typ +0.7, `updateCL` typ +0.5, **dt mean 13.0 → 14.1
(+~1.1 ms)**. The bubble is real but ~1 ms at a moderate camp, not the
feared several ms. **CORRECTION 2026-08-18:** this section (and report 80)
recommended A/B-ing `xrr_crow_cap`/`xrr_crow_occl` as "already existing" —
they were removed 2026-07-04 (`174251e52`, measured-not-worth-it: the crow
lever is second-order vs think). The camp delta decomposes as ~0.5 ms
updateCL (crow — already adjudicated not worth capping) + ~0.7 ms
sheduler/think. The only remaining lever is the never-built think-rate
floor, targeting ≤1 ms at this density with peer-side feel risk. **Verdict:
close W1 as an accepted cost at current scale; reopen only if a
multi-peer / warfare capture shows the think share scaling past ~2 ms.** Bonus
finding from the same capture: the controlled co-located co-op delta on this
map is **+1.0–1.3 ms** (solo dt ~12.0 → peer ~13.0) — report 80's +5.3 ms
headline was dominated by scene/shooting confounds, and the steady-state
co-op tax is far smaller than first measured.

---

## W2 — Render bucket: attribute, then cut — **expected win: unknown, bounded by +3–6 ms**

**What.** The largest measured co-located delta (render typ 2.0–4.3 →
5.6–13.2 ms) and the source of the new stutters (render spikes 19–49 ms,
clustered while shooting). Unattributed: the capture confounds "rendering the
avatar" with "looking at a different scene".

**Gate first (no code).** The controlled A/B from report 80 §7.2: same save,
fixed host viewpoint, `rs_stats` on, three phases — solo → peer joins and
stands *behind* the host → peer steps into view → peer fires. One capture
attributes the whole bucket: avatar-render cost, shooting cost (shell replay:
muzzle flash lights + particles + tracers per `ACTOR_SHOTS` burst), and scene
noise.

**Levers, only after attribution:**
- If the avatar model is the cost: it renders with a GAMMA player-quality
  skinned mesh + attachments; options are model LOD for non-host players or
  shadow-cast trimming. Design discussion — own plan file.
- If shot replay is the cost: the shell replay is behaviourally required
  (tracers/impacts must exist on the host); candidates are light/particle
  budget caps for remote-origin shots, behind a cvar.
- If neither: close the rung, the render delta was scene noise.

**Verification.** Per-phase `[xrr-frame]` render typ; stutter count per window.

**Risk.** Attribution phase: none. Cutting phase: visual fidelity of the peer
avatar / peer gunfire on the host screen — cvar-gated, feel-first.

**Gate result (2026-08-17 evening capture, post-W5, fixed host viewpoint).**
Log: `xray_riabkov_2026-08-17_perf-W5-W1-W2_session2_GAMMA-HOST.log`, phases
`MARK_SOLO` 21:53:01 → `MARK_PEER_JOINS` 21:54:11 → `MARK_PEER_BEHIND_STARTED`
21:55:08 → `MARK_PEER_FRONT_STARTED` 21:56:15 → `MARK_PEER_FRONT_SHOOTING`
21:57:21 → 21:58:52. The bucket is attributed:

| Phase | render typ | dt mean | stutters/10 s |
|---|---|---|---|
| Solo | 4.5–4.8 | 9.2–10.1 | 0–3 |
| Avatar exists, behind host (not rendered) | 5.1–5.2 | 11.4–11.6 | 0 |
| Avatar in view, idle | 5.1–5.3 (6.5–7.0 last two windows) | 11.3–12.3 | 0–2 |
| Peer firing bursts | **8.5–9.1 sustained** | 12.2–13.9 | 0–2 |

- **Rendering the avatar model costs ~0.1 ms** (behind → in-view delta).
  The model-LOD / shadow-trim lever is **closed** — not worth a design file.
- Avatar *existing* costs ~+0.5 ms render typ (behind vs solo) on top of the
  ~+1.9 ms engine-update cost — consistent with report 80 §3b.
- **Peer firing is the render bucket: +3.4 ms typ** (shell replay: muzzle
  lights + particles + tracers), sustained across nine windows. The remaining
  W2 lever is a light/particle budget cap for remote-origin shots, cvar-gated.
- Report 80's +3–6 ms co-located render delta is thereby explained as
  shooting + uncontrolled camera; with a fixed viewpoint and no fire the
  render delta is ~+0.5 ms.
- Stutter regression from report 80 (0–19/window while shooting) is gone in
  this capture: 0–2/window during sustained peer fire, post-W5.

---

## W3 — Avatar inventory materialization — **expected win: ~1–1.5 ms co-located, per peer**

**What.** The peer's entire 80–200-item inventory is materialized as live
online `CObject`s parented to the avatar (`xrr_possession.cpp:1133`,
`:1431`). Every item holds a registry entry + scheduler slot
(`CInventoryItem::shedule_Update`), and the avatar's per-frame
`UpdateDropTasks()` iterates all of them (`Inventory.cpp:891-921`). This is
the standing suspect for the co-located `sheduler` delta (+1.4 ms) and part of
`updateCL` (+1.8 ms). It scales with peer hoarding, not distance — a constant
tax per connected peer.

**Gate first.** Cheap measurement: same save, peer joins with an emptied
stash-run inventory vs the full loadout; `sheduler`/`updateCL` typ delta
between the two runs sizes the rung exactly.

**Lever.** ~~Align-with-vanilla~~ — **CORRECTED 2026-08-18: the premise was
wrong.** `add_online_impl` (`alife_trader_abstract.cpp:162`) spawns EVERY
inventory child as an online client object when any NPC goes online, and
`CSE_ALifeCreatureActor::add_online` routes through the same code — the
vanilla actor's whole inventory is online client objects too. Server-only
inventory is the *offline* model only. The materialized avatar is therefore
exactly vanilla-aligned (a second actor paying what the host's actor already
pays), and de-materializing ruck items is a **deliberate anti-vanilla
optimization**: an engine-side exclusion in `add_online_impl` gated on
`xrr_is_player_dummy(parent)`, with every online-parent-children assumption
audited. Higher bar accordingly: the rung proceeds only if its gate measures
a cost worth that departure. Which avatar items must stay online regardless:
active weapon + outfit/helmet (visuals, shooting); the ruck is the candidate.
Still **own plan file before code**.

**REFUSED (2026-08-18).** With the align-with-vanilla premise disproved, the
owner declined the anti-vanilla departure. The full dependency investigation
and candidate design are archived in
[`82_avatar_inventory_dematerialization.md`](82_avatar_inventory_dematerialization.md)
should the rung ever reopen. The ~+2 ms per-peer floor is accepted as the
cost of a vanilla-aligned second actor.

**Verification.** `sheduler` typ with loaded peer ≈ solo + avatar-only cost;
trade/loot/drop/pickup regression pass (the wave-6 reparent verbs).

**Risk.** Highest in the ladder — touches the possession model. Mitigation:
design doc first, then staged (ruck-only demotion behind a cvar).

---

## W4 — Combat-path C→Lua hygiene — **expected win: ~0.5–1 ms during firefights, also helps solo GAMMA**

**What.** Report 80 §3c: the modded-exes callback layer re-resolves every
functor per call and allocates per-call tables, on paths the session
amplifies (peer shots replay real shells → `CBulletOnUpdate` per bullet per
trajectory step per frame; bubble-promoted NPCs → more think-path callbacks).

**Levers (behaviour-preserving, in one clean commit, SP smoke-tested):**
1. Fix `_g.` → `_G.` at `ai_stalker_fire.cpp:138` (and the other `_g.` sites)
   — currently every NPC weapon-accuracy computation runs `process_file("_g")`.
2. Cache resolved `luabind::functor`s (file-static, invalidated on script-VM
   generation change) for the top sites: `CBulletOnUpdate`,
   `CNPCBeforeLookAtActor`, `CAI_Stalker_OnPhraseCallback`,
   `CAI_Stalker__GetWeaponAccuracy`, the cover-distance pair
   (`ai_stalker_cover.cpp:122,136`).
3. Reuse the `CBulletOnUpdate` argument table instead of `luabind::newtable`
   per bullet per subdivision.

**Verification.** Combat A/B (host + peer both firing): dt p99 + stutter
count; solo GAMMA smoke test (this layer runs in SP).

**Risk.** Low-medium: touches shared engine files outside session gates — no
behaviour change, but per repo constraint it is argued and landed as its own
change, never mixed with a co-op fix. Functor cache must respect Lua VM
resets (level transitions) — key it on the script-engine generation.

**Parked (2026-08-18, by decision).** This layer costs the same in solo, so
it is not part of the co-op frame-time *delta* — the ladder's focus. Revisit
only after the co-op-specific rungs (W1/W2/W3) are resolved, if at all.

**Lever 1 RETRACTED (2026-08-18 claim audit).** The "fix `_g.` → `_G.`"
recommendation was wrong: `_g` is a legitimate script namespace (`_g.script`
— the Anomaly base global module, actively overridden by GAMMA mods), and
these engine callbacks are optional mod hooks looked up there **by modded-exes
convention**. Nothing currently defines `CAI_Stalker__GetWeaponAccuracy`
(verified: no hit in any repo gamedata layer or in all GAMMA mods), so the
per-call cost is a failed functor resolution — small — and changing the
prefix would have redirected the lookup away from the namespace mods actually
use, silently breaking any mod that defines the hook. If W4 ever unparks,
lever 1 is off the list; levers 2–3 (functor caching, table reuse) stand.

---

## W5 — Double-`update()` frame guard — **expected win: ~0.1–0.2 ms host + halved outbound volume + halved peer apply cost — LANDS FIRST regardless of rank**

**What.** Report 80 §4.1, verified bug: with N peers, `XrrNetManager::update()`
runs 1+N times per frame (avatar is a `CActor`; `Actor.cpp:1132` calls
`xrr_tick` unconditionally; no frame guard in the chain). Broadcast cadence,
crow rebuild, polls all run twice; `AI_STATE_B` ships at 2× design rate
(measured 125/s vs 62.5 intended), `PLAYER_ST` at 2× (33/s vs 17).

**Lever.** One line in `XrrNetManager::update()`:
`if (m_last_update_frame == Device.dwFrame) return;` +
`m_last_update_frame = Device.dwFrame;` — restores the documented invariant.
Also fix the stale single-call-site comment at `xrr_net_manager.cpp:750`.

**Why it lands first although the direct host win is small:** every cadence,
every zone number, and every RPC-out rate in later A/Bs is wrong by 2× until
this is in. It also halves the peer's inbound dispatch/apply work for free.

**Verification.** `RPC-out`: `AI_STATE_B` ~312/5 s, `PLAYER_ST` (moving)
~85/5 s; zone means drop; no sync regression (mirror motion smoothness on the
peer — the broadcast was designed for 62.5 Hz, it has been running at 125).

**Risk.** Very low. Rollback: revert the guard.

**Landed & verified (2026-08-17 evening, two sessions).** Guard in
`XrrNetManager::update()` (`m_last_update_frame` vs `Device.dwFrame`); also
covers a third call path found in review, `CMainMenu::OnFrame → xrr_menu_tick
→ tick() → update()`, which had made the pump run 2+N×/frame with the in-game
menu open during a session. Measured against the 08-17 morning capture, same
save (logs: `xray_riabkov_2026-08-17_perf-W5-W1-W2_session{1,2}_GAMMA-HOST.log`):

- `AI_STATE_B` out: 605–626/5 s → **269–318/5 s** (≈ the 62.5 Hz design rate,
  with idle-LOD dips) — both sessions.
- `PLAYER_ST` out idle: 20–21 → **10–11/5 s**; peer-inbound `PLAYER_ST` while
  the peer moved: 120–167 → **83–84/5 s** (≈ the 17 Hz cap).
- `bcast` zone mean co-located: 0.10–0.13 → **0.05–0.08 ms**.
- Stutters with peer: 0–19/window → **0–3/window** across all phases,
  including sustained peer fire.

---

## W6 — AI-broadcast idle eligibility — **expected win: ~0.05–0.1 ms on Cordon, up to ~0.5 ms+ on NPC-dense maps**

**What.** Report 80 §4.2: `mask==0` (`xrr_ai_broadcast.cpp:1113-1119`) never
advances `last_sent_tick`, so idle NPCs stay permanently due — the encoder
performs the full 20 extractions/tick forever and the distance/cone LOD gates
bytes only, not CPU. The one xrRazom-side cost that scales with NPC count.

**Lever.** Advance the throttle clock on the clean path — either write
`last_sent_tick` on mask==0 (heartbeat then keys off a separate
`last_wire_tick`) or add a parallel `last_checked_tick` consumed by the
eligibility test at `:1052`. Keep the heartbeat semantics: a full-mask send
still fires every `HEARTBEAT_TICKS` per (entity, peer). While in the file,
take the free micro-cleanups (duplicate `smart_cast`s at `:85/:307`,
`:785/:841`; double `GetVelocityActual` at `:117/:323`).

**Verification.** `bcast_eligible` no longer pinned at `bcast_npc` with a
stationary world; `bcast` zone flat vs NPC count on a Bar-density save; peer
mirrors still receive heartbeats (watch a parked NPC for 10 s on the peer).

**Risk.** Low-medium: eligibility feeds the round-robin; an error shows up as
a peer-side stale mirror. The heartbeat invariant is the thing to test.

**Implemented & measured (2026-08-17 late capture, Cordon → Bar).** Fix shape:
new `PeerSentState::last_checked_tick` consumed by the eligibility test;
`last_sent_tick` (heartbeat anchor) now written on real sends only; clean
mask==0 checks advance only the eligibility anchor. Chunk-overflow retries and
the new-entity full send are untouched. Change-detection latency for a quiet
NPC equals its band interval — every tick in the NEAR band, ≤12 ticks
(~190 ms) out-of-cone — i.e. the cadence its movement updates already shipped
at. Micro-cleanups taken: single `CWeapon*`/velocity resolve shared between
`derive_flags_stalker` and `extract_stalker_state`; single `CBaseMonster*`
cast in `extract_and_dispatch_global`.
Log `xray_riabkov_2026-08-17_perf-W6-cordon-bar_GAMMA-HOST.log`:

- Cordon (npc=33): `bcast=33/12–14/12–14` vs the pre-W6 pinned `33/22–27/20`
  — eligibility finally below npc count, emitted below the 20-cap for the
  first time. Zone mean 0.05–0.07 ms (unchanged — Cordon was never the
  scaling case).
- Bar (npc=44–45): `bcast=44/8–15/8–15` — pre-W6 this would have pinned at
  44 eligible / 20 extractions every tick; extraction CPU now tracks
  activity, not NPC count. Zone mean 0.12–0.13 ms.
- Wire volume unchanged (Cordon ~270–315 `AI_STATE_B`/5 s, same as pre-W6;
  Bar ~310–358 with more NPCs) — the fix gates CPU only, as designed.
- Peer log clean: no stale-mirror / apply errors.

---

## W7 — `XrrSquadSync::host_scan` amortization — **expected win: removes a periodic spike (p99, not mean)**

**What.** Report 80 §4.3: a full a-life registry walk (tens of thousands of
server objects in GAMMA, smart_cast each) every 2 s, outside all probe zones —
invisible, periodic, unattributed frame time.

**Levers.** (1) Bracket it in a probe zone first — one capture says whether
it is 0.3 ms or 3 ms in GAMMA. (2) If it matters: cursor-amortize the walk
like the Plan-3 physics/corpse scans, or maintain the squad set event-driven
off squad register/unregister instead of rescanning.

**Verification.** New zone line in `[xrr-frame]`; p99 / stutter count delta.

**Risk.** Low for the zone; medium for event-driven (missed edge = stale squad
sync) — amortized cursor is the safe shape.

**Gate measured & fix implemented (2026-08-18).** The `squad=` zone
(populated-map capture, `…perf-gates-W1-W2-W7_GAMMA-HOST.log`) read
mean 0.04–0.06 / **max 7.4–9.5 ms in every session window** — a metronomic
~8 ms single-frame hit every 2 s, sitting invisibly inside the session-long
p99 of 20–25 ms. Rung fired; implemented the amortized cursor: `collect()`
split into `classify_squad` + a chunked walk (`n/64+1`, min 256, per frame;
`xr_map` id-cursor via `lower_bound`, churn-robust), diff runs on pass
completion at the same 2 s start cadence, the join path keeps a full
synchronous scan (and aborts any in-flight pass), and REMOVEs are confirmed
by direct lookup before firing so a mid-pass miss can't flicker a map spot.
Expected: `squad=` max drops ~8 → ~0.2 ms. Verify next session: `squad=` max,
p99 delta, squad map-spots still live-update on peers, join catch-up intact.

**Verified (2026-08-18, `…perf-W7-verify-W2-decomp_GAMMA-HOST.log`):**
`squad=` max **0.19–0.39 ms** in every window (one 0.70), down from 7.4–9.5 —
the 2-second 8 ms hitch is gone. 219 scan-diff broadcasts across the session
(deltas flowing normally), join completed through the sync path, no errors.
**Rung closed.**

---

## W8 — Fixed per-frame floor micro-items — **expected win: tens of µs each**

From report 80 §4.4, in one hygiene commit (or as warm-up rungs):

1. Move `scan_for_corpses` under the corpse emit gate
   (`xrr_corpse_sync.cpp:158` → below `:163-165`); skip per-bone `get_State`
   for settled corpses.
2. Physics tracked walk: run the cheap gates (activity, distance, settled)
   before the unconditional `sync->get_State()` (`xrr_physics_sync.cpp:806`).
3. Gate the crow-rebuild vanilla-reference diagnostics
   (`xrr_mirror_registry.cpp:690-696`) behind `xrr_perf_probe` or a stats
   cvar; stop rebuilding the `unordered_set` node-by-node (reuse a flat
   `xr_vector<u16>` + sort, or keep the set and only diff membership).
4. `dispatch_pending_join` (`xrr_net_rpc.cpp:942-975`): early-out when no
   join is in flight instead of re-splicing the whole queue every frame;
   hoist the three per-frame `std::unordered_map`s in `dispatch_pending`.
5. Artifact tick: add a position delta gate; drop the second `XrrWriter` +
   copy (`xrr_artifact_sync.cpp:93-141`).

**Verification.** Zone means before/after; behaviour identical by
construction (pure reordering/caching).

**Risk.** Low. Item 1 must preserve the "corpse appears on peer promptly
after death" latency — the scan cadence can match the emit gate, not exceed
it.

**Implemented & verified (2026-08-18 stress session: 5 rapid transitions,
combat, artifact reveal/pickup, prop kick).** All five items, one commit:
corpse scan at the 30 Hz emit cadence (chunk n/24 keeps the ~0.8 s discovery
pass) + settled-corpse `shell->isEnabled()` short-circuit; physics dormant
short-circuit with cached `is_generic_world_item`; crow vanilla-reference
diagnostics behind `xrr_perf_probe` + sorted-vector membership set;
`dispatch_pending_join` enqueue-armed latch (join-flow candidates only) +
static coalescing maps; artifact 5 cm delta gate + 2 s keepalive + single
writer. Log `xray_riabkov_2026-08-18_perf-W8-verify_GAMMA-HOST.log`:
`corpse_scan` visited ~19–21k/10 s vs 44–75k pre-W8 (floor-chunk × 30 Hz,
exact); six join flows through the latch all completed; steady `disp`
deferrals 0 (bursts only inside transition joins, as before); `van=` still
collects under the probe (48/66 windows nonzero). Pre-existing finding
surfaced by the stress run, tracked separately: `avatar-promote failed=5`,
one per transition — a possession-seam teardown race, benign by design
(item stays PeerDb-only).

---

## W9 — Relocate `xrr_tick` to a single per-frame seam — **expected win: none (hygiene); removes a structural trap**

**What.** The net pump is global per-frame work anchored to a per-object
update: `xrr_tick` is the first line of `CActor::UpdateCL` (`Actor.cpp:1132`),
chosen when "exactly one `CActor`" was an engine invariant. The avatar
(`CXrrPeerAvatar : CActorMP : CActor`) broke that invariant — the W5 double
call was the symptom — and the menu pump (`CMainMenu::OnFrame → xrr_menu_tick`)
is a second symptom: a special-case caller invented because the actor anchor
vanishes when no level runs.

**Lever.** One call at a genuine per-frame seam that exists in menu and in
game (candidate: `CGamePersistent`'s frame hook), replacing both the
`Actor.cpp` anchor and the menu special case. The W5 guard **stays** — it is
the invariant made explicit, and keeps any future caller safe by construction.

**Risk / why it is not a W5 rider.** It changes *when* in the frame the pump
runs: today dispatch and player-state application land at the top of the first
actor update, just before actor logic consumes them. A persistent-level hook
shifts the pump relative to the whole object-update phase — untested ordering,
zero measured win. Do the call-site archaeology first (what depends on
pump-before-actor ordering), land it alone, verify with a full join +
level-transition + menu-open pass.

**Built, not run in-game †.** The call moved to `CLevel::OnFrame` (`Level.cpp`), right before
`inherited::OnFrame`, as step 1 of track I in
[xrr_network_architecture.md](../designs/architecture/xrr_network_architecture.md); that seam
supersedes the `CGamePersistent` candidate above. The menu pump and the W5 guard stay: track I's
step 3 found the `CGamePersistent` hook ahead of the binder's first update, and the menu pump now
calls without a level test, the guard picking whichever seat runs first †.

---

## Landing order (differs from win order)

1. **W5** — the frame guard. Two lines, and every measurement after it is
   wrong by 2× until it lands.
2. **Gates for W1 and W2** — the split-up capture and the fixed-viewpoint
   render capture. Both are measurement sessions, no code; they size the two
   biggest buckets and decide where the next month of effort goes.
3. **W6 + W8** — safe CPU-floor fixes, small clean commits, each verified
   with the probe.
4. **W1 levers** (cvar-gated) if its gate says the bubble is the cost —
   expected, per prior Stage-0 data.
5. **W2 levers** per its attribution; **W7** zone then fix; **W4** as its own
   standalone commit whenever convenient (independent of everything else).
6. **W3** last — biggest design surface, needs its own plan file, and its
   gate (empty-vs-loaded peer) can run any time earlier to confirm the rung
   is worth it.
7. **W9** whenever convenient — pure hygiene, no perf win; its own commit
   with a full join/transition/menu verification pass.

Every rung: capture → change → capture, same save, cvar toggles within a
session where possible. A rung whose gate measures "not worth it" is closed
with the numbers recorded in this file — that is a legitimate outcome
(00_overview convention).

---

## Measurement plan (2026-08-18; W3 refused, so two gates remain)

Environment stays **GAMMA** (the intended base-Anomaly move fell through —
mature save unavailable), which keeps every prior number comparable. Host
cvars every session: `xrr_perf_probe 1`, `xrr_rpc_stats 1`, `rs_stats on`.
Archive the log before every relaunch; phase marks via unknown console
commands.

**Session A — remaining gates (one session, ~10 min, same GAMMA save):**
1. `MARK_BASE` — peer joins, both idle co-located ~90 s. → reference windows
   for this session; `squad=` zone (W7) reads out here for free (the zone is
   in the working tree — confirm the `[xrr-frame]` line carries it).
2. Peer walks to the nearest populated camp and parks ~2 min,
   `MARK_SPLIT_CAMP`. → the W1 dense re-gate (`aiThink`, `sched=`, dt vs the
   co-located windows). This is the decision point for the ladder's last
   big unmeasured rung.

**Session B — W2 attribution decomposition (before any lever).** The +3.4 ms
shooting delta is confounded: the firing phase also grew the crow set
(peer ADS → scope tier force-crowed 5–6 distant NPCs into full-rate
animation) and provoked NPC reactions (aiThink n~2→3, dispatch ×3). A lone
NPC firing costs nowhere near this in solo, so the shell-FX share is
suspect. Decompose with three ~60 s phases, fixed host viewpoint, in a spot
with NO NPCs in sight or earshot: peer fires bursts hip-fire (no ADS →
no scope crow) at a wall → isolates shell FX; peer fires the same bursts
ADS → adds the scope-crow share; then HOST fires the same weapon solo-style
as the vanilla control. If the hip-fire delta is small, W2 closes — the
original delta was scene reaction, already covered by W1's domain — and the
lever is never built.

Gate verdicts to record here afterwards: W7 (`squad=` size → close or
amortize), W1 (camp delta → think-floor lever or close), W2 (shell-FX share
→ budget lever or close).

**Session B ran 2026-08-18 (`…perf-W7-verify-W2-decomp_GAMMA-HOST.log`),
W2 verdict — CLOSED as native fidelity.** Render typ: peer idle in view
~5.2 → peer firing **7.0–7.6 (+~2.2 ms)** → host firing the control
**4.4–5.2 (+~0)**. So ~2.2 ms of the original +3.4 was the peer's fire
itself, the rest scene/crow growth (W1's domain, closed). The replay chain
is fully native — inventory Action → FireStart → state_Fire, no
replay-specific FX (`xrr_rpc_player_sync.cpp`, ACTOR_SHOTS) — so this is
the standard cost of sustained close-range **world-model** gunfire in view;
an NPC firing at the same range costs the same, SP just never shows one
sustained 2 m from the camera. The host's own fire is cheap because
first-person fire renders the HUD-model path. Situational (~2 ms only while
a nearby peer sustains fire on screen), vanilla-aligned, and a cap would
degrade exactly the visual that says your buddy is shooting. The FX-budget
lever stays sketched under W2 should multi-peer firefights ever justify it.
