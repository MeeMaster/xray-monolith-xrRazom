# Plan 4 — Broadcast hot-path caches

Status: **A–D implemented 2026-07-04 (uncommitted, awaiting live session)**.
A: `m_alive_npcs` → `xr_hash_map<u32, NpcClass>` with pointer-equality
revalidation (uid caching skipped — one lookup, not worth the lifecycle
coupling). B: torch item-id cache in `AiSentState` (empty-cache rescan every
HEARTBEAT_TICKS ≈ 2.5 s). C: `due_mask`/`geom_mask` (u32) carried from Phase
A.5 to Phase C. D: `PhysSyncEntry.obj/psh` cache, dynamic shell checks kept
per-tick.
Gate: Plan 1 zones show `xrr: ai bcast` self-time worth chasing (expect
low-ms/tick at 100 NPCs; if it's < ~0.2 ms even in the split capture, do only
item A — it's also a Plan-2 enabler — and close the rest).

## Goal

Remove repeated per-tick re-derivation of facts that never change for an
entity's lifetime: RTTI classification, proxy-section test, torch item
lookup, and the duplicated relevance computation. No behaviour change, no
wire change, no cvar needed (pure refactor).

## Evidence / why

Audit items 3, 5, 7 (+ the physics twin of item 3).

- `xrr_ai_broadcast.cpp:968‑1013` (Phase A.5, up to 60 Hz × ~all alive NPCs):
  `net_Find` (:970) → `smart_cast<CAI_Stalker*>` + `smart_cast<CBaseMonster*>`
  (:977‑978) → `strncmp("stalker_xrr_proxy")` (:980). Classification and
  proxy-ness are immutable per entity; ~12 k dynamic_casts/s at 100 NPCs.
- `xrr_ai_broadcast.cpp:334‑340`: per extracted stalker per tick, linear walk
  of `inventory().m_all` with `smart_cast<CTorch*>` per item, to read a bool
  that changes ~twice a game-day.
- `xrr_ai_broadcast.cpp:996‑1009` vs `1049‑1058`: `relevance_skip` computed
  in Phase A.5 for eligibility, recomputed in Phase C for emission.
- Physics twin: `xrr_physics_sync.cpp:758‑772` re-runs the `is_physics_prop`
  cast chain per tracked prop per 60 Hz tick (:764).

## Design

### A. Classification cache in the alive-NPC registry

Replace `std::unordered_set<u32> m_alive_npcs` (`xrr_ai_broadcast.h:165`)
with:

```cpp
struct NpcClass {
    CCustomMonster* mon = nullptr;  // validated per tick, see below
    bool is_stalker = false;
    bool is_proxy   = false;        // strncmp done once
    bool classified = false;
};
xr_hash_map<u32, NpcClass> m_alive_npcs;
```

Per-tick loop becomes: `net_Find(id)` (KEPT — it is the liveness check) →
if `!classified` OR `obj != mon` (id recycled / object recreated):
classify once (2 smart_casts + strncmp), store; else use cached fields.
Pointer equality against the fresh `net_Find` result is the safety invariant
— the cached pointer is never dereferenced unless it equals a
currently-live lookup.

Touch points: `add_alive_npc`, `backfill_alive_npcs`, `prune_entity`,
`reset`, the A.5 loop. `xrr_uid_for_host_id` per-entity lookup (:1046) can
also move into `NpcClass` (uid is minted once) — one hash lookup saved per
emitted entity.

This map is also what Plan 2 Stage A iterates to build the crow set — land A
before or with that stage.

### B. Torch item cache

Add to `AiSentState` (`xrr_ai_broadcast.h:92`):
`u16 torch_item_id = 0; u32 torch_rescan_tick = 0;`

`extract_stalker_state` torch logic becomes:
- `torch_item_id != 0`: resolve by `net_Find(torch_item_id)`; if it's still a
  `CTorch*` owned by this NPC → read `torch_active()`; else clear the id.
- `torch_item_id == 0`: rescan `m_all` only when
  `m_tick - torch_rescan_tick >= HEARTBEAT_TICKS` (~2 s) — covers sr_light
  attaching a torch at dusk with ≤2 s latency, vs the current same-tick
  latency. AI_TORCH is a cosmetic light-cone bit; 2 s is acceptable (note it
  in the commit message).

### C. Reuse Phase A.5 relevance in Phase C

Extend `NpcEntry` (the local A.5 struct, :961) with a small per-peer result:
`u8 due_mask` (bit i = due for `tx[i]`; assert `tx.size() <= 8`, we support
far fewer peers) + `u8 geom_mask`. Phase C consumes the masks instead of
recomputing `relevance_skip`. Note: Phase C currently re-reads
`pprev->last_sent_tick` at emission time; since nothing mutates it between
A.5 and C in the same tick, the A.5 verdict is still valid — assert-guard
with a debug check the first build.

### D. Physics tracked-walk cache

In `PhysSyncEntry` (m_tracked value): cache `CObject* obj` +
`CPhysicsShellHolder* psh`, validated per tick by pointer equality with
`net_Find(id)` (same invariant as A). On mismatch → re-run
`is_physics_prop` chain once, refresh cache. Erase path unchanged.

## Steps

1. A, then C (same file, C depends on A's loop shape). 2. B. 3. D.
   Each its own commit; no cvars.
2. Stan: build + the standard co-op Bar A/B after each pair; primarily a
   correctness soak (this plan's win is µs — confirm via `xrr: ai bcast`
   zone delta, don't expect visible FPS).

## Validation

- Behaviour identical checklist: mirrors animate/move/aim as before; NPC
  torches still light at night (≤2 s latency accepted); weapon-change +
  planner edges still fire once (edge baselines untouched); no
  `[xrRazom]` warning regressions.
- `bcast_scan_us` counter (Plan 1) before/after — expect a clear drop in the
  split capture.
- Recycled-id safety: kill + release NPCs so ids recycle (spawn churn),
  verify no misclassification (the pointer-equality check is the guard; add
  a one-shot debug Msg on reclassification to observe it firing).

## Risks / rollback

- Dangling-pointer class of bugs — mitigated by the "never dereference
  without pointer-equality to a live net_Find" invariant, used consistently
  in all four items. Review each dereference site against it.
- C's masks go stale if someone later adds mid-tick mutation of
  `last_sent_tick` between phases — leave a comment at both sites.
- Rollback: each item is one commit, independently revertible.

## Done when

All four landed, soak clean, `bcast_scan_us` delta recorded below.

## Results

*(fill after A/B)*
