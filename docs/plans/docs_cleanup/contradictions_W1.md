# Contradictions: package W1

Index of every contradiction the W1 check agents found. The doc-says / code-does pairs are in the four
group files: `contradictions_W1_G1.md` (connect spawn, CS/GW/M/U/V ids), `contradictions_W1_G2.md` (seeds,
se mutation, emission, SD ids), `contradictions_W1_G3.md` (ids and restrictors, SI ids),
`contradictions_W1_G4.md` (item facts and boxes, IF ids). **Rule for all of them:** the guides state only
what the code does.

## Settled by the code (the guides follow the code)

| Ids | Short form |
|---|---|
| CS1–CS9 | Connect-spawn status; the cut carries every static; `STATIC_RELEASED` stays the release voice; `ITEM_SPAWN` / `WORLD_OBJECT_SPAWN` / kind-0 records remain; own `WORLD_ROWS` slot and 16 MiB cap; `take_boot_cut` takes `WORLD_ROWS`; an overflowing cut closes the connection; no frontier; the stash anchor never claims |
| GW1–GW6 (G1) | Old guide: squads do send `STATIC_RELEASED`; forget list lacked squad rows; the send rate floats 256 KiB/s–4 MiB/s; `WORLD_CREATE` carries more than lease + clock; a peer's own drop is excluded, not skipped; dead design links |
| M1–M3 | Memory: `xrr_release_in_flight` move done; mirror-weapon slot switch done; `OnEntityDespawnRequest` partly hardened (code-issue row) |
| U, Va, Vb | No level filter on creation rows (by design); car-wreck debris never reaches a joiner (by design, known gap); split copies partly as recorded (known gaps, ghost a code-issue row) |
| SD1–SD5, SD7, SD9, SD11, SD13, SD14, SD16 | Seed channel gone; seed predicate changed; no seed reconcile; creation rows replace the runtime seed; binder guard is `xrr_server_entity_lost`; `SwitchZoneState` returns whole on a peer; no zone-layer join half; `SE_MUTATE` analog heartbeat; the wrap fires on a peer too; `send_rpc_world` + the cut sidecar; `TIME_SYNC` comment already fixed |
| GW1–GW5 (G2) | Old guide: `ZONE_STATE` was more than a join bulk; message map lacked zone / emission rows; Phase B order; "world-seed fixture" wording; the 64 KB blob limit is wider than the cut |
| SI1–SI21, SI24 | Lease 512 and its carrier; no frontier; statics from rows; mint sites refuse or are gone; lease records re-taken; creatures adopt ids; the static id table superseded; supply guard reason; wrong `spawn_supplies` comment; adopt silent; promote never fresh-mints; restrictor logic is not host-only (SI13, old guide wrong); `create_squad` suppression stays; no `self.loaded` forcing; restrictor ids from rows; `JOIN_INTERACTABLES` campfires only; locality incl. `sr_teleport`; `stop_cam_effector` row conditional (code-issue row); arena create gated; news scope key correct; claim table lacked the squad row |
| IF1–IF13, IF15 | No NPC snapshot; no torch exemption; torch light only; item_sync's "flCanSave off" sentence wrong (proposal for the governing session); no box seed or reconcile; peer box copies are saved; dead avatar accepted; offline-holder spawn sets no flag; the angle gap closed; condition voicing wider than "discrete"; `host_voices_item` admits free-standing items; "not saved only if it failed to adopt" had no code; the 5 s latch detail; X10 anchors stale |

## Open → settled by the user (2026-10-30, one batch)

| Id | Question | Answer | Where it went |
|---|---|---|---|
| CS10, IF14 | X10: keep the props-expiry gap open? | **Retire it** | No guide gap; close-out (d) retires the memory note and the `known_defects.md` row |
| C1 | Why ground items are not host-owned on the peer | **"Not sure this statement is true"** | Checked: true in code (`host_owns` counts only non-items in `s_row_owned`). The reason recovered from the pre-sweep comment (`f9f299377`): no peer id set, the recycled-id hazard, the one destructive sweep (`release_item_manager.clear`) gated. Written as a decision plus a known gap; close-out (h) asks whether to keep the design |
| Vb (ghost) | A frozen duplicate of a broken object ever seen? | Never seen | Known gap †; code-issue row (e) |
| SD6, SD8 | Solo since the `shedule_Update` guard / `CustomZone.cpp` gates | Both played | No † |
| SD10 | Cross-level round trip with a mid-session fixture | Tested, works | No † |
| SD12 | se mutation gates | Lamp off idle, host key delete, pickup in the wait window: yes. **all.spawn static with mod state at join: not picked** | That one line † |
| SD15 | Emission forecast, join mid-emission | Both seen | No † |
| SI22 | Restrictor checks after the PR 83 follow-ups | All four seen working | Memory note shrinks to a pointer |
| SI23 | A peer avatar in a host level changer | **"Tested, it's fine"** | Code has no filter (`CLevelChanger::feel_touch_contact` accepts any alive `CActor`); a revalidate row, worded as not reproduced (e) |
| plan §5 | Same-level ChangeLevel with a peer, second peer mid-session, NPC pickup in the join window | All played | No † |
| G4 Q2–Q4 | GAMMA live-NPC run, G12 / PR 70 gates, host write into an offline box | All passed | No † |
