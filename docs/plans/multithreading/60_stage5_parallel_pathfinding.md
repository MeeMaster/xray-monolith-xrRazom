# Stage 5 — Parallel pathfinding (per-thread graph engines) — OPTIONAL

Status: not started. Blocked by: Stage 4 + Stage-0 evidence that A\* rebuild
spikes are a real, remaining frame-time problem (they are *spiky*, not
average-heavy — the histogram from Spike 0.2 arbitrates).
Risk: high (load-bearing subsystem, no upstream reference — nobody has done
this in any X-Ray fork; feasibility §6 table).
Co-op: force-off in sessions initially.

## Objective

Remove the global A\* serialization: one `CGraphEngine` with one open/closed
list, explicitly non-reentrant
(`THROW2(!m_search_started, "Recursive graph engine usage is not allowed!")`,
`a_star_inline.h:92`), invoked inline+blocking from NPC movement updates
(feasibility §5.2). The underlying game/level graphs are read-only after load
and shareable — the scratch state is what must be per-thread.

## Design shape (decide in Spike 5.1)

Two viable models, in ascending ambition:

- **A. Per-thread engine instances, still synchronous.** N `CGraphEngine`
  instances (own vertex allocator, visited marks, priority queue) in
  thread-local or pooled form; a search runs on whichever worker picks it up;
  the caller still blocks. Removes the non-reentrancy wall; parallelism comes
  from multiple NPCs pathing in the same frame window (e.g. fan-out from the
  Stage-4 job pool). Bounded, well-understood ("navmesh + per-agent scratch"
  pattern).
- **B. Async path requests.** Queue request → worker solves → NPC consumes the
  result on a later tick ("path pending" state). Bigger win (removes the
  inline *spike* from the frame entirely) but changes AI timing semantics —
  movement code must tolerate a frame or two of latency. Timing change =
  behaviour change = harder vanilla-parity story and a determinism question
  for co-op.

Recommendation: prove A first; consider B only with profiled justification,
since B is where behavioural risk lives.

## Spikes

### Spike 5.1 — Scratch-state inventory (partially pre-answered, 2026-07-03)

Verified so far: `CGraphEngine` is cleanly instance-encapsulated — all scratch
lives in per-instance heap-allocated algorithms (`m_algorithm`,
`m_solver_algorithm`, `m_string_algorithm`; `graph_engine_inline.h:11`), no
`static` state in the search machinery headers (`a_star*`,
`data_storage_binary_heap`, `vertex_manager_fixed`, `vertex_allocator_fixed`).
Allocators are **fixed-size** (`CVertexAllocatorFixed<64*1024>` for paths,
16 K for solver, 1 K for strings), so per-instance memory is bounded and
independent of level size; the ctor's `max_vertex_count` (=
`max(game_graph, level_graph)` vertex count, `ai_space.cpp:119`) sizes the
priority-queue/manager side — measure that part before choosing N.

Two discovered complications to resolve in this spike:

- **The GOAP solver shares the engine.** `solver_algorithm()` runs on the same
  `CGraphEngine` instance — the global engine serializes GOAP *planning* too,
  not just spatial pathfinding. Per-thread instances must cover (or explicitly
  exclude) the solver; note GOAP actions call Lua, so parallel *solving* is
  still bounded by the §5.1 wall — likely keep solver on the default
  main-thread instance initially.
- **`ai_space` re-creates the engine at several lifecycle points**
  (`ai_space.cpp:54/119/157/237`) — the instance-pool must follow the same
  create/destroy lifecycle.

Remaining inventory work: `m_search_started`'s other consumers, and any
mutable state on the *graph* side touched during search (should be none —
verify).

### Spike 5.2 — Instance-per-thread refactor (model A)

Factor scratch into an instanced context; keep `ai().graph_engine()` as the
main-thread default instance so all existing call sites compile unchanged.
Replace the THROW2 with per-instance assertions. Single-threaded behaviour
must be bit-identical (same search results, same iteration order).

### Spike 5.3 — Concurrent-search validation

Stress harness: same search set solved serially vs concurrently must produce
identical paths per request. Then in-game soak in the choke scenario.

## Exit review

A\* spike histogram (Stage-0 metric) before/after; identical-results
validation green. If model B is still wanted afterwards, write it up as a new
stage file — it is a different risk class, not an increment of this one.
