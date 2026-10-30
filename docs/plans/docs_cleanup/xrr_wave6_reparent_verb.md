# Ledger: docs/designs/peer-authority/xrr_wave6_reparent_verb.md

Package I, target `docs/guides/item_sync.md` ("Peer actions on items", mainly). Paths relative to
`src/xrGame/xrRazom/`. `POS` = `sync/xrr_possession.cpp`; `IIS` = `net/xrr_item_intent_send.cpp`;
`CI` = `sync/xrr_container_intent.cpp`; `RPS` = `net/xrr_rpc_player_sync.cpp`;
`RNT` = `net/xrr_rpc_npc_trade.cpp`; `RPC` = `net/xrr_net_rpc.cpp`; `TS` = `sync/xrr_trade_sync.cpp`;
`STP` = `sync/xrr_send_to_peer.cpp`; `IFP` / `IFH` = `sync/xrr_item_facts_peer.cpp` / `_host.cpp`.

## 1. Verdict

**HISTORY → `guides/item_sync.md` (confirmed).** 3934 lines: a design draft ("DESIGN DRAFT — awaiting
review, NO CODE", proto 65, branch `refactor/shared-id-space-refactor`) that grew into a stage-by-stage
gate log (stages 0–9, §7.1–§7.22). What it planned and the tree still has is built: the peer verb
`xrr_move_item`, the fact family `ITEM_SPAWN/MOVE/REMOVE/STATE`, the `ITEM_INTENT` op set (the
`INV_ITEM_OP` rename), routing of takes, `DISASSEMBLE`, the host-side quest consume (stage 8), the
`XRR_PARENT_HOST_ACTOR` sentinel, the peer gate on `release_item_manager.clear`, and the retired
avatar-corpse loot (stage 9a). Two of its target pieces were later replaced by a different design
(`CONTAINER_SNAPSHOT`, `JOIN_WORLD_ITEMS` with a new payload; W6-2, W6-3). Nothing in it is unbuilt
*and* still wanted, so there is no `TRIM` remainder.

Method: inverted. Facts in §2 come from the code; the doc was used only to harvest decisions (§3), open
items (§4) and rejected alternatives.

**Where it fits.** Rewrite the opening of "Peer actions on items" (it is wrong about the sender, §2.1),
add a short "### Routing and the in-flight guard" subsection after the op table, extend the table rows
and "Gifts", add "### The peer applies host moves" (the verb), and replace the last known gap's link
with the reason (§2.7). Decisions go into a new "Decisions" list under "Rules" (item_sync has none yet).

## 2. Facts to fold

### 2.1 The two directions of a peer action (the guide's opening paragraph is wrong)

- **A take of a host-held item is routed, never predicted.** On a peer, a take into the local actor
  from a box, corpse or live NPC (`xrr_route_transfer_item`, `CI`) or from the ground
  (`xrr_route_ground_pickup`, `CI`) is consumed before any engine event runs; the peer sends the
  intent and moves nothing. The host's `ITEM_MOVE` with destination `XRR_ITEM_DEST_SELF` *is* the
  take, and it reaches the taker too. Engine seams: `CScriptGameObject::TransferItem` and
  `CScriptGameObject::TakeItem` (`script_game_object_inventory_owner.cpp`; `TakeItem` is the live
  FDDA pickup path) and `game_cl_GameState::SendPickUpEvent` (`game_cl_base.cpp`). Every Tronex
  inventory move (`On_Item_Exchange`) bottoms out in `TransferItem`, so one seam covers the UI and the
  base-script call sites. **[guide-wrong: "the sender included" holds only for takes]** /
  **[missing: the seams]**.
- **A move out of the peer's own inventory is done locally first, then reported.** `DROP` (engine
  drop → `xrr_on_actor_item_drop`, `IIS`), `PUT` (`TransferItem` runs its events, then
  `xrr_notify_container_move`, `CI`) and `SELL` (`xrr_notify_trade_transfer`, `TS`) move the peer's
  own item, which the peer owns. The host then moves its avatar's copy and **excludes the sender**
  from the resulting fact: `xrr_suppress_world_item(id, sender)` for a drop (`xrr_handle_player_item_drop`,
  `RPS`), `fact_exclude_conn = sender` for put and sell (`xrr_apply_container_put`, `CI`;
  `xrr_host_process_sell`, `TS`). **[guide-wrong: "A peer never moves or changes a host item locally
  … reaches everyone, the sender included"]**.
- **A gift is the exception on the giver's side:** the giver moves nothing locally and applies the
  returning `ITEM_MOVE` ("a click-time destroy would orphan later facts about that id",
  `xrr_item_intent_give`, `IIS`). **[missing]**.
- **Detach, unload and disassemble are requests:** no optimistic local change; the answer comes back
  as facts (`ITEM_STATE`, or `ITEM_REMOVE` + `ITEM_SPAWN` for a section-swap scope detach)
  (`xrr_send_container_detach_addon`, `xrr_send_container_unload`, `CI`). **[in-guide: op table]**
  only as "acts on"; the no-prediction rule **[missing]**.
- **The peer's own inventory is peer-authoritative on the peer:** `xrr_apply_item_state` (`POS`)
  refuses a state fact aimed at an item of the local actor, and `xrr_move_item` refuses a move out of
  the local actor unless `host_stated`. **[missing]**.

### 2.2 The op set and its dispatch

- `XrrItemIntentOp` (`net/xrr_net_rpc.h`): 0–2 report the peer's own inventory (`ADD`, `REMOVE`,
  `MUTATE`); 3–12 are verbs (`TAKE_GROUND`, `DROP`, `TAKE`, `PUT`, `DETACH_ADDON`, `UNLOAD`, `BUY`,
  `SELL`, `GIVE`, `DISASSEMBLE`); 13 `CONTAINER_MUTATE` is a report of a field the peer already wrote.
  `dispatch_typed` (`RPC`) consumes the op byte and routes: 0–2 → `xrr_handle_inv_item_op` (`RPS`),
  `TAKE_GROUND` → `xrr_handle_player_item_pickup` (`RPS`), `DROP` → `xrr_handle_player_item_drop`
  (`RPS`), container ops → `xrr_handle_container_intent` (`RNT`), `BUY`/`SELL` →
  `xrr_handle_trader_intent`, `GIVE` → `handle_peer_give_item` (`RPC`). **[in-guide: op table]**
  without the handler names; add them.
- **`ITEM_INTENT` is not peer → host only.** `GIVE` also goes host → recipient (the relay in
  `handle_peer_give_item`, and `xrr_item_intent_gift_section` / the host-as-giver arm of
  `xrr_item_intent_give`, `IIS`). The `xrr_msg_table.h` row comment says "peer → host". **[missing]**;
  row comment is a wrong comment (§8a).
- Container ops carry `XrrIntentContKind` (`net/xrr_net_rpc.h`): box 0, corpse 1, **ground 2 (UNLOAD
  only; the id is the weapon's own)**. The peer classifies with `xrr_container_kind`
  (`sync/xrr_item_facts.cpp`): any `CInventoryBox` is a box, any dead `CEntityAlive` a corpse — a dead
  avatar included. **[missing]**.

### 2.3 Routing details (new subsection)

- **Takes are batched per container per frame.** `queue_container_take` → `xrr_tick_intent_takes`
  (`CI`) sends one `TAKE` per container naming every `(id, section)`, so a Take All is one message.
  The host applies each with `xrr_peer_take_item`, so the take seam fires for container takes too
  (`xrr_apply_container_take`, `CI`). **[missing]**.
- **A take from a live NPC (companion loot) is a `BUY`** with a matcher snapshot
  (`xrr_route_transfer_item` → `xrr_send_trader_buy`). The host checks
  `xrr_companion_item_take_allowed` (Lua, via `companion_item_hook`, `TS`) and refuses an item not
  assigned to that companion; it reports `xrr_companion_item_moved` after a buy or sell.
  **[missing]**.
- **In-flight guard** (`xrr_intent_mark_inflight` / `xrr_intent_inflight`, `POS`): a routed take,
  ground pickup or disassemble marks the id; a second click on it is swallowed until an `ITEM_MOVE` or
  `ITEM_REMOVE` for the id clears it (`xrr_handle_item_move` / `xrr_handle_item_remove`, `IFP`), or 5 s
  pass (a refused intent gets no answer). A world teardown clears all (`sync/xrr_item_facts.cpp`). The
  ground pickup also keeps vanilla's 1 s feel-deny as cover (`SendPickUpEvent`). The inventory UI
  vetoes the cell move meanwhile: `XrrWorld():IsItemIntentPending` (`xrr_net_script.cpp`) read by
  `on_item_before_move` (`xrr_callbacks.script`, `ActorMenu_on_item_before_move`). **[missing]**.
- **Ground pickup checks on the host** (`xrr_handle_player_item_pickup`): the key must be a shared id
  (0 is refused: the fuzzy arm is retired); the id must name an item of the same section; it must lie
  within 16 m of the peer's pickup point (`NAMED_ID_MATCH_DIST_SQ`), since id, class and section can
  agree by accident; an already-parented item is contention, counted by
  `xrr_note_possession_contended` and answered by nothing (the winner's `ITEM_MOVE` converges the
  loser); the item must be online or live. **[missing]**.
- **Resolve by id only** (`xrr_held_item_by_id`, `CI`): never a section fallback. Section mismatch =
  collision, other parent = contention (silent), no entity = divergence → `xrr_restate_item_to_sender`
  (`xrr_item_resolve_diverged`). Same rule in buy, detach, unload, disassemble. **[in-guide:
  world_sync_objects "Correcting a peer"]** for the restate; the resolve rule **[missing]** here.
- **Unload on the ground** (kind 2): the host empties its copy and spawns nothing
  (`UnloadMagazine(false)` in `xrr_host_container_unload`); the calling script mints the rounds itself,
  as Dot Marks' unload-and-take does (`send_ground_unload` / `xrr_route_weapon_unload`, `CI`). A live
  NPC's weapon is not unloadable from a peer: the route consumes the call and sends nothing.
  **[missing]**.
- **Disassemble** runs host-side as `xrr_host_on_container_disassemble` (Lua) with the requester's
  avatar id, bypassing `item_parts.func_disassembly`'s Alt-warning gate (which reads the host's own MCM
  and keys) and muting the actor-facing news and effects for a window (`xrr_net_server.script`).
  Detach runs `xrr_host_on_container_detach` → `utils_item.detach_addon`. **[missing]**.

### 2.4 Host arms of the reports (ADD / REMOVE / MUTATE)

- `ADD` records the item in PeerDb; when the avatar does not hold the id and the item is not a bolt,
  `xrr_promote_peer_item_into_avatar` (`POS`) creates the real entity inside the avatar at the peer's
  id (sender excluded from the creation fact). It refuses untracked sections, an id another channel
  already made, a join-bundle reservation, and an id that is neither leased nor free ("identity or
  nothing"). When the avatar already holds the id, the ADD only writes the se data blob to the CSE.
  **[missing]** (the guide says only "applies it to the avatar's copy").
- `REMOVE` destroys only from the avatar (`xrr_destroy_avatar_item`, `POS`): the reason byte never
  decides destruction (`XrrInvRemoveReason` comment, `net/xrr_net_rpc.h`); a no-op is expected when a
  preceding intent re-homed the entity and is logged as `InvRemove no-op`. **[missing]**.
- `MUTATE` for an unknown pid whose mask is only `SLOT|PLACE|SE_DATA` is dropped silently: `CInventory::Take`
  fires that mutate before `OnItemTake`'s `ADD`. Any other unknown mask triggers `REQUEST_INVENTORY`.
  **[guide-wrong: "A MUTATE for an id the host does not know logs … and asks the peer to resend" —
  true except for the pre-ADD slot/place/se-data mutate]**.
- `xrr_transfer_item` (`POS`) owns `flCanSave`: FALSE into an avatar, TRUE anywhere else; it reads the
  parent from the server entity, never `H_Parent()`; a refresh snapshot lands before the move is
  visible. **[in-guide]** partly (PeerDb update); flCanSave and the refresh order **[missing]**.

### 2.5 Gifts (additions)

- **The host refuses a gift it cannot move**: no avatar-held entity → nothing relayed, the giver keeps
  it ("completing only on transfer success is what stops duplication", `handle_peer_give_item`).
  **[missing]**.
- **A gift to the host** goes into the host's actor, and the host's notice fires locally. **[missing]**
  (the guide says "the recipient's avatar").
- **Host as giver** (`xrr_item_intent_give`, host arm): the host transfers to the recipient's avatar
  and sends `GIVE`; if the transfer fails it releases its own copy and the recipient spawns one at the
  snapshot's id. That is the one arm that destroys and re-creates. **[missing]**; see §8b.

### 2.6 The peer applies host moves: `xrr_move_item` (new subsection)

- Peer counterpart of `xrr_transfer_item`, same vanilla events (`POS`; vocabulary table in
  `guides/xrr_sync_reference.md` "Possession transfer events"). Called only by fact handlers in `IFP`
  (`apply_item_move`, `link_existing_copy`) with `host_stated = true`. Results `XrrMoveResult`:
  `Applied`, `NoOp` (the server entity already says so), `InFlight` (online, CObject still in the net
  queue: the caller defers), `Refused` (logged). **[missing]**.
- Keys online-ness on the CSE's `m_bOnline`, never on "has a CObject"; reads parentage from the server
  entity; refuses a destination that would refuse the take (`CanTakeItem`, checked up front because a
  refused take on a peer is destructive); handles offline holders through the a-life graph
  (`detach`/`attach`, `alife_add_online_child`). **[missing]**.
- Marks a host-stated detach from the local actor (`xrr_verb_is_moving_own_item`, 2 s TTL) so the drop
  seam reports `REMOVE TRANSFERRED`, not a drop; sets `xrr_verb_applying()` while its events run.
  **[in-guide: Parts]** for `xrr_verb_applying` only.
- **An applied move leaves the item saved** (`flCanSave = TRUE`): it carries the host's id, so every
  re-sync links it instead of duplicating it. **[missing]**; contradicts the doc's duty 3 (W6-6).
- `ITEM_MOVE` / `ITEM_SPAWN` with a raw 0 parent/destination are dropped ("retired encoding"): the host
  names its own actor with `XRR_PARENT_HOST_ACTOR` (0xFFFD), a recipient's own actor with
  `XRR_ITEM_DEST_SELF` (0xFFFE) on moves and `XRR_PARENT_OWN_ACTOR` (0xFFFC) on spawns
  (`xrr_handle_item_spawn`, `xrr_handle_item_move`, `IFP`; constants in `net/xrr_net_rpc.h`).
  **[missing]** here (npc_mirror_sync mentions the aim sentinel only).
- A peer-side `ITEM_REMOVE` releases the copy wherever it sits, the peer's own inventory included: the
  host decided from the authoritative view (`xrr_handle_item_remove`, `IFP`). The only host cause that
  targets a peer's own pockets is a quest consume (`XRR_ITEM_REMOVE_CONSUME`, set by
  `removal_cause_for` inside the 2 s window `xrr_arm_quest_consume_window`, `IFH`); the mechanism is in
  `quest_task_sync.md` "Turn-in". **[missing]** here; one cross-link line.

### 2.7 The dead avatar's inventory (the last known gap, made self-standing)

- **What happens.** Opening a dead avatar runs `CUIGameSP::StartCarBody` (`UIGameSP.cpp`), which is
  clsid-blind: the window opens and a peer still sends `CONTAINER_OPEN` kind corpse. The list is
  empty because vanilla `UIInventory:IsInvOwner` (`ui_inventory.script`) is
  `IsStalker(npc) or self.npc_is_not_npc`, and `IsStalker` (`_g.script`) admits only the stalker and
  actor clsids. The avatar is `clsid.xrr_avatar` (`XRRAVATR`), and xrRazom's `proxy_IsStalker` swap
  (`xrr_patch_common.script`) is scoped to named call sites, not the loot window. So `ParseInventory`
  iterates nothing. Script looters skip it the same way (`xrr_patch_autolooter.script` tests
  `IsStalker(cont)`). **[guide-wrong: "Vanilla's loot window does not recognise the avatar's class" is
  right but incomplete; the link must go]**.
- **Why it is deliberate.** Looting a dead peer's avatar was enabled once (an `IsInvOwner` wrap in
  `xrr_patch_inventory.script`) and measured broken: a host Take All on a dead peer moved some items
  and scattered most onto the ground under new ids. The user chose to hide it rather than fix it. The
  peer drops nothing on death, so the failure was loot-driven, and an empty window makes it
  unreachable rather than moving it elsewhere. The wrap is gone (grep: no `IsInvOwner` in
  `xrRazom/gamedata/scripts/`). **[missing]** (decision).
- **Still in the tree, dormant:** the host's death settlement for items leaving a dead avatar
  (`xrr_note_avatar_item_reject` → `s_pending_settles`, drained in `xrr_tick_possession`, `POS`), and
  `CONTAINER_MUTATE`'s acceptance of a dead avatar as a holder (`xrr_handle_container_intent`, `RNT`).
  **[missing]**.
- **The mechanism of the original defect has since changed:** `xrr_promote_leased_id` (`POS`) no
  longer mints a fresh id for a taken one; it refuses ("not promoted; the peer keeps its copy"). Re-
  enabling the loot would now strand items instead of duplicating them; nobody has tried (W6-4, §6).

### 2.8 Peer-local cleanup that would delete host items

- `release_item_manager.clear()` (the aged ground-item cleaner, a 5 s timer on every machine) is
  peer-session-gated (`xrr_patch_client.script`, `_xrr_peer_gated`): the host's own release reaches
  peers as `ITEM_REMOVE`, so the peer's copy of the timer would only delete ground items the host
  still owns. Host bookkeeping for peer pickups and drops is `xrr_patch_release_item_manager.script`
  (`xrr_on_peer_item_take` / `xrr_on_peer_item_drop`). **[missing]**; home: item_sync "Rules" or
  `world_sync_objects.md` "Releases" (writer's call; the take-seam ledger owns the drop callback).

## 3. Decisions worth keeping

For a new "Decisions" list in item_sync (all still hold in the code):

- **Intent up, facts down; two channels, not one.** `ITEM_INTENT` ADD/REMOVE/MUTATE are a peer's
  report about its own inventory (peer-authoritative, recorded in PeerDb); `ITEM_SPAWN/MOVE/REMOVE/STATE`
  are the host's statements about entities it owns. Merging them is rejected: the peer would either
  lose authority over its own pockets or gain it over the world, and a fact about an entity cannot
  populate a PeerDb record that outlives it (the avatar is destroyed at every transition and save
  load). They share one field codec (`xrr_read_inv_fields` / `xrr_write_inv_fields`) so the order
  cannot drift. A peer mutate crossing the wire twice (up, then `ITEM_STATE` out) is a star topology
  relaying one change, not duplication.
- **Name: `ITEM_STATE`, not `ITEM_MUTATE` or `ITEM_ACTION`.** It sits in the fact set; `ITEM_ACTION`
  reads as a verb, which `ITEM_INTENT` already is.
- **No MOVE report.** A move needs two endpoints and an existing entity; that is the verb's job, not a
  report's.
- **Detach stays a request.** A section-swap scope detach creates a new weapon id and an addon and
  destroys the old weapon; an in-place detach mutates the weapon and creates one addon. Neither is a
  single entity moving, so neither can ride an `ITEM_MOVE`.
- **Takes are routed, not predicted.** Removing the optimistic local take removes the reason for the
  old corrective container re-send. A refused intent is answered only on divergence (id resolves to
  nothing → restate); contention gets nothing, because the winner's `ITEM_MOVE` already converges the
  loser.
- **`0` never names an actor on the wire.** Rejected: a real reserved id for the host actor (fights
  `AC_ID = 0` in the base scripts, needs reservation lifetime care across world reloads and a 0↔alias
  translation on every send). Adopted: sentinels (`XRR_PARENT_HOST_ACTOR`, `XRR_ITEM_DEST_SELF`,
  `XRR_PARENT_OWN_ACTOR`), so the ambiguity is inexpressible.
- **Identity or nothing.** Every arm that would create an entity for a peer's id refuses rather than
  mint under a different number (`xrr_promote_leased_id`, `xrr_promote_peer_item_into_avatar`, the
  put/sell/drop arms). The guide's "Never mint a fresh id" rule already says it; keep the reason: a
  fresh mint under a number the peer cannot reach is how items duplicate.
- **The dead avatar's loot window stays empty** (§2.7). Re-enabling it is a fix to design, not a flag
  to flip.
- **A quest turn-in over-consumes rather than splits** the last multi-use instance: a split needs a
  host state fact aimed at the peer's own hands, which `xrr_apply_item_state` refuses by design;
  skipping the instance would complete the task for free. Home: `quest_task_sync.md` (already says
  "an item that cannot be split moves whole"; the why is missing there).

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Host runs corpse-loot generation on any id a peer names with kind corpse, an avatar included: `handle_container_open` (`RNT`) → `xrr_ensure_corpse_loot` → `death_manager.create_release_item`, whose `keep_item` releases anim items and alters weapon condition in the dead avatar's inventory. The doc deferred the player-dummy guard to "stage 9" alongside the wrap removal; the wrap went, the guard did not | yes: no `xrr_is_player_dummy` check on that arm, none in `xrr_ensure_corpse_loot` | never run | `code_issues_to_revalidate.md` (§8b) |
| Re-enabling dead-avatar loot: the measured Take All scatter predates the `xrr_promote_leased_id` change (W6-4); today's behaviour is unknown | yes (feature hidden) | measured broken once (doc §5/E), never re-tried | guide known gaps (reason, not the defect log) |
| `CONSUME_WINDOW_MS` = 2000 is far wider than the operations it guards; no reachable exploit found | yes (`IFH`) | — | `quest_task_sync.md` known gaps |
| Over-consume: no change given for the last multi-use instance | yes, logged "took N extra … no change given" (`xrr_consume_party_section`, `POS`) | gate runs 4–6 passed (doc) | `quest_task_sync.md` known gaps |
| PeerDb-only items (materialise skipped them) cannot be consumed; counted as `unreachable`, logged `SHORT` | yes (`collect_party_candidates`) | — | `quest_task_sync.md` known gaps |
| No "item removed" news on the peer after a host consume | yes (no relay) | — | `quest_task_sync.md` known gaps |
| `xr_effects.remove_item`'s direct storyline callers and dialog `relocate_item_*_from_actor` with a team-aware precondition: "which dialog phrases pair `actor_has_item*` with a non-team-aware take" never audited | not checked here | — | `quest_task_sync.md` known gaps / ask |
| `tasks_pump_station_defense.script` `cleanup()` releases with no host guard (host-safety rests on other files' gating) | yes, xrRazom's own override still unguarded | — | `code_issues_to_revalidate.md` (low) |
| `xrr_move_item`'s CSE→world arm writes position/node/gvid but not `o_Angle` | yes (`POS`) | — | guide known gaps (minor); from memory `project-peer-item-fact-authority` |
| `xrr_move_item` treats a lingering evicted CObject as live | not re-checked | — | stays in memory `project-mirror-register-before-online` |
| Ground unload discards the rounds on the host and relies on the calling script to mint them; a mod that unloads a ground weapon without minting loses them | yes (`xrr_host_container_unload`) | Autolooter / Dot Marks verified 2026-09-25 (commit 95f7ae4ac) | guide (state the contract) |
| Host-as-giver transfer failure: host releases its copy, recipient spawns at the released id (§8b) | yes (`xrr_item_intent_give`) | — | `code_issues_to_revalidate.md` |
| §8 experiments: does a peer's mirror corpse eject its weapon (mechanism); `Level().CurrentEntity()` null at reject time; do `DESPAWN_REQUEST` Lua callers pass non-items | moot: the eject queue is retired (memory `project-peer-item-fact-authority`); `DESPAWN_REQUEST`'s C++ handler is still a bare bounce (`handle_despawn_request`, `net/xrr_rpc_world.cpp`), but `OnEntityDespawnRequest` (`xrr_net_server.script`) now refuses creatures and avatars | — | drop |
| `xrr_spike_move` dev console command still ships (release build) | yes (`console_commands.cpp`, `POS`; documented in `xrr_sync_reference.md`) | — | ask the user (keep or remove) |

## 5. Contradictions (prefix W6)

Doc says / code does. All settled by code except W6-10. Index: `contradictions_I_W6.md`.

- **W6-1 status.** Doc header: "DESIGN DRAFT — awaiting review, NO CODE", proto 65, next slot 0xA4,
  branch `refactor/shared-id-space-refactor`. Code: built and merged; slots have no wire value
  (`net/xrr_msg_table.h` row order); proto lives in `net/xrr_net_handshake.cpp`. README: "implemented"
  with ⚠. Doc stale.
- **W6-2 `CONTAINER_SNAPSHOT`.** Doc §2.2/§2.4/§7.16: one chunked host → peer set statement replaces
  the three bulks, and "the bulks genuinely cannot collapse" into facts. Code: no such slot;
  `CONTAINER_READY` carries flags, money and the trade cfg, never items; contents ride rows and facts
  (`world_sync_objects.md` "Boxes, corpses and traders"). Superseded by a later design.
- **W6-3 `JOIN_WORLD_ITEMS`.** Doc §2.4a/§7.17: stays at slot 0x12 with an `XrrItemSnapshot` payload
  and chunking (shipped 922141d2b). Code: no such slot (`xrr_msg_table.h`); the world reaches a peer
  as rows (`world_sync_objects.md` "The cut"). Superseded later.
- **W6-4 the avatar-loot defect mechanism.** Doc §5/E: Take All took `xrr_promote_leased_id`'s spawn
  branch ("no lease record and TAKEN on host — fresh mint, identity lost"). Code: that branch now
  refuses ("not promoted; the peer keeps its copy"). Settled; what re-enabling would do now is an
  open item.
- **W6-5 the verb's contract.** Doc §1: `bool xrr_move_item(...)`, "returns false and changes NOTHING
  on failure". Code: `XrrMoveResult` (`Applied`/`NoOp`/`InFlight`/`Refused`) plus `host_stated`; a
  `Refused` after the engine detach can leave the item detached, and its log line says so
  (`sync/xrr_possession.h`). Settled.
- **W6-6 flCanSave on the peer.** Doc §0.1(4) and duty 3: the verb must force `flCanSave = FALSE`.
  Code: an applied move sets it TRUE ("Saved wherever it lands: at the host's id, every re-sync links
  it", `xrr_move_item`). Settled (later decision).
- **W6-7 `mirror_map` rows and `s_pending_peer_destroys`.** Doc duties 2 and 6, §2.6: write the N→N
  `mirror_map` row; exempt verb moves from `s_pending_peer_destroys`, which "SURVIVES". Code: neither
  exists (grep: no `s_pending_peer_destroys`; ids are shared, `sync/xrr_mirror_map.*` is
  diagnostics). The peer death-eject queue was retired in 040505979. Settled.
- **W6-8 the corrective re-send.** Doc §4.4a: keep it for divergence, "corrective + loud log". Code:
  divergence is answered by `xrr_restate_item_to_sender` (`ITEM_MOVE` or `ITEM_REMOVE RETIRE` to the
  sender), not a container re-send; `xrr_schedule_deferred_box_send` survives only as the
  `CONTAINER_OPEN` reply timer (`RNT`). Settled.
- **W6-9 sentinels.** Doc §2.2b: `XRR_PARENT_HOST_ACTOR` "symmetric with `XRR_ITEM_DEST_SELF`". Code
  adds a third, `XRR_PARENT_OWN_ACTOR` (0xFFFC), for an `ITEM_SPAWN` the host created inside the
  receiving peer's avatar (`net/xrr_net_rpc.h`). The doc predates it. Settled.
- **W6-10 the dead-avatar corpse-loot guard — open.** Doc §5/E: a player-dummy guard on the host's
  corpse-open arm is a "separate required work item … the guard and the wrap removal land in one
  gate". Code: the wrap is gone, the guard was never added (`handle_container_open`, `RNT`). Whether
  the unguarded arm is reachable and harmful is unknown → §6 Q1, §8b.

## 6. In-game test status

- Doc: per-stage gate records, all 2026-07-28…30, host + 1 peer (5c once on 3 machines). PASSED: 2,
  3, 4a, 4b, 5a (conditional), 5b, 5c, 6 commit 2 (run 2), 3, 4a, 4b, 4c ("Fixed", with a timing
  reorder whose "final check pending" is never closed), 8 (runs 4–6). Stage 5d's heading says "gate
  OPEN" and the doc never closes it. Stage 9a (wrap removal) records the user's decision after testing
  the loot, not a gate on the removal.
- Memory `project-peer-item-fact-authority`: the later rework of the verb and the item facts
  (fcea9c396, 040505979, shipped in v1.4) passed G1/G6/G8/G10/G11/G13 in one GAMMA session; G12
  never triggered. That is the most recent recorded run that exercises `xrr_move_item`. No memory note
  covers routed takes, the in-flight guard or the dead-avatar loot separately.
  `feedback-no-debug-spawn-on-peers` and `feedback-read-before-proposing-gate` cite Wave 6 only as
  the origin of a working rule.
- Commit 95f7ae4ac: ground unload GAMMA-verified (host + 1 peer, Autolooter at 200 ms ping).
- The guide's "Peer actions on items" has no †, and nothing found justifies one; the two arms no
  record shows exercised (host-as-giver failure, corpse-open on an avatar) are §8b items, not †.
- **Questions for the user:**
  1. Has anyone opened a dead player's body (peer → other peer, or host → peer) since the loot was
     hidden? Does the dead player lose or degrade gear afterwards? (The host runs
     `create_release_item` on that avatar when a peer opens it.)
  2. Was stage 5d's gate (relays retired) ever closed, or did later runs cover it?
  3. Keep `xrr_spike_move` in release builds, or remove it with its `xrr_sync_reference.md` section?

## 7. Drop list

- Status header, proto 65, slot numbers (0xA4…0xAB, 0x96, 0x12 …), branch, every line-number anchor,
  every log path under `C:\Users\riabk\wave6-s6\`.
- §0 (peer avatars' thin inventories, mirror-weapon fallback, `avatar_already_holds_desired`): the
  state before stage 5b.
- §2.1 slot arithmetic, §2.3 old-slot → new-slot table, §2.5 three reconciles → one, §2.6 the
  suppression-layer audit, §3 the container-arrival detector design (built as `xrr_on_box_item_added`
  / `xrr_on_npc_item_added`, `CI`; owned by `world_sync_objects.md`), §4.1 seam census and §4.3
  batching measurement (kept only as the facts in §2.1/§2.3), §4.5.
- §5/A–D′ scope groups (built, or now in `quest_task_sync.md`), except the decisions in §3 and the open
  items in §4.
- §6 folded-in fixes T1–T9 and the F-sweep; §7 stage and gate records; §7.22.3e review; §8 experiments
  (answered or moot); §9 corrections aimed at `xrr_track_b_possession.md`, `xrr_shared_id_space.md`
  and an old CLAUDE.md log path (each has its own ledger or is gone).

## 8. Code findings

(a) Wrong code comments (dev-process labels and doc section refs, banned by the comment rule):
- `src/xrGame/console_commands.cpp`, above `CCC_XrrSpikeMove` ("xrRazom (Wave 6 stage 0): thin
  registration only …") and at its `CMD1` registration ("Wave 6 stage 0 spike — …").
- `src/xrGame/game_cl_base.cpp`: the include comment "routed ground pickup (wave 6 §4)" and the
  `SendPickUpEvent` comment "xrRazom (wave 6 §4): …".
- `src/xrGame/script_game_object_inventory_owner.cpp`: `TransferItem` and `TakeItem` comments
  "xrRazom (wave 6 §4): …"; and after `UnloadMagazine` / `ForceUnloadMagazine`, "host box/corpse
  unload → push to peers" (the push is gone; `xrr_on_weapon_magazine_unloaded`, `IFH`, states an
  `ITEM_STATE`).
- `src/xrGame/xrRazom/net/xrr_msg_table.h`, `ITEM_INTENT` row: "peer → host" — `GIVE` also goes host →
  recipient on this slot.
- `src/xrGame/xrRazom/sync/xrr_possession.cpp`, `xrr_move_item`: two log strings cite "duty 7", a
  numbered list in this design doc. Log text, not a comment, but it rots with the doc.

(b) Suspected defects (not fixed; for `code_issues_to_revalidate.md`):
- **Corpse-loot generation on a dead avatar** (`handle_container_open`, `RNT` →
  `xrr_ensure_corpse_loot`, `xrr_net_client.script`): no player-dummy guard, so a peer opening a dead
  player's body makes the host run `death_manager.create_release_item` on that avatar
  (`decide_items_to_keep` → `keep_item` releases anim items and rewrites weapon condition; loot and
  money are spawned into it). Sure about the path; reachability and harm unverified. Medium.
- **Host-as-giver transfer failure** (`xrr_item_intent_give`, `IIS`): the host sends `GIVE` with its
  item's id, then releases that entity, so the recipient's `xrr_claim_host_id` (`STP`) races the
  `ITEM_REMOVE` for the same id while the recipient still holds its copy of the host's item there.
  Likely `Refused` ("the id is held here — not spawned"), then the copy is released: the gift is lost.
  Reachable only when the recipient's avatar is not materialised. Low confidence, rare.
- **`xrr_spike_move`** ships as a release console command that moves a mirror's item to the ground
  on a peer. Self-gating, so no vanilla risk; a player can desync an item with it. Low; a cleanup
  candidate.

## 9. Stale claims in other docs

- `docs/guides/item_sync.md` "Peer actions on items", opening: "A peer never moves or changes a host
  item locally … the sender included" — true for takes only (§2.1).
- `docs/guides/item_sync.md` known gaps, last line: links this doc; replace with §2.7's reason.
- `docs/guides/item_sync.md` "The peer's own inventory" step 4: the unknown-pid `MUTATE` exception
  (§2.4). The op table's "DETACH_ADDON, UNLOAD, DISASSEMBLE … container-held or ground item": only
  UNLOAD has a ground kind.
- `docs/guides/xrr_sync_reference.md` "ITEM_INTENT wire layout": "Peer-originated per-item report …
  u32 item_id" for every op; that layout is ops 0–2 only, the verbs have their own bodies, and `GIVE`
  also flows host → peer.
- `docs/guides/quest_task_sync.md` "Turn-in": accurate, lacks the why of over-consume and the §4 rows
  routed there (package Q is closed: route at close-out or as a memory item).
- Inbound links to the source (close-out repoints): `docs/README.md`, `docs/guides/item_sync.md`,
  `docs/audits/xrr_live_session_385427c39.md`, `docs/designs/architecture/xrr_gns_lane_separation.md`,
  `docs/designs/ids/xrr_shared_id_space.md`, `docs/designs/ids/xrr_wave5_creature_adoption.md`,
  `docs/designs/peer-authority/xrr_parts_ownership.md`.

