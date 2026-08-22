# Plan 2 — Peer sim bubble control

> **FINAL STATUS (recorded 2026-08-18):** Stage A (the per-frame wedge crow
> set) is the only survivor and is live. Stages B (`xrr_crow_cap`) and C
> (`xrr_crow_occl`) were A/B'd and **REMOVED the same day they were built**
> (`174251e52`, 2026-07-04): the crow lever is second-order — UpdateCL is a
> small slice next to NPC think. Neither cvar exists in the codebase. The
> status lines below describe the pre-removal state; they misled two later
> docs (80, 81 — both since corrected), so trust this note over them.

Status: **Stages A+B implemented 2026-07-04 (uncommitted, awaiting live
session)**. A: per-frame crow set in `xrr_mirror_registry.cpp`
(`xrr_crow_set_rebuild`, id-based `xrr_peer_wants_crow_id` at all three
engine call sites; player dummies always members). B: console cvar
`xrr_crow_cap` (0 = off, default) — cap applies ONLY to normal-wedge
candidates; core sphere and the scoped sightline are exempt (long-range
300 m+ scoped combat never degrades — per Stan 2026-07-04). Note vs.
original text below: scoped candidates are fully exempt, not counted
against K.

**Stage C implemented 2026-07-04 (uncommitted)** behind `xrr_crow_occl`
(0 = off, default). Uses the AI-vision transparency ray (verified against
`feel_vision_callback` / `ray_query_callback` / HUD `pick_trace_callback` —
per-hit `fVisTransparencyFactor` accumulation, threshold 0.25 matching
stalker-vision defaults), `rqtStatic`, 8 rays/frame budget, 500 ms TTL +
700 ms leave-grace per (peer-hid, npc-id) cache, never-under-simulate-first.
Counters: `crow=N(-M occl)` + `occl_rays` in `[xrr-stats]`. Stage D
(adaptive) not started.
Gate: Plan 1 co-op baseline exists and shows a measurable co-op host delta
attributable to bubble population (`crow_forced` / `sched_bubble_npcs`
counters correlate with frame-time increase). If the split/turning capture
shows < ~1 ms delta, stop after Stage A and close this plan.

## Goal

Bound the host frame cost of the peer simulation bubbles (force-crow +
schedule bubble) without visibly degrading what peers see. Overlapped-bubble
play should cost exactly what it costs today (near-free marginal); the
split-up / turning cases get a budget instead of an open loop.

## Evidence / why

Audit item 1. Mechanism: `xrr_peer_wants_crow`
(`xrr_mirror_registry.cpp:640`) forces full-framerate `UpdateCL` for NPCs in
a 25 m core / 100 m × ~140° wedge (600 m × 30° scoped) around every peer;
`xrr_nearest_peer_dist_sq` (`:582`) pulls `shedule_Scale` toward near-camera
think rates (`CustomMonster.cpp:337‑352`, `Weapon.cpp:1241‑1257`,
`ai_stalker.cpp:1761‑1769`). Stage-0 shows NPC think cost is the frame
(perception 35 % / Lua 30 % / planner 23 %) and the scheduler is saturated —
the bubble multiplies the population paying that cost. Known symptom: peer
*turning* moved host FPS (origin of `XRR_PROBE_AI_PERF`).

Overlap analysis (audit item 1): `shedule_Scale` and the core sphere collapse
under overlap; the wedge does NOT (facing-dependent, occlusion-blind — vanilla
only crows 30–100 m NPCs that were recently rendered, `xr_object.cpp:374‑386`
`hom_frame` check, while our wedge crows through walls). Worst case is
split-up peers: ~2× near-rate population.

## Design — four stages, each independently shippable

All stages sit entirely in xrRazom code (`xrr_mirror_registry.cpp`,
`xrr_net_manager.{h,cpp}`); engine call sites don't change (Stage A changes
their callee's implementation only). One cvar per stage, defaults preserving
current behaviour until A/B'd.

### Stage A — precompute the crow set (pure refactor + enabler)

Today `xrr_peer_wants_crow(pos)` is a *pull* test: every caller redoes the
peer loop + wedge math, and there is no global view of "how many NPCs are we
force-crowing". Invert it:

- In `refresh_sched_peer_views()` (`xrr_net_manager.cpp:531`, already per
  frame, host-only): after refreshing `PeerView`s, walk
  `m_ai_broadcast`'s alive-NPC registry (id → position via the Plan-4
  classification cache, or `net_Find` until Plan 4 lands), run the wedge test
  once per NPC, and fill `std::unordered_set<u16> m_crow_set` (+ the
  `crow_forced` counter = set size).
- `xrr_peer_wants_crow(const Fvector&)` remains for position-only callers,
  but add `xrr_peer_wants_crow_id(u16 id)` = O(1) membership; switch the
  three engine call sites to the id variant (`CustomMonster::AlwaysTheCrow`
  passes `ID()`, `CAI_Stalker` likewise, `CWeapon` passes owner id).
- Weapons: no separate set — the owner's membership answers for the weapon
  (that is already the semantic at `Weapon.cpp:1235‑1237`).

Net effect: identical behaviour, one wedge pass per frame instead of one per
crowed object, and — the point — a single place where a cap/budget can act.

### Stage B — per-peer cap K (cvar `xrr_crow_cap`, default 0 = off)

When filling `m_crow_set`, collect per-peer candidates with their `d_sq`;
if a peer's in-wedge count exceeds K (start K = 12), keep the K nearest.
Core-sphere (25 m) NPCs are always kept and don't count against K — melee
range must never degrade. Scoped-wedge candidates count against the same K
(a scoped sightline holds few NPCs anyway).

NPCs dropped by the cap are NOT frozen: they keep vanilla crow rules and the
broadcast keeps streaming them at their band rate (the TX side is untouched);
they just integrate at schedule rate — exactly what vanilla does for
off-frustum NPCs near the *host*.

### Stage C — occlusion/render-aware wedge (cvar `xrr_crow_occlusion`)

Goal: stop force-crowing through walls, aligning with vanilla's
"rendered → crow" rule. The host cannot reuse `hom_frame` (that is host-view
recency), so use an amortized ray budget.

**Ray semantics — decided 2026-07-04:** vanilla's crow rule never mis-culls
the fence/grating case because HOM occluders are designer-authored solids
only (fences/glass/bushes are not occluders). A raw `rqtStatic` RayTest would
test COLLISION geometry — fences included — and wrongly drop a
visible-through-fence NPC to schedule rate. Use the AI-VISION ray instead:
the material-transparency-weighted query stalker perception already uses
(SGameMtl transparency accumulates along the ray until an opacity threshold),
which answers "can the peer see this NPC" with vanilla-equivalent semantics
from an arbitrary viewpoint. Same question, same engine primitive — align,
don't reinvent.

- Only candidates in the 25–100 m wedge band are tested (core sphere and
  scoped sightline exempt).
- Per frame, up to N vision rays (start N = 8), round-robin over candidates,
  peer eye → NPC chest; result cached per (peer, npc) with a ~500 ms TTL and
  a leave-grace like the TX cone's (`XRR_CONE_LEAVE_GRACE_TICKS`) so brief
  door-frame occlusion doesn't strobe the crow state.
- Untested-yet candidates default to visible (never under-simulate first).
- Budget accounting: N rays ≈ tens of µs — verify with the Plan-1 zone.

Interaction with Stage B: occlusion filters candidates *before* the cap, so K
slots go to NPCs the peer can actually see.

### Stage D — frame-time feedback (cvar `xrr_bubble_adaptive`)

Rolling average of host frame ms (e.g. 30-frame EMA of `Device.dwTimeDelta`).
Two thresholds (start: 25 ms engage, 20 ms release, hysteresis mandatory):

- over budget → step K down (min 6) and shrink the wedge radius one notch
  (100 m → 70 m → 50 m); under budget → step back up, slowly (seconds, not
  frames).
- `shedule_Scale` bubble: do NOT touch. It's already overlap-free and its
  effect (think cadence) degrades gracefully via the scheduler itself; the
  broadcast's own `target_period_ms` already adapts the wire side.

Mirror of the design that already exists on the TX side — this closes the
loop on the sim side.

## Steps

1. Stage A refactor + counter. A/B: behaviour-identical run (crow counter
   equal before/after within noise; host FPS unchanged).
2. Stage B behind cvar. A/B in the split/turning scenario: host frame time
   vs `crow_forced`, peer-side visual check (NPC motion at 50–100 m in
   peripheral view — the affected set — must not visibly stutter; the
   TX stream still delivers band-rate updates, mirrors interpolate via NET
   deque as for any schedule-rate NPC).
3. Stage C behind cvar. A/B in Bar interior: `crow_forced` should drop
   markedly indoors with no visible change for the peer (occluded NPCs were
   invisible to the peer by construction).
4. Stage D behind cvar, only after B (and C if kept) have stable numbers.
5. Each stage: Stan in-game test → commit separately.

## Validation metrics

From Plan 1: `crow_forced`, `sched_bubble_npcs`, host frame mean/p99 in the
three canonical captures. Peer-side acceptance: subjective smoothness check
at 25 m / 60 m / 100 m in-wedge NPCs, plus no new `[xrRazom]` warnings.

## Risks / rollback

- Stage A: behaviour must be provably identical — the set is refreshed in the
  same frame phase the old per-call test read (`refresh_sched_peer_views` runs
  before the broadcast block in `update()`; `AlwaysTheCrow` is consumed later
  the same frame in `UpdateCL`). One-frame staleness of peer *facing* was
  already true (PeerView cache). Rollback: keep position-variant fallback.
- Stage B/C: visible peer-side stutter if K/N too aggressive → cvars allow
  in-field tuning; defaults conservative.
- Stage C: `RayTest` cost itself — bounded by N; measure before raising N.
- Stage D: oscillation → hysteresis + slow-up/fast-down stepping; if it still
  hunts, freeze K changes to once per 2 s.

## Done when

Split/turning co-op capture shows host frame-time delta vs solo reduced to
near the overlapped-case delta, with peer-side acceptance passed; cvar
defaults flipped ON; results recorded below.

## Results

*(fill per stage)*
