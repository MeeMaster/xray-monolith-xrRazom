# Wave 6 Stage 5c — ITEM_STATE + the creation seams + the container add hooks

Branch: refactor/shared-id-space-refactor. **Wire: proto stays 66** (the wave's
single bump — new slot + trailing-field extensions only; 66 has never shipped
beyond the three dev installs, which always run the same build).
Read first: plan docs/plans/xrr_wave6_reparent_verb.md §7.10 (the 5c/5d split —
this stage is the ADDITIVE half), §2.2 (`ITEM_STATE` row), §3.1–§3.4 (seams,
hooks, detach), §0.2 (`PLAYER_EQUIPPED` item id), §2.4 (why a trader restock
must NEVER ride the fact stream).

### Task

Close the remaining fact-channel gaps while the container/trade channels still
run as backstops: per-item state facts, per-item creation facts, per-item
container-arrival identity, and id-keyed equip binding. Then MEASURE the
backstops' remaining value (the delta-redundancy census) — that number is 5d's
merge condition.

### The divergence this fixes

A host-side (or other-peer) change to condition/ammo/uses/addons of an item a
peer holds in a mirror reaches that peer today only when a whole-container
push happens to resend it. Mirror copies drift until then — the last known
divergence class after 5b. And every item CREATED into a parent (loot
generation, crafts, unload-spill) reaches peers only through those same bulk
pushes, which is the §2.1 growth law the fact channel exists to break.

### Fix

1. **`ITEM_STATE`** — new enum entry at the tail (next free was 0xA7 at time of
   writing — VERIFY in `xrr_net_rpc.h`, that file is canonical). Host → all,
   reliable. Payload: `u16 id`, `u16 mask` (`InvFieldMask`, same 11 bits, same
   ascending-order rule as `INV_ITEM_OP` MUTATE — §2.2 calls them the same
   operation in opposite directions), values for set bits only. Peer apply:
   resolve by id (`xrr_server_entity` + item-class guard; refuse own-actor
   parents — duty 7), apply to BOTH the CSE and the live object (the
   `apply_refresh` shape in xrr_possession.cpp). Emit sites (enumerated, not a
   generic detector):
   - `xrr_mutate_avatar_item` (host applied a peer's INV_ITEM_OP diff to the
     avatar entity) → STATE to all except the owner;
   - the container addon-detach (action 2) and weapon-unload (action 3) host
     handlers → STATE for the mutated weapon (the spawned addon/ammo entities
     ride the creation seams below);
   - the sites that today set the box-push dirty bit for a host-side container
     mutation — the dirty-bit WRITERS are the emit-site list. **Delete the
     box-push debounce family with them** (`s_box_push_dirty` /
     `s_box_loot_activity` / `s_recent_detach_boxes` + `in_detach_window`) —
     §2.6 files it under "dies with ITEM_STATE".
2. **The two creation seams (§3.2)** — `xrServer::Process_spawn`
   (`tpExistedEntity == nullptr`, xrServer_process_spawn.cpp:137) and
   `CALifeSimulatorBase::spawn_item` (`registration == true`,
   alife_simulator_base.cpp:141). Both already carry an xrRazom call one line
   away (`xrr_note_fresh_id_mint`) and both have `ID_Parent` in scope. Host
   side: a created CSE_ALifeItem with a PARENT emits `ITEM_SPAWN(parent)`
   (free-standing creations already ride the online hook — don't double-emit).
   The `spawn_item` arm is the ONLY seam that can see an offline container.
   Three hazards, each mandatory:
   - **Trader restock is EXCLUDED.** `buy_supplies` destroys the whole ruck
     and respawns it; a fact stream over that reopens ADOPT-OVER-RELEASED
     (§2.4's second argument — the stage 4 gate learned this the hard way).
     Gate the seam on `xrr_host_restock_pending(parent)` (exists) — restock
     converges via TRADER_STOCK_RESP's set-reconcile, its owner.
   - **Owner exclusion for avatar parents.** A fact about the joining/owning
     peer's OWN avatar must not reach that peer (it has no self-mirror; the
     fact would park 60 s in the retry queue and expire loudly). Send
     avatar-parented facts `all_except(owner conn)` — the gear
     materialization at CLIENT_READY hits this seam per item.
   - **De-dup against the 5b dumps.** Once the seam covers materialization,
     `xrr_broadcast_avatar_items` is redundant — delete it (the JOIN dump
     `xrr_send_join_player_items` stays: it covers items that existed before
     the peer joined). The peer's parented-spawn presence check (same id +
     section → refresh) is the backstop for any overlap window.
3. **Container arrival identity (§3.3).** Give corpses the add hook the box
   has (`CAI_Stalker::OnEvent` GE_OWNERSHIP_TAKE, ai_stalker_events.cpp:33 —
   through the bridge, guarded), and make `xrr_on_box_item_added` USE the
   `item_id` it currently discards. Role in 5c: when an item genuinely arrives
   in a corpse/box on the host through a path no verb/fact covered (script
   stuffing, unload-spill re-parent), emit the fact (`ITEM_MOVE` if the entity
   pre-existed, nothing if the creation seam already announced it — §3.1:
   ownership seams = moves, creation seams = creations, SPAWN-vs-MOVE falls
   out of which seam fired). Keep the surviving role of the container
   suppression map intact (§2.6's SURVIVES bullet — one engine event reachable
   by two code paths on one machine).
4. **`PLAYER_EQUIPPED` gains a trailing `u16 item_id`** (§0.2 — writer +
   reader + `ensure_weapon`/`find_desired_item` bind by id when present,
   0xFFFF = unknown → section binding as today). 5b made avatars hold real
   inventories, so two same-section weapons in one avatar is now an ordinary
   state and the section-keyed activation is genuinely ambiguous.
5. **The delta-redundancy census (5d's merge condition).** In the peer-side
   apply arms of `CONTAINER_DELTA` (actions 0/1) and `TRADER_DELTA`, count
   every apply as `acted` (resolved an entity and moved/spawned/destroyed it)
   vs `noop` (precheck found the fact channel already did it / unresolved).
   One census line per session end / level transition, 0 included:
   `[xrRazom][diag] delta-redundancy census: container acted=N noop=M, trader
   acted=N noop=M`. **`acted = 0` across a full 5c gate session is 5d's go
   signal; any `acted > 0` names the seam this stage missed.**

### Files

xrr_net_rpc.h (enum + reason comment) · xrr_world_items.cpp/h (seam emit
helper, parented-spawn reuse) · xrr_container_sync.cpp (STATE emit sites,
debounce deletion, box hook identity, census) · xrr_trade_sync.cpp (census,
restock exclusion check) · xrr_rpc_npc_trade.cpp (action 2/3 STATE emits) ·
xrr_possession.cpp (apply helper reuse) · xrr_mirror_weapon.cpp +
xrr_player_sync.cpp (PLAYER_EQUIPPED id) · xrServer_process_spawn.cpp +
alife_simulator_base.cpp + ai_stalker_events.cpp (seams/hook — bridge free
functions, minimal inline edits) · xrr_engine_bridge.h.

### Constraints

- Everything is ADDITIVE this stage: the container/trade channels keep running
  as backstops, and the 5b prechecks absorb the double-telling. Do NOT retire
  or de-suppress anything beyond the box-push debounce family — the
  subtractive half is 5d, separately gated (plan §7.10).
- VERIFY the next-free slot in `xrr_net_rpc.h` before minting; never renumber.
- Peers write parentage ONLY through `xrr_move_item`; STATE never re-parents.
- `write_item_fields` / `XrrWorldItemWire` survive untouched (die in stage 6).
- Never Local()/Remote(); engine edits behind `xrr_engine_bridge.h` free
  functions, byte-for-byte baseline when xrRazom is inactive.
- User triggers builds; no commits before in-game verification.

### Acceptance (one cross-test session, host + 2 peers)

- **STATE:** a peer unloads a weapon inside a box; the OTHER peer's box-mirror
  weapon reads the new ammo count with NO container content push in between
  (log the STATE apply). Host uses a repair kit / consumes charges on a held
  item that peers hold in his avatar mirror → mirror copy updates.
- **Creation:** open an ungenerated treasure box near both peers → per-item
  `ITEM_SPAWN(parent=box)` adopts cleanly; a trader RESTOCK during the session
  emits ZERO seam facts (exclusion working) and reconciles via stock resync as
  today.
- **Arrival:** loot an item INTO a corpse; the other machines' corpse mirrors
  gain the same entity (MOVE), not a duplicate.
- **Equip:** give an avatar two same-section weapons, swap between them —
  binding follows the ITEM ID (no wrong-instance activation, no fallback
  mints).
- **Census:** delta-redundancy `acted = 0` for the whole session (or every
  `acted` line investigated and attributed).
- All standing invariants 0: adopt fallback, WORLD-BUILD DIVERGENT, lease
  collisions, fingerprint mismatch, `never resolved`, FATALs, stack traces.
- Both installs + the hand-copied Peer 2 on the same build.

### Out of scope

Retiring `CONTAINER_DELTA`/`TRADER_DELTA` and the transfer-suppression roles
(5d); the §3.4 section-swap `ITEM_REMOVE`-for-container-parented gap (5d);
`CONTAINER_SNAPSHOT` / `CONTAINER_OPEN` / join-bulk re-encoding (stage 6);
`ITEM_INTENT` + routing (stage 7); `ITEM_MOVE`'s optional refresh snapshot.
