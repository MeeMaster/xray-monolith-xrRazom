# Stage 4 — Parallel perception (Feel/Vision MT) — OPTIONAL

Status: not started. Blocked by: Stage 3 stable + Stage-0/1 data showing
perception is a top remaining cost. May reasonably never run.
Risk: high — this crosses from "render-side" into AI-adjacent lifetime
territory; it is where upstream's crash-fix trail is thickest.
Co-op: force-off in sessions, no exceptions, at least initially.

## Objective

Move `Exec_Visibility` → `Feel::Vision` raycast work (NPC × objects-in-FOV,
feasibility §4.2) onto worker threads: per-thread `CDB::COLLIDER` + result
scratch against the immutable `CDB::MODEL` (the Unity-RaycastCommand shape,
feasibility §5.3/§7). The Lua decision tick stays serial — this is the
read-parallel / write-serial "Tier 1" shape from the luajit doc §4.

## Why this is the risk cliff

Upstream's changelog around exactly this feature: `CObject::net_Destroy` and
`cNameVisual_set` made to **wait** for in-flight feel-vision;
`CVisualMemoryManager::visible_object` nullptr guards; agent-manager evaluator
null derefs; `combat_members()` thread-safety. Object lifetime vs in-flight
perception is the whole game here. Additionally, xrRazom hooks
`CGameObject::net_Spawn` / `CEntityAlive::Die` and mirrors/proxies are
`CAI_Stalker`-backed — perception workers will see them (see Spike 4.3).

## Spikes

### Spike 4.1 — Port upstream Feel/Vision MT, fixes included

Same method as Stage 3: full fix-trail port, upstream hashes recorded,
cvar-gated. Per-thread collider + results; job fan-out per NPC (or per
NPC-batch); join before any consumer reads `memory().update` outputs.
Upstream reference (2026-07-03 recon): their final state deletes
`CObjectSpace`'s shared collider state outright and moves `ISpatial` to
`intrusive_ptr` lifetime management — port *that* shape, not an intermediate
locked variant (see Stage 3 recon notes for the diff recipe).

### Spike 4.2 — Lifetime protocol

Choose and document ONE rule, engine-wide: either (a) upstream's "destroy
waits for in-flight perception" barriers, or (b) an epoch/deferred-destroy
queue (destroy requests during the parallel window are queued and applied at
the serial sync point — matches upstream's `destroy_queue` deferral). Prefer
(b): fewer scattered wait sites, one auditable choke point.

### Spike 4.3 — xrRazom interaction audit (uses Spike 2.4 table)

- Mirror NPCs and player proxies are perception *subjects and objects*. Verify
  perception workers only read engine-owned state on them, never
  xrRazom-registry state.
- The mirror-destroy path (host-driven via RPC) must go through the Spike-4.2
  lifetime protocol like any other destroy.
- Confirm no xrRazom Lua callback fires from a worker (callbacks must be
  deferred to the serial phase).

### Spike 4.4 — (Stretch) frozen perception snapshots

The luajit doc §4 "honest limit": the Lua tick re-queries live cross-NPC state
mid-tick. Full read-phase purity would freeze each NPC's perception/threat
inputs into a per-NPC snapshot consumed by the serial tick. This is bounded
but real work and only pays if Spike 4.1 shows contention/guard overhead
eating the win. Keep as a stretch spike with its own go/no-go.

## Exit review

Measured perception-fraction reduction in the choke scene; zero
lifetime-crash reports over an extended soak (this stage's soak must include
heavy spawn/despawn churn — emissions, level transitions, warfare captures).
Decide whether the co-op force-off can ever be relaxed: only after a dedicated
determinism argument (perception outputs feed AI decisions the host streams to
peers — ordering differences must be shown not to reach the wire).
