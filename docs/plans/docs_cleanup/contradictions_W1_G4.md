# Contradictions: W1 group G4 (item facts and boxes)

| Id | Ledger | Doc says | Code does | Status |
|---|---|---|---|---|
| IF1 | xrr_live_npc_item_facts | Snapshots seed a live NPC's inventory (join, first online, on-open); facts maintain | No NPC snapshot exists (`xrr_schedule_npc_snapshot`, `XrrNpcInventoryQueue`, `drop_npc_inventory`: no hits); rows / the online edge seed, `CONTAINER_READY` carries no items | settled (code) |
| IF2 | xrr_live_npc_item_facts | `device_torch` (`anim_item = true`) exempted from the use-animation filter under a live NPC | `xrr_item_withheld_from_peers` = transient section, or parentless with no cform; no `anim_item` test, no exemption | settled (code) |
| IF3 | xrr_live_npc_item_facts | `AI_TORCH` arm slots the torch, `enable(true)`; `m_torches` avatar-only | No `m_torches`/`ensure_torch`; `apply_npc_torch` only switches the light; attach is `ITEM_STATE INV_F_ATTACHED` | settled (code) |
| IF4 | xrr_peer_container_content_authority | `guides/item_sync.md`: "The peer does not save its container children: their `flCanSave` is off" | Rows keep the host's flags; `xrr_move_item` sets `flCanSave` TRUE; no peer site clears it on a box child. world_sync_objects "What the peer saves" agrees with the code | settled (code); item_sync text fix proposed (package I done → governing session) |
| IF5 | xrr_peer_container_content_authority | Join seeds every box (`SyncJoinContainers`); open repairs by destructive reconcile | Neither exists; the cut seeds, facts maintain | settled (code) |
| IF6 | xrr_peer_container_content_authority | Peer box copies never reach the peer's save | They are saved (IF4) | settled (code) |
| IF7 | xrr_peer_item_fact_authority | PR 70 review: a dead peer avatar refused as a `CONTAINER_MUTATE` container | Accepted: `dead_avatar` branch in `xrr_handle_container_intent` | settled (code) |
| IF8 | xrr_peer_item_fact_authority | Offline-holder spawn with `flCanSave = FALSE` | `spawn_copy` sets no flag (saved) | settled (code) |
| IF9 | memory_W1_item_facts | Memory: CSE→world writes no `o_Angle` | `apply_placement_to_copy` writes it after every ground move | settled (code; gap closed) |
| IF10 | xrr_peer_item_fact_authority §10 | world_sync_objects: condition voiced "when `discrete`" | Host: own items (host actor + live free-standing) and box/corpse items on every write; companion / NPC-ruck only when discrete; 1 % cap (`xrr_on_item_condition_set`) | settled (code) — guide wrong |
| IF11 | xrr_peer_item_fact_authority §10 | world_sync_objects: `host_voices_item` covers "items the host owns" | Also live free-standing items on the host (`xrr_host_free_standing_item`): `bind_item`'s first-update restore writes ground items after peers got the spawn | settled (code) — guide incomplete |
| IF12 | xrr_peer_item_fact_authority §10 | world_sync_objects: "A copy is not saved only if it failed to adopt the host's id" | No such case: a failed claim spawns nothing; the gear restore's identity-less mint sets no flag | settled (code) — drop the sentence |
| IF13 | xrr_peer_container_content_authority | world_sync_objects: the peer "latches a 5 s synced TTL" on the reply | Latched at request time; a box reply re-latches only on `NONEMPTY`; corpse always; trader has its own 5 s TTL | settled (code) — guide imprecise |
| IF14 | memory_W1_item_facts | world_sync_objects: props timer "has not fired since creation rows landed" vs X10's 116 expiries | 116 are 2026-10-01 (pre-rows); 38 in the 10-20 creation-rows runs; 0 in every peer log from 10-21 on. Code paths still queue and can expire | logs settle the history; **OPEN-ask-user**: keep X10 as an open gap (proposed) or retire it |
| IF15 | memory_W1_item_facts | known_defects X10 anchors: `xrr_item_join.cpp:140` 120 s, `xrr_item_facts_peer.cpp:654`, `reconcile_set` constraint | Join bulk no longer defers; `reconcile_set` gone; link arm is `xrr_handle_item_spawn` → `link_existing_copy` | settled (code); row rewrite proposed |

Open questions for the user (one batch):
1. X10 / the guide gap: keep open with the new counts, or retire? (IF14)
2. `2026-09-29_live-npc-item-facts_gamma`: did the GAMMA gates of live-NPC item facts pass?
3. Item-fact-authority gates never recorded: G12, and the PR 70 review gates (host-pinned item spawns pinned on
   the peer; `ITEM_SPAWN` link refusal leaves the copy; ejected item lands at the host's spot). Seen working?
4. G2 of container authority (a host scripted spawn/release into an offline box reaching the peer): ever seen?

Proposed `code_issues_to_revalidate.md` rows: none (no suspected defects found).
Wrong code comments (listed in the ledgers, not edited): `xrr_item_facts_host.cpp` `holder_takes_item_facts`;
`alife_dynamic_object.cpp` `CSE_ALifeInventoryBox::add_offline`; `inventory_item.cpp`
`CInventoryItem::ChangeCondition`; `script_game_object.cpp` `CScriptGameObject::SetCondition`.
