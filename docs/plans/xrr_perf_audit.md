# xrRazom CPU audit — heavy tasks & synchronizations

Date: 2026-07-04. Scope: `src/xrGame/xrRazom/` + the engine hot paths xrRazom
touches + per-tick Lua. Motivation: host feels heavier than peer; xray under
load has no headroom to spare, and weaker machines amplify everything found
here. Companion to the MT roadmap (`multithreading/00_overview.md`) — Stage 2
lists an "xrRazom audit" as a prerequisite; this document is that audit's CPU
half.

## Headline conclusion

xrRazom's own sync code is, on the whole, well-behaved: delta-gated,
distance-banded, amortized (`XRR_AMORT_CAP`), budgeted (4 ms dispatch cap),
coalesced. **The dominant co-op host cost is not the sync bookkeeping — it is
the extra engine simulation xrRazom deliberately switches on** (peer crow
bubbles + peer schedule bubbles), which multiplies exactly the NPC tick costs
the Stage-0 baseline already showed dominate the frame (perception 35 % / Lua
30 % / planner 23 %, scheduler starved at t_max). Everything else in this list
is µs-scale waste worth cleaning, but item 1 is where "host does more" lives.

Ranked candidates:

| # | Finding | Cost class | Effort |
|---|---------|-----------|--------|
| 1 | Peer sim bubbles have no host-frame budget | ms-scale, scales with peers×NPCs | design |
| 2 | Two full `Level().Objects` scans at 1 Hz (physics, corpses) | periodic ms spike | small |
| 3 | AI broadcast re-classifies every alive NPC every tick | steady µs→ms | small |
| 4 | `poll_equipped` unthrottled, string-allocating, every frame | steady µs | trivial |
| 5 | Torch scan over `inventory().m_all` per extracted stalker | steady µs | small |
| 6 | Peerless auto-host still pays per-tick sender costs | µs, solo-with-MCM-hosting | trivial |
| 7 | `relevance_skip` computed twice per (NPC, peer) | µs | trivial |
| 8 | Per-message heap alloc + mutex in `enqueue` | µs, poll thread | optional |

---

## 1. Peer simulation bubbles — the real host multiplier

**Where:**
`xrr_mirror_registry.cpp:640` (`xrr_peer_wants_crow`),
`xrr_mirror_registry.cpp:582` (`xrr_nearest_peer_dist_sq`),
call sites `CustomMonster.cpp:325‑352`, `ai_stalker.cpp:1761‑1769`,
`Weapon.cpp:1221‑1257`; peer-view cache `xrr_net_manager.cpp:531`
(`refresh_sched_peer_views`, per frame).

**What it does (by design):** every NPC inside a peer's 25 m core / 100 m ×
~140° wedge (600 m × 30° when scoped) is force-crowed → full-framerate
`UpdateCL`; `shedule_Scale` treats the nearest peer as a second camera → AI
think rate ramps toward ~33 Hz around every peer; the held weapon of each such
NPC is separately force-crowed. This is the correct vanilla-aligned mechanism
(it reuses the crow model rather than inventing one), and the cost is the
intended price of peers seeing smooth NPCs.

**The problem:** the bubble is *unbounded and open-loop*. A peer walking into
Bar drags N extra NPCs to full-rate UpdateCL + near-camera think rate, on top
of the host's own bubble, into a scheduler the baseline already shows
saturated (median NPC update ≈ t_max 250 ms, tail 460 ms). The host pays this
whether or not its own frame is over budget. Per Stage-0 numbers each
near-rate NPC is dominated by perception + Lua + planner, so the bubble is a
direct multiplier on the most expensive thing the engine does. The
`XRR_PROBE_AI_PERF` probe (`xrr_ai_broadcast.cpp:55`) exists precisely because
a peer *turning* was observed to move host FPS — that is this mechanism.

**Doesn't bubble overlap make this cheap?** Partially. When players stick
together the marginal cost is much smaller than the naive peers×NPCs read —
but only for part of the mechanism:

- `shedule_Scale` collapses fully under overlap: it takes
  `min(dist_to_host_camera, dist_to_nearest_peer)`, so a peer near the host
  changes nothing. Same for the 25 m core sphere.
- The **wedge is facing-dependent**: two players co-located but looking in
  different directions cover up to ~280° of the 100 m circle. The
  `XRR_PROBE_AI_PERF` origin story (a peer *turning* moved host FPS) is this
  case — position overlapped, wedges not.
- The peer bubble is **occlusion-blind, vanilla's isn't**: vanilla only crows
  a 30–100 m NPC if it was actually rendered recently (`hom_frame` check in
  `CObject::UpdateCL`); `xrr_peer_wants_crow` forces crow to 100 m through
  walls. So even with identical position *and* facing, host-occluded NPCs
  that vanilla leaves at schedule rate become full-rate crows — a real set in
  dense indoor areas (Bar, Rostok), not an edge case.
- The **worst case is the split-up case** (peer looting across the map):
  genuinely ~2× the near-rate population, and the case a frame budget exists
  for. Perf ceilings are set there, not by the overlapped average.

Net: overlap makes the *good* case nearly free already, which reorders the
candidates below — an occlusion/render-aware wedge and a per-peer cap (which
almost never binds when bubbles overlap) beat any attempt to shrink the
overlapped case further.

**Candidates (tactical, in order):**
- **Occlusion/render-aware wedge beyond the core radius.** Align the >25 m
  wedge test with vanilla's own crow rule (`hom_frame` recency / an occlusion
  query against the peer's synced viewpoint) so through-wall NPCs stay at
  schedule rate. Recovers the vanilla behaviour the bubble currently
  over-approximates — pure alignment, no new model.
- **Cap force-crowed NPCs per peer** (K nearest in-wedge, K ≈ 10–15). The
  broadcast's own AMORT_CAP already accepts that not everything updates every
  tick; the sim side can accept the same. Costs nothing when bubbles overlap
  (the cap rarely binds); engages exactly in the split-up worst case.
- **Frame-time-aware bubble.** Scale `XRR_PEER_CROW_RADIUS_SQ` / the wedge
  (or the cap K) by recent host frame time. When the host is at 42 ms/frame,
  peers seeing 100 m of full-rate NPCs is the first luxury to shed; degrade to
  e.g. 50 m + core before anything else stutters. The broadcast side already
  has exactly this shape of adaptive control (`target_period_ms`); the sim
  side has none.
- **Strategic:** this is the co-op-specific reason MT Stage 1 (serial
  Lua/AI cost per NPC tick) matters *more* for the host than for solo — every
  µs shaved per NPC tick is multiplied by the bubble population. Keep the two
  workstreams linked; don't tune the bubble down so far that Stage-1 wins
  become invisible in A/Bs.

**Also note:** the per-frame `xrr_peer_wants_crow` wedge math itself is cheap
(runs only for already-crowed objects in `CObject::UpdateCL` + at schedule
rate otherwise); the cost is the *consequence*, not the test.

## 2. Full object-list scans at 1 Hz — physics & corpse discovery

**Where:** `xrr_physics_sync.cpp:711‑748` (proximity scan inside
`on_host_tick`), `xrr_corpse_sync.cpp:100‑117` (`scan_for_corpses`).

Both walk **all** of `Level().Objects` (`o_count()` can be thousands on a busy
level) once per second. Per object, `is_physics_prop`
(`xrr_physics_sync.cpp:91`) runs up to 4–5 `smart_cast`s (CGameObject,
CEntity, CArtefact, CPhysicObject + shell checks) and `corpse_at`
(`xrr_corpse_sync.cpp:60`) another. That's ~5–10 k `dynamic_cast`s landing in
a single frame every second — a periodic spike on top of an already long
frame, twice (the two scans are independent and unsynchronized).

**Candidates:**
- **Event-driven registries instead of scans.** The codebase already owns the
  right hooks: `xrr_on_object_net_spawn` feeds `m_alive_npcs` for the AI
  broadcast, and `xrr_on_entity_die` exists for deaths. A physics prop becomes
  interesting when its shell activates near a player; a corpse exists exactly
  at `CEntityAlive::Die`. Registering there (plus the existing settled/displaced
  logic) removes both scans entirely. The corpse scan's stated purpose —
  "corpses that existed before a peer joined" — is a join-time one-shot, not a
  1 Hz steady-state job.
- If scans must stay: **merge them into one shared pass** (one walk, one
  classification, two consumers) and **amortize across frames** (cursor over
  the list, ~1/8th per frame) so the spike becomes flat noise.
- Cheap ordering fix inside `is_physics_prop`: the distance check is currently
  *after* the cast chain in the scan loop (`xrr_physics_sync.cpp:726‑728`
  casts first via `is_physics_prop`, then culls). Swap: cull by
  `dist_sq_to_nearest_player` before any `smart_cast`.

## 3. AI broadcast Phase A.5 — per-tick re-classification of every NPC

**Where:** `xrr_ai_broadcast.cpp:968‑1013`.

At up to 60 Hz, for every id in `m_alive_npcs` (~80–100 in a fight):
`net_Find` (970), `smart_cast<CAI_Stalker*>` + `smart_cast<CBaseMonster*>`
(977‑978), `strncmp` on the section name (980), then a per-peer
`relevance_skip`. The casts and the proxy-section test answer a question whose
answer **never changes for the lifetime of the entity**.

**Candidate:** make `m_alive_npcs` a map `host_id → {CCustomMonster* mon,
bool is_stalker}` classified once at insert (`add_alive_npc` /
`backfill_alive_npcs`), validated per tick by pointer-equality with the
`net_Find` result (which must stay — it is the liveness check). Drops ~2
dynamic_casts + 1 strncmp per NPC per tick; at 100 NPCs × 60 Hz that is
~12 k dynamic_casts/s off the hot path for a one-line struct change. The same
trick applies to `m_tracked` in `xrr_physics_sync.cpp:758‑772`, which re-runs
the `is_physics_prop` cast chain per tracked prop per 60 Hz tick (764).

## 4. `xrr_player_sync_poll_equipped` — unthrottled, allocating, every frame

**Where:** `xrr_player_sync.cpp:954`, called unconditionally from the
`m_game_loaded` block (`xrr_net_manager.cpp:716`).

Every frame it builds 6+ `xr_string`s (visual, outfit, helmet, weapon,
detector, torch), runs `resolve_proxy_weapon` + 2–3 `smart_cast`s, then
compares against last-sent. Equipment changes at human speed;
`xrr_player_quickslots_poll` next to it is equally per-frame but at least
allocation-free.

**Candidate:** throttle to 200–300 ms (matches the async slot/ActiveItem race
guard it already contains), and/or compare cheap keys first — object ids
(`witem->object_id()`, slot ids) before building any section strings. Strings
then only materialize on an actual change.

## 5. Torch scan per extracted stalker

**Where:** `xrr_ai_broadcast.cpp:334‑340` (inside `extract_stalker_state`).

Per extracted stalker per tick: linear walk of `inventory().m_all` with a
`smart_cast<CTorch*>` per item. 20 extracted × ~20 items × 60 Hz ≈ 24 k
dynamic_casts/s in the worst case, to read one bool that flips at most twice a
game-day per NPC (sr_light attaches at dusk).

**Candidate:** cache the torch's item id per NPC (in `AiSentState`), resolve
by id, re-scan only on miss (torch attached/detached — rare). Or hook
`CObjectHandler::switch_torch`, which sr_light already drives, to push the
bit instead of polling for it.

## 6. Peerless auto-host still runs sender machinery

**Where:** `is_session_active()` = `m_is_host || connected`
(`xrr_net_manager.h:42`); with MCM auto-host on, a solo player is "in session"
from world entry.

Consequences per tick with zero peers: `poll_equipped` (item 4) full cost,
`xrr_player_sync_tick` (`xrr_player_sync.cpp:539`) samples/serializes actor
state at ~17 Hz and hands it to `send_rpc_all_unreliable` (a no-op loop),
`flush_actor_shots` accumulates and flushes to nobody. The broadcast family is
correctly gated on `has_active_peers()` / `peers().empty()` — the player-sync
family is not.

**Candidate:** gate the PLAYER_* senders (and item 4's poll) on
`has_active_peers()` on the host side. Semantics are safe: there is no
baseline to keep warm for a receiver that doesn't exist, and `send_full` on
join already re-seeds everything.

## 7. `relevance_skip` computed twice per (NPC, peer)

**Where:** `xrr_ai_broadcast.cpp:998‑1009` (eligibility) and `1049‑1058`
(emit; comment admits "recomputed — cheap").

True for AMORT_CAP-bounded Phase C, but Phase A.5 runs it for *every* alive
NPC × peer. Since A.5 already computed due-ness, stash the per-peer skip/due
bits in the `NpcEntry` (u8 mask for ≤8 peers) and let Phase C reuse them. Very
small win; take it while touching item 3, not on its own.

## 8. Inbound queue: per-message alloc + lock

**Where:** `xrr_net_rpc.cpp:318‑326`.

Each GNS message copies into a fresh `xr_vector<u8>` and takes a mutex, on the
poll thread. At current message rates (tens–hundreds/s; AI bulk is one
chunk/peer/tick) this is noise. Only worth touching if a profiler ever shows
it: swap-in double-buffer per pull instead of per-message locking, or a small
fixed pool for the common ≤1200-byte case. Listed for completeness — do not
refactor speculatively (repo rule).

---

## Explicitly audited and fine

- **Delta/LOD machinery** (`compute_delta_mask`, distance bands, view-cone TX
  LOD, scope tier, heartbeats): sender-side rates are capped and adaptive
  (`target_period_ms`), payload fits one MTU chunk per peer per tick by
  static_assert.
- **Dispatch** (`dispatch_pending`): 4 ms budget + deferral, PLAYER_STATE and
  AI_BULK coalesced to last-per-sender. Good.
- **Physics/corpse emit paths**: settle detection, drift keep-alive tiers,
  retire-on-settle for loose loot, per-frame amortized emit cursor — this is
  the post-rework, vanilla-aligned shape and it shows.
- **The tick fan-out in `XrrNetManager::update`** (`xrr_tick_*`): all verified
  to early-exit on empty state (trade, locks, gravi waves, container refresh,
  world items, PDA role/faction ticks are additionally ms-throttled).
- **Lua**: all xrRazom `actor_on_update` handlers are self-throttled (1–1.5 s);
  heavy sync logic already lives in C++ per the repo rule. xrRazom is not a
  meaningful contributor to the 824 callback fires/frame from the Stage-0
  baseline — those are vanilla/mod callbacks, addressed by MT Stage 1.
- **Nameplates/UI**: head-bone cache, atomic MCM flag, no Lua from render
  thread. Fine.
- **Mirror apply (peer side)**: cost proportional to inbound entries, resolves
  via unordered maps. Fine.
- **`xrr_is_mirror_npc` / `xrr_is_player_dummy` in engine hot paths**
  (`ai_stalker.cpp` UpdateCL calls them up to ~6×/frame/stalker): each is a
  singleton fetch + hash lookup — measured shape is fine; if it ever shows up,
  cache once per UpdateCL invocation in a local.

## Implementation plans

Findings 1–7 + the measurement follow-ups below are broken out into
self-contained plans in [`perf/`](perf/00_overview.md) (instrumentation →
bubble control → scan registries → broadcast caches → sender hygiene).

## Measurement follow-ups (do these before optimizing 3–8)

1. **Add Optick/profiler zones to the xrRazom tick pipeline** — one zone per
   child of `XrrNetManager::update` (ai_broadcast, phys, corpse, player_sync,
   dispatch). The Stage-0 baseline captures cannot currently attribute any
   frame time to xrRazom at all; every claim above about µs-vs-ms class should
   be confirmed by one co-op capture.
2. **Capture a co-op Bar baseline** (host + 1 peer, same scenario as
   `baseline_2026-07-03.md`) and diff against the solo baseline. The delta
   between them is, almost entirely, item 1 — that number decides how much
   bubble-budget work is worth.
3. Promote `XRR_PROBE_AI_PERF`-style counters (crow count, eligible count,
   scan µs) into cheap always-on stats readable via console/log at ~0.1 Hz, so
   bubble tuning is observable in normal play, not only in instrumented builds.
