# Contradictions: W2, xrr_wave5_creature_adoption.md part 1

Only contradictions that matter for the current guide or a living doc.

| # | Source | Doc says | Code does (anchor) | Settled? |
|---|---|---|---|---|
| 1 | `docs/engine/alife-objects-ids.md` §ids ("xrRazom: the peer uses the host's ids") | "The peer mints ids only for its own actor's items, and takes them from a pool the host leases to it" | Task shadows (`xrr_create_task_shadow`, `mirror/xrr_mirror_registry.cpp`, `spawn_item(…, u16(-1))`) and squad beacons (`xrr_squad_beacon`, `sync/xrr_squad_sync.cpp`) are peer-local mints too; both draw through `PerformIDgen(0xffff)` → `xrr_lease_draw` | Settled by code; doc wording too narrow (package E owns that file) |
