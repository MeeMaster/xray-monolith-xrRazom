# Ledger: memory notes for package I (verbs and loot)

Memory dir: `C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`.
Target guide: `docs/guides/item_sync.md`. Close-out cuts each note to a pointer plus what only memory
holds.

## 1. project-x10-pending-item-props-expiry.md (known-gap candidate)

**Facts checked against code**
- Still open: `xrr_defer_item_props` / `xrr_tick_pending_item_props` (`sync/xrr_container_sync.cpp`)
  is still a wall-clock queue (default deadline, `HOLDER_ONLINE_PROPS_DEADLINE_MS` = 120 s; restore uses
  120000 in `player/xrr_pending_restore.cpp`), and it still logs `pending item props EXPIRED … object
  never came online, client-only fields lost`. The event-keyed design is not implemented. Confirmed.
- Changed since the note: on a peer the queue now keeps **one entry per id** (a newer defer replaces the
  older one and keeps the later deadline), and an entry whose CSE is gone is dropped silently as a
  release. The note's "design constraint: `reconcile_set` uses the pending queue as its in-flight set" is
  **stale**: there is no `reconcile_set` in the tree. `link_existing_copy` (`sync/xrr_item_facts_peer.cpp`)
  still exists; the note's line anchor (`:654`) is stale.
- `xrr_on_object_net_spawn` placement and the `bind_item` first-update restore claims are unchanged
  (the latter is in `engine/alife-objects-ids.md#items`).

**What moves to the guide:** nothing new. item_sync's "Known gaps" already points at
`world_sync_objects.md#known-gaps` ("the item props timer"), and the full root cause is the X10 row in
`docs/mt/upstream/known_defects.md`. Note for W1: `world_sync_objects.md` says the timer "has not fired
since creation rows landed" — not checkable from code; the X10 row and this note describe 116 expiries
in a 2026-10-01 log. W1 should reconcile those two claims (ask the user whether EXPIRED lines still show).

**Proposed memory text**
> X10 (pending item props expire, "object never came online"): open, nothing implemented; the user's rule
> is no bigger timeout — key it to an engine event or don't queue. Root cause and proposed design: the X10
> row in `docs/mt/upstream/known_defects.md`; gap listed in `docs/guides/world_sync_objects.md` known gaps.
> Since the note: the peer queue keeps one entry per id; `reconcile_set` is gone, so that constraint no
> longer applies.

## 2. project-gamma-session-2026-10-14-triage.md (bolt-lease part only)

**Facts checked against code** (all confirmed)
- `PeerPlayerData::bolts_await_report` (`player/xrr_peer_data.h`), set `= !same_level` at the cross-level
  transition (`net/xrr_net_level_change.cpp`), cleared by `store_inventory` (`player/xrr_peer_db.cpp`)
  and at the gear serve (`sync/xrr_possession.cpp`).
- While set, the after-load gear reservation and `xrr_materialize_avatar_inventory` skip bolt records
  (`xrr_section_is_bolt`, `sync/xrr_possession.cpp`).
- `xrr_promote_reported_lease_bolts` (`sync/xrr_possession.cpp`), called from `handle_player_inventory`
  (`net/xrr_rpc_player_sync.cpp`), promotes reported bolts on the sender's own lease ids
  (`host_lease_owner_of`) into the avatar.
- The `ITEM_INTENT ADD` case still never promotes a bolt (`!xrr_section_is_bolt`), so "a mid-play bolt
  ADD never promotes" is still true; "`on_item_add` before CLIENT_READY records without promote" holds by
  code shape.
- The note's "PeerDb is the peer's only bolt carrier" matches `engine/alife-objects-ids.md` ("bolts are
  never saved").

**What moves to the guide:** the whole mechanism, into the new item_sync "Bolts" section (see
`xrr_thrown_bolt_pickup.md` ledger §2 "The bolt in an inventory", and §4 for the two limits as known
gaps), plus the decision "bolts stay in PeerDb; a lease→gear id handoff was dropped in favour of
`bolts_await_report`".

**Proposed memory text (bolt part)**
> Bolt lease collision: fixed c97bd10a6, mechanism in `docs/guides/item_sync.md` "Bolts". Tested
> 2026-10-14 GAMMA (jupiter→l01_escape: "1 bolt(s) awaiting", no lease lost, peer kept its bolt); the
> promote half (`xrr_promote_reported_lease_bolts`) untested in-game. User requirement: never leave the
> peer without bolts (don't drop bolts from PeerDb). Session logs were archived only in that conversation's
> scratchpad.

(The note's other bullets — task rebroadcast, mod-spawner mutes, ZCP/darkscape mutes, peer -dbg flag —
are not package I's; leave them.)

## 3. project-anomalous-stash-and-map-spot-seams.md (stash part only)

**Facts checked against code** (confirmed)
- `xrr_world_mdata.on_apply(key, fn)` exists (`xrRazom/gamedata/scripts/xrr_world_mdata.script`, run by
  `xrr_world_mdata_apply` after the wholesale replace).
- `xrr_patch_anomalous_stash.script` publishes on the host by calling the mod's `save_state` into m_data,
  then `XrrWorld():TouchWorldMData("anomalous_hidden_stash")` and `("anomalous_stashes")`; both keys are
  on the manifest. Place/pickup go as use-intent verbs `anomstash:place` / `anomstash:pickup`; the peer
  opens through `use()` so the hidden box's contents are requested from the host.
- `treasure_player` is in `TREASURE_SPOTS` (`sync/xrr_pda_stash.cpp`) and `host_stash_pickup` removes both
  `treasure` and `treasure_player` (`xrr_net_server.script`).

**What moves to the guide:** item_sync's stash section already names both keys and points to
`modding_guide.md` §5.6, which describes `on_apply` with this patch as its example. Add nothing beyond one
clause if wanted: "a mod that writes m_data only on save needs its `save_state` pushed before the touch
(`xrr_patch_anomalous_stash`)" — already in modding_guide §5.6. The map-spot pieces (`RegisterMapSpot`,
squad PDA rule) are package U's / coop_ui, not checked here.

**Proposed memory text (stash part)**
> Anomalous Stash peer support: verified in-game 2026-10-14 (open/place/pickup); mechanism in
> `docs/guides/item_sync.md` (stash reads) and `modding_guide.md` §5.6 (`on_apply`). Not verified in-game:
> GAMMA Quick Release `treasure_player` markers on the peer and their pickup cleanup.

(Leave the map-spot open items — `map_remove_all_object_spots`, Hidden Threat, Milspec spots — to the
coop_ui owner.)
