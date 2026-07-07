# 109 — Handoff prompt: review the CalculateBonesThread peer-bones fix, refine the bubble shape

Paste the block below into a fresh session (Fable model recommended for the design
reasoning). Self-contained.

---

## TASK

A co-op regression was just found and fixed: `docs/plans/multithreading/108_upstream_mt_ai_race_candidate_report.md`
§6 and `docs/plans/multithreading/100_peer_bubble_starvation_diagnosis.md` §10 have
the full resolution writeup — read both before anything else. The fix is
user-verified working in-game. This task is **not** to re-diagnose the bug — it's to
critically review the shape of the fix that's currently staged (uncommitted) and
propose a refined version that aligns better with two existing patterns already
proven in this codebase, rather than the ad-hoc flat-sphere shape it shipped with
under time pressure.

You have full read/write access to the repo. Produce a reasoned recommendation and,
if you land on a concrete refinement, a diff — but do **not** commit anything
(uncommitted only; the user builds and tests before any commit, per this repo's
`CLAUDE.md`).

## ROOT ISSUE (for context — already fixed, read for the "why")

`XRay::Engine::CalculateBonesThread` (`src/xrEngine/EngineThreading.cpp:51-119`) is a
brand-new function introduced by upstream's multithreading merge (the whole file is
new; predates xrRazom). Every frame it queries the spatial database for renderable
objects within `fog_distance` of **`Device.vCameraPosition_saved`** — the HOST's own
camera, nothing else — and additionally culls anything off-screen and beyond 250m
(`ViewBase.testSphere_dirty(...)` + `distSq > 62500.f`, lines 84-89). Every object that
survives gets `CalculateBones(TRUE)` — exact, full bone-matrix computation. Anything
outside that radius gets **zero** bone updates this pass, unconditionally, every
frame — no budget, no partial coverage, just excluded.

This has no relationship to camera FOV/aim, no fallback, and (critically) no
peer-awareness anywhere — unlike this codebase's own crow system, which was already
taught about peers years ago. A co-op host with a peer standing far from the host's
own camera left every NPC near that peer with frozen eye/aim bones and stale
IK-driven root motion, regardless of think-rate, crow status, or ALife/scheduler
threading (six separate cadence-based theories were tested and falsified in-game
before this was found — see doc-108's elimination trail if you want the full context,
not required for this task).

Compounding factor, same MT diff: `CCustomMonster::eye_pp_s0()` (`CustomMonster.cpp`)
used to call `V->CalculateBones()` explicitly before reading the AI's own eye-bone
transform; that call was commented out under MT, so the AI's vision system now
depends entirely on `CalculateBonesThread` having already computed fresh bones — no
independent fallback.

## THE FIX AS SHIPPED (uncommitted, in the working tree now)

Three files, still uncommitted — read them directly, this summary is for orientation
only:

1. **`src/xrGame/xrRazom/core/xrr_engine_bridge.h`** — new declaration:
   `u32 xrr_peer_positions(Fvector* out, u32 max_count);`
2. **`src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp`** — implementation, right
   after `xrr_nearest_peer_dist_sq`. Host-only (returns 0 on a peer/solo/peerless
   host — a peer's own local render pass already has its own camera near its
   mirrors). Reuses the existing `mgr->sched_peer_views()` cache, no extra cost.
3. **`src/xrEngine/EngineThreading.cpp`**, `CalculateBonesThread()` — after the
   existing host-camera query, runs one additional `g_SpatialSpace->q_sphere(...)`
   **per active peer**, radius = `IK_CALC_DIST` (100m, `CharacterPhysicsSupport.cpp`),
   **isotropic (a flat sphere, no forward-facing wedge, no core/extended split)**.
   Results are deduped against the host-camera set (`std::unordered_set<void*>` of
   raw `ISpatial*`) and admitted **unconditionally** — no off-screen/distance cull at
   all, since that cull only makes sense relative to the host's own camera.

This works and is user-verified. The open question is whether the *shape* is right.

## WHY THE SHAPE IS WORTH A SECOND LOOK

This codebase already solved an almost-identical problem — "which NPCs deserve
full-fidelity per-frame treatment when the host camera doesn't cover them, extended
to cover active peers" — for the **crow system** (which NPCs get per-frame `UpdateCL`
instead of think-rate-throttled updates). That solution is mature, tuned, and
already proven in production. Read it in full:
`src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp`, the block right before
`xrr_crow_set_rebuild` (search `XRR_PEER_CROW_CORE_SQ`) — roughly lines 600-697.
Vanilla's own analogous mechanism (host-camera-only, the thing the crow system
extends) is `CObject::UpdateCL()` in `src/xrEngine/xr_object.cpp:385-398` —
`CROW_RADIUS` (30m, any angle) + `CROW_RADIUS2` (60m, gated on recent HOM
render-visibility). That vanilla pattern — a tight any-angle **core**, plus a wider
**extended** range gated on some cheaper signal — is itself the shape xrRazom's crow
system generalizes for peers:

- **Core** (`XRR_PEER_CROW_CORE_SQ`, 25m): any angle. Close range, no facing needed.
- **Wedge** (`XRR_PEER_CROW_RADIUS_SQ`, 100m): only within a ~140° forward-facing cone
  from the peer's body yaw (`crow_classify`'s dot-product test against `v.fwd`) —
  "what the peer can plausibly render/care about," not an isotropic bubble.
- **Scope** (`XRR_PEER_SCOPE_CROW_RADIUS_SQ`, 600m): a much narrower ~30° sightline,
  only active while the peer is glassing/scoped — a deliberate long-thin exception for
  a specific gameplay case (sniping/observing).

The shipped `CalculateBonesThread` fix does none of this — it's a single flat 100m
sphere, admitted unconditionally, no wedge, no core/extended split, no scope
awareness. That's not necessarily wrong (bones aren't UpdateCL — the cost/behavior
tradeoffs may differ), but it was written under time pressure chasing a months-long
bug, not designed. It deserves the same scrutiny the crow system already got.

## QUESTIONS TO REASON THROUGH

1. **Should the bones-bubble just piggyback on crow-set membership instead of running
   an independent spatial query?** `xrr_peer_wants_crow_id(id)` already answers "does
   this NPC deserve full-rate treatment for a peer" using the tuned core/wedge/scope
   geometry. A crowed NPC already gets per-frame `UpdateCL` (locomotion); does it not
   also deserve per-frame bones? If yes, the fix could iterate `alive_npcs()` (or the
   crow set directly) and call `CalculateBones(TRUE)` for members already in
   `s_crow_set`, instead of a second geometric query with a *different* shape and
   *different* radius than what decides locomotion fidelity for the same NPC. Weigh
   this against: `CalculateBonesThread` runs on a spatial-DB traversal keyed by
   `ISpatialShared`/`IKinematics*`, not by host-id — check whether there's a cheap
   `net_Find`-equivalent path from a crow-set id to the `ISpatial`/`IKinematics*` this
   function needs, and whether that's actually cheaper/cleaner than the current
   `q_sphere` approach, given this function is not the crow rebuild's caller and runs
   in a different part of the frame.
2. **If it stays a geometric query (not crow-set-driven), should it use the wedge
   shape instead of an isotropic sphere?** A flat sphere costs strictly more (queries
   objects behind the peer that the crow system would never bother making full-rate
   anyway) for no established benefit — bones for an object well outside a peer's
   forward wedge only matter if something *else* still cares (e.g., that object is
   itself in combat with a third party, or crowed via the *host's* own camera
   already, in which case it's already covered by the pass's first query). Determine
   whether an isotropic sphere is deliberate (bones needed even for objects a peer
   isn't facing — e.g., something about to enter view, or peripheral awareness for
   audio/anim continuity) or just what was fastest to write. If the wedge is
   appropriate, reuse `crow_classify`'s exact math (or better, reuse the crow verdict
   itself per Q1) rather than re-deriving it.
3. **Is `IK_CALC_DIST` (100m) even the right radius, semantically?** It was borrowed
   from the *retracted, dead* `OPTIMIZE_CALCULATE_BONES` LOD context
   (`SkeletonRigid.cpp`, currently reverted per the user's own call — check current
   git status, it may or may not still be in the tree depending on what's landed
   since this prompt was written) purely because it was a numerically convenient
   already-declared constant, not because it's the semantically correct radius for
   *this* function. `CalculateBonesThread`'s own host-camera query uses
   `fog_distance` (weather-dependent, typically much larger than 100m) as its radius
   — for genuine host/peer *parity* (what the host's own camera gets, a peer should
   get too), should the peer query also use `fog_distance` instead of a hardcoded
   100m? Reason about the cost tradeoff: `fog_distance` could be 2-4x larger,
   multiplying the peer-side `q_sphere` cost and the resulting `CalculateBones(TRUE)`
   count. Is there a cheaper middle ground (e.g., the crow wedge's 100m is
   deliberately tuned to bound cost — reusing IT, not `IK_CALC_DIST`, might be the
   actually-intentional choice, coincidence aside)?
4. **Does `CalculateBonesThread` have (or need) a per-frame budget?** Currently it
   processes 100% of `spatialsSnapshot` unconditionally every frame (no early exit,
   no count cap) — sorted nearest-first but the sort has no effect on correctness
   today since nothing ever stops early. If a peer-anchored addition (sphere or
   wedge) could push the snapshot size much higher in a busy co-op scene, consider
   whether that matters now or is future risk worth flagging but not necessarily
   fixing today.

## INVESTIGATE: does a "new vanilla mechanism" already handle scoped/focused fights?

Separate from the crow/wedge precedent above — this engine's lineage (X-Ray, via
Anomaly) **used to have real multiplayer** (deathmatch/artifact-hunt/capture-the-artifact
game modes — see `game_cl_mp.cpp`, `game_sv_mp.cpp`, `game_sv_deathmatch.cpp`,
`game_sv_artefacthunt.cpp`, `game_sv_capture_the_artifact.cpp`, still in the tree,
dead-but-compiled per `feedback_anomaly_no_mp` — `IsGameTypeSingle()` is hardcoded
true, but the *code* for multiple simultaneous host-side viewpoints existed and may
still partially work). If vanilla MP ever had to solve "multiple players, each with
their own camera, all needing full-fidelity bones/animation near them" — that's
*exactly* this problem, solved by the engine's original authors, possibly with a
cleaner mechanism than either the crow system or this bones fix. Check:

- Does `Spectator.cpp` (spectator-mode entity switching, `Engine.Sheduler.Register/
  Unregister` calls on `pCurViewEntity`) hint at a per-viewpoint registration pattern
  that predates and might generalize better than a peer-position bubble?
- Do any of the dead MP game modes register multiple `CGameObject`s as
  simultaneous "current view entities," and if so, does `CalculateBonesThread` (or
  its pre-MT ancestor) have any awareness of *multiple* view entities at all, vs.
  the single `Device.vCameraPosition_saved`/`g_pGameLevel->CurrentEntity()` it
  actually uses today?
- If nothing usable turns up, say so plainly — this is a reasonable question to ask
  before designing new peer-awareness from scratch, but it's fine if the answer is
  "vanilla MP never solved bones fidelity this way either, it's a dead end."

## DELIVERABLE

A written recommendation: keep the shipped fix as-is (with reasoning why the simple
shape is actually fine), or a concrete refined design — ideally with a diff against
the current uncommitted `EngineThreading.cpp`/`xrr_mirror_registry.cpp`/
`xrr_engine_bridge.h` state. Cite file:line for every claim, the same standard the
prior investigation docs (100, 108) held themselves to. Do not commit. If you touch
the working tree, leave it in a state the user can build and A/B against what's
there now.

## CONSTRAINTS

User triggers builds (never run `build.ps1`). No commits — this is a design review
that may produce a diff, not a shipped change; the user decides after reading your
reasoning and (if warranted) testing in-game. Read `CLAUDE.md` and
`.claude/memory/MEMORY.md` first, particularly the "align with vanilla, don't
reinvent it" architecture principle in `CLAUDE.md` — this whole task is that
principle applied to a fix that shipped without it.

---

## REVIEW OUTCOME (2026-07-08): keep the isotropic sphere — deliberately; two refinements applied

**Verdict: the flat-sphere shape is CORRECT, not a time-pressure shortcut.** The crow
wedge is the wrong precedent for this pass; the right precedent is CalculateBonesThread's
OWN any-angle component. Full reasoning below, per the handoff's questions. Refinements
applied (uncommitted, awaiting user build/test): (1) radius decoupled from the live
`ik_calc_dist` cvar into a dedicated `XRR_PEER_BONES_RADIUS = 100.f` constant;
(2) peer-admitted snapshot entries now sort by distance-to-the-admitting-peer instead of
a meaningless host-camera distance; (3) block comment rewritten to state the isotropic
rationale and the deliberate scope-tier gap.

### Q1 — piggyback on the crow set? NO
- **Semantic mismatch.** Crow membership answers a *presentation* question — "what can
  the peer render at full rate" — hence the forward wedge (xrr_mirror_registry.cpp:628-654).
  Host-side bones feed *simulation inputs*: the AI's own eye matrix (`eye_pp_s0`'s
  explicit `CalculateBones()` was removed in the MT diff — doc-108 §6), aim bones, IK
  root motion. Those are direction-agnostic: an NPC standing BEHIND the peer, engaging
  it, needs fresh bones exactly as much as one in front. A crow-driven bones pass would
  exclude precisely the worst-case population.
- **The peer's screen never reads host bones.** Pre-MT, bones were a side effect of
  building the render graph for the local camera (`r__dsgraph_build.cpp:442/509`,
  commented-out `pV->CalculateBones(TRUE)`); the peer computes its mirrors' bones
  locally in its own pass. Host-side bones only serve host AI/physics — so the
  "what the peer can see" wedge rationale does not transfer at all.
- **Mechanics.** The crow set is u16-id-keyed; this pass needs `ISpatial*`/`IKinematics*`
  on a worker thread running concurrently with `GameThread`. The spatial DB is the
  thread-sanctioned path (`q_box` takes the `db_lock` SRW guard, ISpatial_q_box.cpp:68);
  an id→`net_Find`→dcast loop would add a worker-thread object-map read with no such
  guard, and would also miss non-NPC kinematics (helicopters, physics-animated objects)
  that the host camera's query naturally includes.

### Q2 — wedge shape? NO, same reason
Vanilla's own shape in this very pass is *frustum → fog_distance* PLUS *any-angle
250 m* (EngineThreading.cpp, the `distSq > 62500.f` cull) — i.e. vanilla itself uses an
isotropic sphere as the AI-serving component for off-screen objects. The peer addition
mirrors that component. Since there is no peer frustum whose contents depend on host
bones (see Q1), only the sphere component transfers. The shipped 100 m isotropic sphere
is strictly SMALLER than the 250 m any-angle allowance the host camera gets.

### Q3 — radius: 100 m is right, but IK_CALC_DIST was the wrong constant
- `IK_CALC_DIST` is not a constant: it's the live console cvar `ik_calc_dist`, clamped
  [50,150] (console_commands.cpp:3265), whose home semantics are the render IK/bones
  LOD (CharacterPhysicsSupport.cpp:53; dead `OPTIMIZE_CALCULATE_BONES` block in
  SkeletonRigid.cpp). After 2ba460f3a dropped the SkeletonRigid peer exemption, this fix
  was its ONLY live consumer — a user retuning ik_calc_dist to 50 for IK reasons would
  silently shrink the co-op bones bubble and partially resurrect the doc-100/108 bug.
  → replaced with `XRR_PEER_BONES_RADIUS = 100.f` (file-local, EngineThreading.cpp).
- 100 m is the principled value, coincidence aside: it equals the crow system's tuned
  reach (`XRR_PEER_CROW_RADIUS`), making the bones bubble a superset of the crow
  core∪wedge — the invariant "everything forced to per-frame UpdateCL also gets
  per-frame bones," whose absence WAS the bug. Beyond 100 m the think ladder is at
  3–1.6 Hz and nothing runs per-frame, so stale-ish bones there are proportionate.
- NOT fog_distance: that's the host's in-frustum radius; frustum logic doesn't transfer
  (Q1/Q2). Full parity ceiling = vanilla's 250 m any-angle (6.25× the query area, far
  bubble can hold ~60 NPCs × CalculateBones(TRUE)/frame) — documented in the code
  comment as the escalation path if long-range symptoms surface, not paid up front.
- **Known deliberate gap:** the crow SCOPE tier (600 m × ~30° while glassing,
  xrr_mirror_registry.cpp:653-654) can force-crow NPCs beyond 100 m whose host-side
  root motion then integrates on stale bones — the anim-vs-translation mismatch could
  in principle re-show through a scope. Documented in the code; extend only on in-game
  evidence (no-bandaid rule).

### Q4 — budget: none needed today; sort key fixed for the future
The pass processes 100% of the snapshot with no early exit; the host query is already
unbounded (frustum→fog + 250 m sphere), and the peer addition is bounded (≤8 peers ×
100 m, deduped). The one latent hazard: peer-admitted entries previously sorted by
host-camera distSq — huge values, so any future nearest-first budget cap would starve
them first, silently reintroducing the bug. Fixed: they now sort by distance to the
admitting peer.

### Q5 — vanilla MP precedent: DEAD END (verified)
Explored via subagent with citations: the view entity is a single slot
(`IGame_Level.cpp:266`, `pCurrentEntity = pCurrentViewEntity = O`); Spectator's
`Engine.Sheduler.Register(obj, TRUE)` (Spectator.cpp:358-361) promotes ONE entity to
real-time scheduling (`ItemsRT`, xrSheduler.cpp:84-98) — a think-rate mechanism, not
bones, and singular; the dead MP modes time-share that one slot
(game_sv_deathmatch.cpp:642-672 `SM_SwitchOnPlayer`). Classic MP never solved
multi-viewpoint bones because each client rendered its own world and the server never
ran the (render-driven) continuous bones path at all. Nothing reusable.

### Correctness notes on the staged code (verified during review)
- `xrr_peer_spatials` not cleared between q_sphere calls is SAFE: `q_box` clears the
  output vector internally (ISpatial_q_box.cpp:72); upstream's own pre-clear at the
  host call site is redundant style.
- Dedup set is built from POST-filter host snapshot entries, so host-CULLED spatials
  (off-frustum, >250 m) are correctly re-admittable by the peer query — the whole point.
- Threading: `sched_peer_views` is refreshed main-thread in `XrrNetManager::update`
  (xrr_net_manager.cpp:770) inside FrameMove (device.cpp:394), before the worker
  dispatch at device.cpp:476 — same doc-94 ordering invariant the existing worker
  readers (`shedule_Scale` via GameThread) already rely on.

### ADDENDUM (2026-07-08, same session): scope-tier gap CLOSED per user call

User: ">250 m scoped fights are common in STALKER" — the deliberate gap above is
promoted to a fix. The host already gets long-range bones for free through the
frustum branch (a scoped host's zoomed FOV puts distant targets in-frustum →
full bones out to fog_distance); the peer now gets the analog:

- Bridge: `xrr_peer_positions` → `xrr_peer_anchors` (`XrrPeerAnchor { pos, fwd,
  scoped }`, mirroring `PeerView` field-for-field; xrr_engine_bridge.h +
  xrr_mirror_registry.cpp).
- CalculateBonesThread: while a peer is scoped (and its facing is known), the
  gather radius extends to `min(600 m, fog_distance)` and admission beyond the
  100 m near sphere requires the ~30° forward sightline — the exact
  `crow_classify` cone math and the exact crow scope-tier constants
  (`XRR_PEER_SCOPE_BONES_RADIUS = 600`, `COS2 = 0.933`; keep in sync with
  `XRR_PEER_SCOPE_CROW_*`, xrr_mirror_registry.cpp:653-654). fog cap mirrors the
  host branch's fog_distance bound. Non-scoped peers: unchanged near sphere only.
- Dedup semantics adjusted: `s_xrr_seen` insertion now happens on ADMISSION, not
  on first touch — a spatial rejected by one peer's wedge stays admittable by
  another peer's sphere.
- Minor behavior delta vs the user-verified build: the near tier is now a true
  100 m sphere test (`d_sq < 100²`) instead of implicitly admitting q_sphere's
  whole 100 m BOX (corners to ~173 m). The crow envelope uses true distance
  ≤ 100 m, so the bones ⊇ crow invariant is exactly preserved; the shaved box
  corners were never load-bearing. Flagged for the in-game A/B.
