# Ledger: docs/designs/ids/xrr_track_b_possession.md

Package I, target `docs/guides/item_sync.md` ("one host id"). Paths relative to
`src/xrGame/xrRazom/`. `PO` = `sync/xrr_possession.cpp`; `PS` = `net/xrr_rpc_player_sync.cpp`;
`IS` = `net/xrr_item_intent_send.cpp`.

## 1. Verdict

**HISTORY → `guides/item_sync.md`, confirmed.** The doc is the Wave 2 staged plan plus gate
journals (Stages 0–6, 2026-07-25 … 07-28). Its header still says "DESIGN DRAFT — awaiting review,
**no code**" while everything it plans is built, and most of what it built has since been rebuilt
again by later work (connect-spawn rows replaced the dead-statics reconcile and the old join sweeps;
the item-fact / `ITEM_INTENT` model replaced every wire it names; stable peer item ids replaced its
"ids are session-scoped" rule; Wave 6's verb + routing replaced its Stage 6 sketch). So nothing folds
as a mechanism *from the doc*; what moves is (a) the as-built facts of the code that survived, read
from the code, (b) decisions with a rejected alternative the code still honours, (c) open items.

**Scope boundary inside package I** (to avoid double-filing):
- Gear-id reserve / serve / materialise (`xrr_reserve_*`, `xrr_serve_peer_gear_ids`,
  `xrr_materialize_avatar_inventory`, the floor) are owned by the `xrr_stable_peer_item_ids.md`
  ledger; the guide's Identity steps 1–5 came from it. Only the bits that ledger is unlikely to carry
  are listed here.
- The peer routing seams and the peer-side verb (`xrr_route_ground_pickup`, `xrr_route_transfer_item`,
  `xrr_move_item`, `xrr_intent_inflight`, Take-All batching) are owned by the
  `xrr_wave6_reparent_verb.md` ledger: this doc's Stage 6 explicitly lands behind Wave 6. One pointer
  line each in §2.
- What is this doc's to harvest: `xrr_transfer_item` internals, the avatar's real inventory and its
  host-side upkeep, REMOVE semantics, death settlement, bolts, and the id-model decisions.

**Where it goes in the guide:** a new subsection "### Possession on the host" at the end of
*Identity* (or the head of *Peer actions on items*), holding §2's transfer / avatar-inventory /
REMOVE / settlement facts; the bolt facts as a short paragraph under *The peer's own inventory*;
decisions into a new **Decisions** section (the guide has *Rules* but no decisions section).

## 2. Facts to fold

### xrr_transfer_item (host)
- Moves a live online item through vanilla events: ground→owner `Game().SendPickUpEvent`,
  owner→owner `GE_TRADE_SELL` + `GE_TRADE_BUY`, owner→world `GE_OWNERSHIP_REJECT` + `GE_CHANGE_POS`
  (`xrr_transfer_item`, `PO`). **[in-guide: Peer actions on items]** as "uses the vanilla ownership
  events" + link; the table is in `xrr_sync_reference.md` (Possession transfer events).
- Reads the current parent from the **server entity** (`CSE_Abstract::ID_Parent`), never
  `H_Parent()`: two moves in one dispatch drain would read the stale client parent
  (`xrr_transfer_item`, `avatar_held_item`, `PO`). **[missing]** in item_sync; the engine fact is
  already in `engine/alife-objects-ids.md` ("ID_Parent leads H_Parent() by a frame") — link it.
- A `refresh` snapshot is applied to the CSE and live object *before* the move becomes visible
  (`xrr_apply_item_refresh`, `PO`). **[in-guide: Takes, step 4]** for the take only; **[missing]** as
  a property of every transfer (the drop passes its snapshot as the refresh).
- Owns `flCanSave`: FALSE into an avatar, TRUE anywhere else; a pre-state that disagrees with the
  source logs `flCanSave pre-state … missed toggle upstream`, with a thrown missile's fake exempt
  (`xrr_transfer_item`). **[missing]**.
- World arm places the server entity itself (`o_Position`, `m_tNodeID`, `m_tGraphID`), because
  `GE_CHANGE_POS` moves only the shell and `CInventoryItem::net_Export` is a no-op under
  `IsGameTypeSingle` (`xrr_transfer_item`). **[missing]** (the reference table mentions the lvid/gvid
  defaults only).
- Owner→owner arm: between SELL and BUY the item is free-standing and the taken seam fires; a peer
  that already predicted the move is spared it via `xrr_suppress_world_item(item_id,
  fact_exclude_conn)` (`xrr_transfer_item`; `sync/xrr_item_facts_host.h`). **[missing]**.
- PeerDb for both avatars is updated inside the transfer, not on the peer's later `ITEM_INTENT`
  (`on_item_add` / `on_item_remove` in `xrr_transfer_item`). **[in-guide: Peer actions on items]**.

### The avatar's real inventory (host)
- The avatar holds real host entities for the peer's gear, spawned into it at their recorded ids
  (`xrr_materialize_avatar_inventory`), each with `flCanSave = FALSE` (the avatar is never saved, a
  saved child would dangle) and the owner excluded from the creation fact
  (`xrr_suppress_world_item(se->ID, owner_conn)`). **[in-guide: Identity, step 5]** for the ids;
  flags / suppression **[missing]**. (Owner: stable-ids ledger.)
- Materialise is queued at `CLIENT_READY` (`xrr_queue_avatar_materialize`, called from
  `net/xrr_rpc_join.cpp`) and drained in `xrr_tick_possession`, because `switch_online` only queues
  the avatar's client object; it gives up after `MATERIALIZE_TIMEOUT_MS` (15 s) and the peer keeps a
  "cosmetic avatar" that session. **[missing]**.
- While the queue waits and for `GEAR_INFLIGHT_MS` (3 s) after, `xrr_avatar_gear_pending` is true so
  the weapon-arm drain does not see an empty hand and fallback-spawn (`xrr_queue_avatar_materialize`,
  `xrr_avatar_gear_pending`). **[missing]**.
- `ITEM_INTENT ADD` for an id the avatar does not hold promotes the peer's own new item into the
  avatar at the peer's id, or not at all (`xrr_promote_peer_item_into_avatar`, `PO`, called from
  `xrr_handle_inv_item_op`, `PS`): refused for untracked sections, an id another channel already made
  (counted `already_owned`), a join-bundle reservation (counted `join_bundle`), and an id neither
  leased nor free (`id_taken`, must stay 0; the peer keeps it, the avatar does not). Bolts never
  promote here. When the avatar already holds the id, the ADD only re-applies the item's se blob
  (`apply_se_data_to_cse`). **[in-guide: Identity, last paragraph]** names only
  `xrr_promote_leased_id` on the drop path; the ADD path **[missing]**.
- `ITEM_INTENT MUTATE` is applied to the avatar's entity too, except `SLOT`/`PLACE`, which the equip
  channel owns; a mask carrying only those is skipped (`xrr_mutate_avatar_item`). **[missing]**.
- A `MUTATE` for an id PeerDb does not record, carrying only `SLOT|PLACE|SE_DATA`, is dropped
  silently: `CInventory::Take` places an item before its owner's ADD (`xrr_handle_inv_item_op`, `PS`).
  Only other masks trigger `REQUEST_INVENTORY`. **[guide-wrong: The peer's own inventory, step 4,
  says any unknown-pid MUTATE logs and asks for a resend]**.
- `ITEM_INTENT REMOVE` destroys the entity only while its server parent is still this peer's avatar;
  the reason byte (`XrrInvRemoveReason`: CONSUMED / DEPLETED / TRANSFERRED) is telemetry
  (`xrr_destroy_avatar_item`, `PO`; enum comment in `net/xrr_net_rpc.h`). A REMOVE after a DROP is
  therefore a no-op: the DROP already re-parented the entity on the same reliable lane (comment in
  `xrr_on_actor_item_drop`, `IS`). **[missing]**.
- The release detaches through the client parent, which can lag the server one: the destroy is then
  deferred up to `AVATAR_DROP_WAIT_FRAMES` (4) and logged if the avatar never took it on the client
  (`defer_avatar_drop`, `drain_avatar_drops`, `PO`). **[missing]**.
- The full `PLAYER_INVENTORY` report replaces the PeerDb record wholesale (`XrrPeerDb::store_inventory`,
  `player/xrr_peer_db.cpp`), dropping untracked sections. **[missing]** (guide mentions only
  `REQUEST_INVENTORY`).
- Untracked sections — `release_on_first_update` (transient) or no `cform` — are refused by every
  peer→host seam and by PeerDb, so a take and its drop agree (`xrr_section_is_untracked`, `PO`;
  callers `xrr_on_actor_item_drop` / `xrr_on_actor_item_take`, `IS`; `store_inventory` / `on_item_add`).
  Grounding a cform-less item crashes the host in `Feel::Vision::o_new`. **[missing]**.

### Ground pickup and drop (host side)
- `TAKE_GROUND` is resolved by the named id alone (`xrr_handle_player_item_pickup`, `PS`): id 0 or
  > 0xFFFF is ignored ("fuzzy arm retired"); an id naming nothing is refused; an item already
  parented is a contended take, counted by `xrr_note_possession_contended` and otherwise silent; a
  class or section mismatch, or a host position more than 16 m from the peer's pickup point, is an id
  collision and ignored. Only then `xrr_peer_take_item`. **[missing]** (guide's Takes covers only the
  seam).
- The drop arm order **[in-guide: Drops]**, but its third arm: "otherwise the id is a leased one" —
  `xrr_promote_leased_id` also *adopts an unleased id that is free* (`xrr_promote_leased_id`, `PO`,
  log `in no lease record but free — adopted`). **[guide-wrong: Drops says the third arm is the
  leased-id case only]**. See §8b-1.
- A peer's drop raises the host Lua callback `xrr_on_peer_item_drop` (`raise_peer_item_drop`, `PS` →
  `xrr_host_on_peer_item_drop`, `xrr_net_server.script`). **[missing]** in item_sync; already in
  `lua_api.md` and `modding_guide.md`.
- Drops are act-then-report, not routed: the peer drops its own property locally, and the host
  excludes the dropper from the echo (`xrr_suppress_world_item(item_id, sender)` in
  `xrr_handle_player_item_drop`). Only takes into the peer's own actor route
  (`xrr_route_transfer_item`, `sync/xrr_container_intent.cpp`, comment "PUT / SELL / DROP move the
  peer's own property"). **[missing]**; owner: wave6 ledger.
- The peer's drop seam reports `REMOVE TRANSFERRED` instead of a drop for a trade / container /
  send-to / host-verb move, and `REMOVE DEPLETED` when a drop callback already released the item
  (`xrr_on_actor_item_drop`, `IS`). **[in-guide: Gifts]** for send-to only; rest **[missing]**.

### Death settlement (host)
- **Softcore policy:** a dead peer's gear survives death; it comes back from PeerDb on the rejoin.
  An item looted off the avatar's corpse in between is settled out of PeerDb so it does not also
  restore. `xrServer::Process_event_reject` calls `xrr_note_avatar_item_reject`
  (`xrServer_process_event_reject.cpp`); for a dead avatar it queues the id, and
  `xrr_tick_possession` decides a frame later: still a server entity → looted, PeerDb entry erased
  (`settlement: … looted off … corpse`); gone → a destroy cascade (rejoin, teardown), kept.
  `xrr_possession_drop_settles` drops undecided entries at world teardown. **[missing]** (no guide
  mentions the policy or settlement). Note the guide's known gap "a dead avatar's inventory cannot be
  looted" — see TB3 and §4.

### Bolts (host)
- A peer's bolt id is machine-local (vanilla keeps the actor's bolts in `m_data`, never in a save), so
  an `ADD` for a bolt never promotes (`xrr_handle_inv_item_op`, `PS`; `xrr_section_is_bolt`, `PO`).
- On a cross-level host transition the peer re-mints its bolts from its own save under new ids, so
  `bolts_await_report` is set (`net/xrr_net_level_change.cpp`; field in `player/xrr_peer_data.h`):
  gear re-take and materialise skip bolt records while it is set, and the next `store_inventory` or
  gear serve clears it. `xrr_promote_reported_lease_bolts` (from `handle_player_inventory`, `PS`)
  then promotes reported bolts on the sender's own lease ids into the avatar.
  **[missing]**; † on the promote half (memory: committed c97bd10a6, untested in-game).

### Snapshot identity field
- `XrrItemSnapshot` carries `u16 item_id` (default 0xFFFF = identity not shared), written first by
  `write` and set by `from_item` to the object's id (`sync/xrr_item_snapshot.h` / `.cpp`). **[missing]**
  in the guide's field table.
- An online-parent spawn bakes a temporary entity *at the requested id*, never fresh-then-overwritten
  (`xrr_spawn_item_with_snapshot`, `sync/xrr_item_snapshot.cpp`, comment "that leaks an id"). On a
  peer the fresh temp would draw a lease id that `FreeID` returns to the engine, never to the pool.
  **[missing]** (the guide's Bake step describes the temp entity, not the id rule).

### Party consume / gather (host)
- `xrr_consume_party_section` / `xrr_gather_party_section` (`PO`) take items of a section from every
  connected peer's avatar for a turn-in: belt last, smallest first, never split (the last instance
  overshoots), PeerDb updated at once. **[in-guide: quest_task_sync.md]** (it cites
  `xrr_transfer_item` there) — item_sync needs at most a link.

### Pointers only (owned elsewhere in package I)
- The CLIENT_READY → materialise window: a drop in it cannot dupe, because `REMOVE` erases the record
  entry before `xrr_tick_possession` materialises in the same frame. Owner: stable-ids ledger, if
  still worth a line (doc §Stage 2 "CLOSED, no work needed").
- Every `ITEM_MOVE` is applied on the peer through `xrr_move_item(…, host_stated=true)`
  (`apply_item_move`, `sync/xrr_item_facts_peer.cpp`); the verb's own-actor refusal, `InFlight`,
  `CanTakeItem` pre-check and `flCanSave = TRUE` are the wave6 ledger's.
- Take-All is one batched `TAKE` intent per container per frame (`queue_container_take`,
  `s_pending_take_batches`, `sync/xrr_container_intent.cpp`). Owner: wave6 ledger.
- The actor is created carrying its gear (`xrr_inject_peer_gear` before `SLS_Default`,
  `Level_start.cpp` / `net/xrr_net_level_change.cpp` → `XrrPendingRestore::inject_at_world_create`).
  **[in-guide: session_lifecycle.md]** and item_sync *What an item carries* (inject_at_world_create).

## 3. Decisions worth keeping

Each still honoured by the code; rejected alternative named.

- **Possession is a parent transfer of one entity, never destroy + re-mint.** (Header of
  `sync/xrr_possession.h`.) Rejected: the pre-Track-B destroy/mint channels with section+condition
  matching. **[in-guide: Rules]** ("Never mint a fresh id for an existing item").
- **Identity or nothing.** A named id is answered by that id alone; position or section matching is
  never chained behind it. An id the host cannot honour is restated, refused or left untracked, never
  re-minted under a number the peer cannot reach (`xrr_handle_player_item_pickup`,
  `xrr_handle_player_item_drop`, `xrr_promote_peer_item_into_avatar`, `xrr_materialize_avatar_inventory`).
  Rejected: chaining resolve-by-id into resolve-by-position (it paid a full object scan per restore
  id and could destroy a bystander of the same section). **[in-guide: Rules]** partly.
- **No host-side alias table.** When the loaded world owns a recorded id, materialise skips the item
  and keeps the PeerDb entry *at the key the peer uses*; it does not re-key and tell the peer
  (`xrr_materialize_avatar_inventory`, comment "the peer is never told a new key"). Rejected: re-key +
  transfer echo (its only implementable forms are destroy-and-respawn in the player's hands or a
  host-side `mirror_map`). **[in-guide: Identity, step 5]** for the fact; decision **[missing]**.
- **Acquired items are not re-keyed to protected ids.** Rejected: re-keying on acquisition (that is
  destroy-and-re-mint under another name). **[missing]**.
- **The CSE parent is the claim.** Contention is counted, never arbitrated; no claim registry, no
  per-channel arbitration (comment on `xrr_note_possession_contended`). Rejected: Stage 6's original
  first-wins arbitration + revocation (vanilla never speculates, so never undoes). **[missing]**.
- **REMOVE decides from the parent, not the reason byte** (`XrrInvRemoveReason` comment). Rejected:
  §1.5's reason-driven destroy, which destroyed an item a same-drain DROP had already grounded.
  **[missing]**.
- **Gear ids before lease ids at a-life load** ("losing a lease id is cheap, losing a gear id re-keys
  an item", `xrr_on_alife_ids_restored`, `mirror/xrr_mirror_registry.cpp`). Memory records lease-first
  was tried and reverted (it consumed the id for a stale bolt record). **[missing]**.
- **Forget, never free, marks of a replaced generator** (`xrr_forget_gear_reservations`; `vfFreeID`
  has no bounds check in Release). **[in-guide: Identity]** via the engine link.
- **Settlement over hardcore death.** Gear survives death; settlement closes the corpse-dupe window
  (user decision 2026-07-25). **[missing]**.
- **No dual-model session flag** during migrations: both models behind a flag would double every seam.
  Process decision; likely belongs to `code_architecture.md`, not item_sync. Ask.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Host accepts a peer DROP for an id it has already destroyed: arm 3 adopts any free unleased id (`xrr_promote_leased_id`) | yes, path exists (§8b-1) | memory open item (package I) | `code_issues_to_revalidate.md` + guide known gap |
| `s_verb_applying` is call-scoped while the engine events it marks drain a frame later | yes (§8b-2) | memory open item (package I) | `code_issues_to_revalidate.md` |
| A mid-play bolt ADD never promotes; only the inventory report does (recovery-only) | yes (`xrr_handle_inv_item_op` ADD skips bolts) | memory "Limit" | guide known gap |
| An ADD recorded before `CLIENT_READY` (no avatar yet) is recorded without promote | yes (`avatar_id == u16(-1)` skips the entity half) | memory "Residual seam" | guide known gap, or ask |
| Death settlement is reachable only through host-side vanilla `transfer_item` / scripts, since the loot window cannot open an avatar corpse | yes (no `IsInvOwner` wrap in scripts; guide gap says deliberate) | — | ask user (§6) |
| A gear entry whose id the loaded world owns stays PeerDb-only: the avatar lacks it this session (counted `not_materialised`) | yes, by design | doc measured 0 after Stage 5 | guide (already: Identity step 5) |
| Party consume never splits; the last instance overshoots with no change given | yes (`xrr_consume_party_section` log "Known gap") | — | `quest_task_sync.md` (check it is there) |
| Three converters copy the same PeerInventoryItem → XrrItemSnapshot field list (`snapshot_of` in `PO`, `bundle_snapshot` in `player/xrr_pending_restore.cpp`, plus `xrr_peer_item_from_snapshot`); the sidecar keeps its own on-disk order (`XrrPeerDb::save`). A new snapshot field must be added in each. The doc's "six manually-mirrored sites" trap, now partly closed (`PLAYER_INVENTORY` and the bundle share `PeerInventoryItem::write_entry` / `read_entry`) | yes | — | guide Rules ("adding a snapshot field") or `code_issues_to_revalidate.md` as a smell |
| `randF()` inclusive of 1.0 skips a `[spawn]` item 1-in-32768 per world build, shifting later ids; user declined the fix (solo-visible) | not re-checked (connect-spawn rows may have retired the peer's own all.spawn build) | — | ask, or W1's ledger |
| Three-player relay / exclusion paths were gated once (2026-07-28) | — | doc: three-machine gate done | none |

## 5. Contradictions (prefix TB)

- **TB1 status.** Doc header: "DESIGN DRAFT — awaiting review, **no code**". Code: built; README
  "implemented" ⚠. Doc stale. Settled by code.
- **TB2 pickup fuzzy fallback.** Doc Stage 5: "pickup 4 m fuzzy fallback SURVIVES — reachable via
  `wire_id = 0`". Code: `shared_id == 0` → "fuzzy arm retired, ignored" (`xrr_handle_player_item_pickup`).
  A later deliberate retirement, not a regression. Settled by code.
- **TB3 corpse looting.** Doc Stage 3: "corpse looting is opened" (`UIInventory:IsInvOwner` wrapped in
  `xrr_patch_inventory.script`). Code: no `IsInvOwner` anywhere in the scripts; guide known gap says a
  dead avatar's inventory cannot be looted, deliberately (citing the wave6 doc). Settled by code
  (re-closed later). Leaves death settlement mostly unexercised → open question §6.
- **TB4 id persistence.** Doc Stage 1: "Ids are session-scoped, and nothing about them is persisted …
  the sidecar's per-item key is an arbitrary index the next join overwrites unread". Code: the sidecar
  writes `peer_item_id` (`XrrPeerDb::save`), and recorded ids are reserved across load and disconnect
  (`xrr_reserve_gear_ids_after_load`, `xrr_reserve_gear_ids_at_disconnect`); guide Identity says the
  same. Superseded by stable peer item ids. Settled by code.
- **TB5 Take-All latency.** Doc Stage 6: "a Take All burst becomes N round trips unless the intent is
  batched". Code: batched (`queue_container_take`, `s_pending_take_batches`). Settled by code; wave6's.
- **TB6 reservation seam name.** Doc Stage 5: "Reservation moved to `xrr_on_alife_load`". Code: the
  call sits in `xrr_on_alife_ids_restored` (`mirror/xrr_mirror_registry.cpp`); `xrr_on_alife_load`
  exists separately. Name drift; anchor the guide on `xrr_reserve_gear_ids_after_load`. Settled by code.
- **TB7 transfer events.** Doc §1.2: transfers use `GE_OWNERSHIP_TAKE` / `GE_OWNERSHIP_REJECT`. Code:
  owner→owner uses `GE_TRADE_SELL` + `GE_TRADE_BUY` (`xrr_transfer_item`), as `xrr_sync_reference.md`
  says. Settled by code.
- **TB8 renumbering promotion.** Doc Stage 2 decision 4 / §1.4: a promotion whose id is taken
  "renumbers" with a transfer echo (`WORLD_ITEM_REMOVE` to the dropper). Code: a taken id is not
  promoted at all ("not promoted; the peer keeps its copy"), and the drop arm restates instead
  (`xrr_restate_item_to_sender`). Settled by code; guide already right.
- **TB9 transition continuity.** Doc Stage 1: on a cross-level transition "no re-mint happens; the
  avatar's host-side entities persist". Code: the host's a-life load forgets and re-takes the marks,
  and `CLIENT_READY` re-materialises the avatar from the record (`xrr_queue_avatar_materialize`); the
  cross-level `LOAD_LEVEL` carries no bundle (`same_level ? pd : nullptr`, `net/xrr_net_level_change.cpp`).
  Ids persist; entities are rebuilt. Settled by code.

## 6. In-game test status

- README row: "implemented" ⚠, no †.
- Doc: gate journals for every stage, ending in a "full pass" two-player gate (2026-07-27) and a
  three-machine gate (host + 2 peers, three sessions, 2026-07-28). So the Track B mechanism was tested
  in-game — *as it was then*. Most of it was rebuilt since; the current code's testing is recorded
  by the later docs' ledgers (stable ids, wave 6, item-fact authority), not here.
- Memory: no note about Track B as such. `project-gamma-session-2026-10-14-triage.md`:
  `bolts_await_report` tested on GAMMA (jupiter→l01_escape, peer kept its bolt); the promote half
  (`xrr_promote_reported_lease_bolts`) "committed c97bd10a6, untested in-game" → **† on that
  paragraph**. `project-fetch-reward-pricing.md` lists two open possession leftovers for package I
  (§4 rows 1–2); not verified.
- Questions for the user:
  1. Has the bolt promote-on-report half been seen working (a cross-level transition, then the
     avatar holding the bolt on the host)? If not, the bolt paragraph carries †.
  2. Death settlement: with avatar-corpse looting closed, should settlement stay (it still covers a
     host script's `transfer_item` off a dead avatar), and should the softcore policy be stated in the
     guide as a decision?
  3. The two memory leftovers (DROP for a destroyed id; call-scoped `s_verb_applying`): guide known
     gaps, `code_issues_to_revalidate.md`, or both? And the memory note's third item ("known gaps
     listed in the session report", report not in tree) — which were they?
  4. "No dual-model session flag": keep as a decision anywhere (code_architecture), or drop as process?

## 7. Drop list

- Status header, parent / prereq lines, every proto number (61–65), slot numbers, branch names,
  commit hashes, line-number anchors, every gate log excerpt and count table.
- §2 wire table entirely: `PLAYER_ITEM_DROP`, `PLAYER_ITEM_PICKUP`, `INV_ITEM_OP`,
  `WORLD_ITEM_LINK_LOCAL`, `STATIC_LIVE_SET`, `CONTAINER_REQUEST/CONTENTS/DELTA`, `TRADER_*`,
  `ALIFE_NPC_INVENTORY` id notes, `PEER_GIVE_ITEM`, `WORLD_ITEM_SPAWN/REMOVE` — none exists
  (grep 0); the live wire is `ITEM_INTENT` / `ITEM_MOVE` / `ITEM_STATE` / `ITEM_REMOVE`.
- §1.1 id-class table and every `mirror_map` translation claim (the map is gone as a translation
  table; `xrr_adopt_host_id` survives in `sync/xrr_mirror_map.cpp` only as the claim).
- §1.3 dead-statics reconcile, the static census, the `[spawn]`-children sweep → SUPERSEDED by
  connect-spawn rows; any why-not belongs to W1's `world_sync_objects.md` decisions, not here.
- §1.3/§7-7 session-frontier mints and `peer_capture_frontier` (gone); `host_mint_possession_id`
  survives only as a plain generator reservation (`core/xrr_id_space.h`).
- Stage 0 spikes `xrr_spike_take` / `xrr_spike_drop` (gone; only the peer-side `xrr_spike_move`
  exists, documented in `xrr_sync_reference.md`).
- Stage 3/4 container and trade channel mechanics: `find_matching_container_item`,
  `find_tradable_item`, condition tolerances, `s_pending_release`, restock resync,
  `s_stock_recipients`, `TRADER_STOCK_RESP` corrective bit, trader-class pass table, the peer relay
  of another player's take — all replaced by rows + facts + intents (`xrr_sync_reference.md` "Trade has
  no message slots").
- Stage 5 deletion table, the §2.1 line-count re-audit, diagnostics-cost notes, the XRR_DIAG stack-tap
  freeze (the lesson "re-check diagnostics when an event becomes bulk" is general; drop unless the
  user wants it in a tooling doc).
- `spawn_weapon_entity` avatar branch, `release_weapon`, `xrr_forget_avatar_item` (gone; replaced by
  `xrr_forget_avatar_item_by_avatar` / PeerDb `on_item_remove`).
- Stage 6 taxonomy / "what deletes" / engine-evidence: built as Wave 6 + routing; the wave6 ledger
  carries the as-built. `ui_xrr_disassemble_take_first` gone (`XRR_INTENT_DISASSEMBLE` exists).
- §4 save/load bullets (rewritten by stable ids + connect-spawn), §5 Wave 1 residual mechanics, §6
  "what does not change" (NPC inventory snapshot channel is gone), §7 risks 1, 3, 5, 6, 7, §8 branch
  strategy except the decision kept in §3.
- `game_setup` `[remove_objects]` deferred-release fingerprint fix: a peer patch fact; check it is in
  `world_sync_objects.md` / `xrr_patch_client.script` doc (W1), not item_sync.
- The `ammo_aggregation` finding (handlers that merge on take): already the guide's Takes rule
  ("never replay `actor_on_item_take` on the host for a peer").

## 8. Code findings

(a) Wrong code comments (list only, not fixed):
- `sync/xrr_possession.h` file header: "Host-only except xrr_move_item, the peer-side counterpart".
  The header also declares peer-only functions (`xrr_apply_item_state` "Peer:", the
  `xrr_intent_*inflight` set "Peer:", `xrr_verb_is_moving_own_item`, `xrr_verb_applying`) and the
  shared section predicates. Sure.
- `net/xrr_rpc_player_sync.cpp`, `xrr_handle_inv_item_op` MUTATE: "CInventory::Take fires
  MUTATE(SLOT|PLACE) before OnItemTake's ADD …; anything else is real drift" — the test also
  swallows `SE_DATA`, so an SE_DATA-only drift is not "real drift" by the code. Minor; sure about the
  mismatch, not about which side is intended.

(b) Suspected defects (to `code_issues_to_revalidate.md`, not fixed):
1. **DROP for an id the host already destroyed re-creates the item.** `xrr_handle_player_item_drop`
   (`PS`): no avatar-held entity and no server entity at the id → `xrr_promote_leased_id` (`PO`); with
   no lease owner and a free id it adopts and spawns. A host-side destroy of an avatar item (party
   consume `xrr_consume_party_section`, a host script release) racing the peer's drop, before the
   peer applies the `ITEM_REMOVE`, would re-create it. Path certain; reachability/race window not
   measured. Already a memory open item.
2. **`s_verb_applying` is call-scoped** (`xrr_move_item` sets and clears it around the synchronous
   event sends, `PO`), while the client-side `OnItemTake` / place-change hooks it is meant to silence
   run from the client event queue a step later — the same deferral that `s_verb_moved_own` was fixed
   for (id→tick map, 2 s TTL). Mutation seams checking `xrr_verb_applying()` (`xrr_own_item_to_voice`,
   `xrr_peer_container_mutate_parent`, `xrr_route_*`) may therefore report a host-issued move back.
   The host's SLOT|PLACE skip absorbs part of the symptom. Medium confidence. Memory open item.
3. **ADD / REMOVE on the avatar do not check section.** `xrr_handle_inv_item_op` ADD calls
   `xrr_avatar_holds_item(avatar_id, item_id)` without the section and then applies the peer's se blob
   to whatever the avatar holds at that id; REMOVE (`xrr_destroy_avatar_item`) destroys whatever the
   avatar holds at the id. Drop and serve pass the section. With the id-perfect peer a diverged id
   should be rare; memory's 2026-10-14 triage notes "REMOVE carries no section" (device_pda vs jar
   case, host no-op there). Low confidence on impact.

## 9. Stale claims in other docs

- `docs/README.md` row: "implemented" ⚠ — goes with the source in close-out.
- Inbound links: only `docs/designs/ids/xrr_shared_id_space.md`, `xrr_stable_peer_item_ids.md`,
  `docs/designs/peer-authority/xrr_wave6_reparent_verb.md` (all package-I/W1 sources) and the README.
  No code comment, guide or memory note cites the doc.
- `docs/guides/item_sync.md` Drops, third arm ("the id is a leased one") and The peer's own
  inventory step 4 (any unknown-pid MUTATE asks for a resend): §2 [guide-wrong] entries.
- `docs/guides/xrr_sync_reference.md` Possession transfer events: agrees with the code.
