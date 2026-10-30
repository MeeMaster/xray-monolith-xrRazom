# Contradictions index, package I (VB prefix, verbs and loot sources)

| Id | Ledger | Short form | Status |
|---|---|---|---|
| VB1 | xrr_container_item_mutate_forward.md | sender lives in `xrr_container_intent.cpp`, not `xrr_container_sync.cpp` | settled by code |
| VB2 | xrr_container_item_mutate_forward.md | `CONTAINER_MUTATE` mask also allows `SE_DATA` | settled by code |
| VB3 | xrr_container_item_mutate_forward.md | host voicing is `host_voices_item` (wider than own + container) | settled by code |
| VB4 | xrr_container_item_mutate_forward.md | peer arm excludes untracked sections, not "anim-prop" | settled by code |
| VB5 | xrr_container_item_mutate_forward.md | "unsolicited loot broadcast" comments already gone | settled by code |
| VB6 | xrr_peer_item_take_seam.md | "rejected" free-standing host voicing was adopted (`xrr_host_free_standing_item`) | settled by code |
| VB7 | xrr_peer_item_take_seam.md | seam lives in `xrr_peer_take_item`, not the pickup handler | settled by code |
| VB8 | xrr_peer_item_take_seam.md | guide: "no live item, no take"; code still transfers without the seam | settled by code (guide wording) |
| VB9 | xrr_peer_item_take_seam.md | peer drop seam listed open; `xrr_on_peer_item_drop` is built | settled by code |
| VB10 | xrr_peer_nearby_stash_reads.md | manifest has five keys, Anomalous Stash included | settled by code |
| VB11 | xrr_peer_nearby_stash_reads.md | C++ reads m_data directly; join push per key, no chunker | settled by code |
| VB12 | xrr_peer_nearby_stash_reads.md | "contents pulled on open only" superseded (W1's content-authority doc) | settled |
| VB13 | xrr_corpse_open_signal.md | header "nothing implemented"; built and merged | settled (doc stale) |
| VB14 | xrr_corpse_open_signal.md | reconcile's `death_dropped` tail "kept"; no xrRazom writer of the flag | settled by code |
| VB15 | xrr_corpse_open_signal.md | `JOIN_ENTITIES_BULK` "retired marker"; row simply gone | settled by code |
| VB16 | xrr_thrown_bolt_pickup.md | grenade "flies at a fresh local id" on adopt failure; code drops it (host id or nothing) | settled by code |
| VB17 | xrr_thrown_bolt_pickup.md | plan's host-twin destroy timer not needed (`peer_activate_throw` sets it) | settled by code |
| VB18 | xrr_thrown_bolt_pickup.md | `XRR_RETIRED_0x31` row; no retired rows exist | settled by code |
| VB19 | xrr_thrown_bolt_pickup.md | bolt carve-out of `xrr_section_is_anim_prop`; predicate replaced by `xrr_section_is_untracked` | settled by code |
| VB20 | xrr_thrown_bolt_pickup.md | direct `unmark_item` call; replaced by `xrr_on_peer_item_take` | settled by code |
| VB21 | xrr_money_transfer.md | host money copy refreshed by `PEER_PROGRESS` + `PLAYER_INVENTORY`, not `PLAYER_STATE` | settled by code |
| VB22 | xrr_money_transfer.md | slot 0xAC / proto 70 obsolete (row table) | settled (drop) |
| VB23 | xrr_money_transfer.md | button visibility `XrrIsConnected() or XrrIsHost()` vs "session active" | settled (equivalent) |
| VB24 | item_fact_authority_triage_2026-09-14.md | `CSE_ALifeObject::spawn_supplies` "not guarded"; now guarded by `xrr_peer_world_build_active()` | settled by code |
| VB25 | item_fact_authority_triage_2026-09-14.md | death-strip race (peer classifies holder); fixed, peer releases wherever | settled by code |
| VB26 | item_fact_authority_triage_2026-09-14.md | move verb refused before the no-op test; no-op now first | settled by code |
