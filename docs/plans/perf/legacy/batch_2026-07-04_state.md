# Perf batch 2026-07-04 — current state & decisions

Companion: [`batch_2026-07-04_test_plan.md`](batch_2026-07-04_test_plan.md).
Everything below is **UNCOMMITTED** in the working tree, awaiting the friend
co-op session (2026-07-05). Branch state: NOT `develop-mt`; the MT Stage-1
work is stashed — this batch is the only uncommitted change set.

## What exists

- Audit: [`../xrr_perf_audit.md`](../xrr_perf_audit.md) (findings 1–8 + overlap
  analysis folded into item 1).
- Plans: [`00_overview.md`](00_overview.md) ladder; statuses updated per file.
- This batch implements: Plan 1 §B (counters), Plan 2 Stages A+B+C, Plan 3
  step B + MISSED soak, Plan 4 A–D, Plan 5 (with deviations). Not
  implemented: Plan 2 Stage D (adaptive), Plan 3 corpse demotion (gated on
  soak), Plan 1 §A/§C (Optick zones/captures — deferred, see decision 1).

## Change inventory

| Area | Files | Change |
|---|---|---|
| Counters | `core/xrr_perf_stats.h` (NEW) | `[xrr-stats]` line every 10 s in-session; volume counters, contention-immune |
| Crow set (2A) | `mirror/xrr_mirror_registry.cpp`, `core/xrr_engine_bridge.h`, `net/xrr_net_manager.{h,cpp}` | per-frame `xrr_crow_set_rebuild()` from PeerViews × broadcast NPC registry; `PeerView.hid` added |
| Engine call sites (2A) | `CustomMonster.cpp`, `ai/stalker/ai_stalker.cpp`, `Weapon.cpp` | `xrr_peer_wants_crow(pos)` → `xrr_peer_wants_crow_id(id)` (weapon: owner id); sched-bubble counter hit |
| Cap (2B) | same + `console_commands.cpp` | `xrr_crow_cap` (0–64, default 0): K nearest per peer, NORMAL wedge only |
| Occlusion (2C) | same | `xrr_crow_occl` (0/1, default 0): AI-vision transparency ray, 8 rays/frame, 500 ms TTL + 700 ms grace |
| Phys scan (3B) | `sync/xrr_physics_sync.{h,cpp}` | distance-first test order; amortized cursor (chunk per 60 Hz tick, full pass <0.8 s); tele-grab poll keeps 1 Hz |
| Corpse soak (3A.1) | `sync/xrr_corpse_sync.{h,cpp}` | `[xrr-corpse-scan] MISSED` past 60 s backfill window; cull re-adds excluded via `m_culled` |
| Class cache (4A) | `ai/xrr_ai_broadcast.{h,cpp}` | `m_alive_npcs` → `xr_hash_map<u32, NpcClass>`; smart_casts + proxy strncmp once per lifetime |
| Torch cache (4B) | same | torch item-id in `AiSentState`; empty-cache rescan every ~2.5 s |
| Relevance reuse (4C) | same | `due_mask`/`geom_mask` (u32) carried Phase A.5 → C; probe `XRR_PROBE_AI_PERF` deleted (superseded by counters) |
| Phys tracked cache (4D) | `sync/xrr_physics_sync.{h,cpp}` | `PhysSyncEntry.obj/psh`; cast chain only on pointer change; shell checks stay per-tick |
| Equip throttle (5) | `player/xrr_player_sync.{h,cpp}` | `poll_equipped` at 4 Hz (250 ms) |
| Peerless gating (5) | `net/xrr_net_manager.cpp` | host-side `poll_equipped` + `xrr_player_sync_tick` skipped with zero peers |
| Dispatch counters | `net/xrr_net_rpc.cpp` | msgs/deferred into stats |

## Decisions log (with rationale)

1. **Feel-first validation, Optick ladder deferred** (Stan, 2026-07-04).
   Per-stage `.opt` captures cost too much time; tomorrow's REAL remote peer
   also sidesteps the Sandboxie same-machine contention confound entirely.
   Wall-time claims → within-session cvar toggles; volume claims → counters.
2. **Cap exempts core sphere AND scoped sightline** (Stan). Players see far;
   300 m+ scoped combat happens and the zoomed cone differs (`XRR_SCOPE_*`
   600 m × ~30°). Capping only the wide unzoomed 100 m wedge can't degrade
   melee or scoped long-range.
3. **Occlusion uses the AI-vision transparency ray, not raw static RayTest.**
   Vanilla's crow rule is render-side (HOM occluders = designer solids only),
   so fences/gratings/glass never occlude in vanilla. Raw collision rays would
   treat fences as walls. The vision ray (per-hit `fVisTransparencyFactor`
   accumulation, threshold 0.25 = stalker-vision default order) answers with
   vanilla-equivalent semantics from the peer's viewpoint. Verified against
   `feel_vision_callback`, `ray_query_callback`, `pick_trace_callback`.
4. **Player dummies always in the crow set.** A peer's own proxy sits at that
   peer's position (< core radius), so the old position test always crowed
   dummies; membership preserves that (proxy locomotion + prop contacts).
5. **Dead NPCs no longer crowed** (registry prunes on death; old position
   test also matched corpses). Deliberate: corpse visuals are CORPSE_POSE
   playback driven by ODE state, not UpdateCL.
6. **`flush_actor_shots` NOT peerless-gated.** The flush clears the shell
   accumulator; skipping it would bank shells and burst-replay them on the
   first peer join. Peerless cost is a no-op fanout.
7. **Cheap-key-first compare in `poll_equipped` skipped.** The 250 ms
   throttle alone cuts cost 15×; a key pre-pass risks missing a send trigger
   for marginal gain (simplicity-first).
8. **uid caching in NpcClass skipped.** One hash lookup per emitted entity;
   not worth coupling to the uid release lifecycle.
9. **Corpse scan kept at 1 Hz** (already distance-first-cheap); only
   instrumented. Demotion to join/transition one-shots happens after a clean
   MISSED soak — do not skip the soak.
10. **Pointer-safety invariant (all Plan-4/2 caches):** never dereference a
    cached `CObject*`/derived pointer without pointer-equality against a
    fresh `net_Find` in the same tick.
11. **Torch attach latency ≤ ~2.5 s accepted** (empty-cache rescan every
    HEARTBEAT_TICKS): AI_TORCH is a cosmetic light cone; wire heartbeat
    self-heals.
12. **Behaviour parity when cvars are 0**: crow set with cap+occl off is
    exactly the population the old per-call test answered true for (verbatim
    geometry in `crow_classify`), modulo decisions 4–5.

## Cvars

| Cvar | Range | Default | Effect |
|---|---|---|---|
| `xrr_crow_cap` | 0–64 | 0 (off) | K nearest normal-wedge crows per peer |
| `xrr_crow_occl` | 0/1 | 0 (off) | occlusion-aware normal wedge (vision ray) |

## Commit strategy (after in-game verification only)

Separate commits, conventional `type(xrRazom): subject` style, in this order:
counters+soak → plan 5 → plan 4 → plan 3B → plan 2A (behaviour-identical
refactor) → plan 2B cap → plan 2C occl. Sandbox-mount staging hazards apply
(stale blobs after Windows-side edits — verify staged tails, stage explicit
paths only, never `git add -A`).

## Open items

- Stage D (frame-time adaptive K/radius) — after cap/occl numbers exist.
- Corpse scan demotion — after clean MISSED soak (a full campaign session).
- Optick zones + formal captures — only if session results surprise.
- Plan gates in 20/30/40 reference Plan-1 captures; re-read them as
  "session counters" until/unless captures happen.
