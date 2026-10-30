# Contradictions index, package I (ID prefix)

| Id | Ledger | Short form | State |
|---|---|---|---|
| ID1 | xrr_stable_peer_item_ids.md | header says unmerged branch, `GEAR_FLOOR_LEASE` → merged, `LEASE_INITIAL` exported | settled by code |
| ID2 | xrr_stable_peer_item_ids.md | seam `xrr_on_alife_load` / forget-first order → `xrr_on_alife_ids_restored`, PeerDb reload first | settled by code |
| ID3 | xrr_stable_peer_item_ids.md | cross-level bolts via lease arm only → plus `bolts_await_report` | settled by code |
| ID4 | xrr_stable_peer_item_ids.md | `xrr_mint_peer_gear_ids`, `s_possession` record → `xrr_serve_peer_gear_ids`, PeerDb only | settled by code |
| ID5 | xrr_lease_survives_host_reload.md | "on a fix branch, untested, target develop" → on develop-mt; test status open | settled by code (test: ask user) |
| ID6 | xrr_lease_survives_host_reload.md | new_game seam reason = static frontier alignment → `host_static_frontier_block` gone; reason is host rows / own mints | settled by code |
| ID7 | xrr_lease_survives_host_reload.md | §6 torch re-seat via `m_torches` → `m_npc_torches` + `INV_F_ATTACHED` (anim-props model) | settled by code |
| ID8 | xrr_item_mdata.md | apply parks the set until the prime → writes straight into `m_data`; prime merges | settled by code |
| ID9 | xrr_item_mdata.md | header "G1–G17 all outstanding" vs own Open "final revision passed meat + exos" | open: ask user |
| ID10 | xrr_item_mdata.md | 3+2 built-ins, `carried_mags` out of scope → 8 built-ins, `carried_mags` declared, Toxic Air ×4 | settled by code |
| ID11 | — | unused (the drain names checked out) | — |
| ID12 | xrr_parts_ownership.md | drain drops live-NPC / ground items → trader stock, companions, ground items voiced | settled by code |
| ID13 | xrr_parts_ownership.md | mint in `xrr_send_container_snapshot`, delivery via `xrr_reconcile_set` → `xrr_send_container_ready`; both old functions gone | settled by code |
| ID14 | xrr_parts_ownership.md | header "delivery fix unverified" vs §6 "verified over four GAMMA runs" | open: ask user († or not) |
| ID15 | xrr_modular_scope_index.md | "on a feature branch, untested", sidecar 15 → merged, sidecar 19 (byte read at ≥15) | settled by code (test: ask user) |
| ID16 | xrr_modular_scope_index.md | `STATE_Read` gate `m_wVersion > 128` → also `r_elapsed() > 0` (utils_stpk short packets) | settled by code |
| ID17 | xrr_anim_prop_items.md | (not a contradiction) torch keeps only the light switch — code agrees; cross-ref to ID7 | settled by code |
| ID18 | xrr_anim_prop_items.md | step B.5 merge "fixes the X10 class" vs memory "X10 nothing implemented" — merge built, expiry half open | open: X10 note owner confirms |
| ID19 | memory_I_items.md | memory: `xrr_peer_mdata.apply` fires save_state before load_state → apply fires load_state only; save_state is the prime | settled by code |
| ID20 | memory_I_items.md | memory: parts minted "at snapshot-serve" → at `xrr_send_container_ready` | settled by code |
